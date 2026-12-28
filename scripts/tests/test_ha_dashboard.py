"""Run the firmware HA client with a fake HTTP transport and task scheduler."""

import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

FAKES = r'''
#pragma once
#include <cassert>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "panel/panel_storage.h"

inline std::string dashboard, response, payload, schedule, history;
inline std::vector<std::string> paths;
inline std::vector<int> statuses;
inline int pauses=0;
inline void vTaskDelay(int ticks){assert(ticks==800);++pauses;}
inline int pdMS_TO_TICKS(int ms){return ms;}
enum class NetworkErrc {Timeout, InvalidArgument, AuthRejected, TlsFailed};
struct NetworkError {
    NetworkErrc code=NetworkErrc::Timeout;
    const char* Name() const {return "timeout";}
};
struct Number : std::optional<int> {
    using std::optional<int>::optional;
    NetworkError error() const {return {};}
};
struct Result {
    explicit operator bool() const { return true; }
    NetworkError error() const { return {}; }
    const char* Name() const { return "error"; }
};
struct Board {
    static Board& GetInstance() { static Board b; return b; }
    Board* GetNetwork() { return this; }
    bool auth=false;
    Board* CreateHttp(int) { auth=false; return this; }
    void SetTimeout(int) {}
    void SetHeader(std::string key, std::string value) {
        if (key == "Authorization") {auth=true;assert(value == "Bearer test");}
    }
    void SetContent(std::string value) { payload = value; }
    Result Open(std::string method, std::string url) {
        if (url.starts_with("https://sm.e-svitlo.com.ua/")) {
            assert(!auth && method=="POST" && payload=="cherga=3.2&mobile_v=true");
            response=schedule;
        } else {
            assert(auth);
            if(method=="GET"){
                assert(url.find("/api/history/period/")!=std::string::npos);
                response=history;
            } else assert(method=="POST");
        }
        paths.push_back(url);
        return {};
    }
    Number GetStatusCode() {
        if(statuses.empty())return 200;
        int code=statuses.front();
        statuses.erase(statuses.begin());
        if(code==0)return {};
        return code;
    }
    Number Read(char* buffer, size_t count) {
        auto n = std::min(count, std::min(size_t(9), response.size()));
        memcpy(buffer, response.data(), n);
        response.erase(0, n);
        return n;
    }
    void Close() {}
};
struct SystemInfo { static std::string GetUserAgent() { return "test"; } };
inline void (*run)(void*);
inline void* job;
inline int launched=0;
constexpr int pdPASS = 1;
inline int xTaskCreate(void (*fn)(void*), const char*, int, void* arg, int, void*) {
    ++launched;
    run = fn;
    job = arg;
    return pdPASS;
}
inline void vTaskDelete(void*) {}
'''

MAIN = r'''
#include "board.h"
#include "home_assistant/ha_client.h"
#include "diagnostics.h"
void diagnostics::Record(Event event) { assert(event == HaError); }
#include "home_assistant/energy_values.h"
#include "home_assistant/light_refresh.h"
#include "home_assistant/sumy_schedule.h"
namespace panel {
PanelStorage& PanelStorage::GetInstance() { static PanelStorage store; return store; }
ModuleFlags PanelStorage::GetModules() { return {}; }
HomeAssistantConfig PanelStorage::GetHomeAssistant(std::string* token) {
    *token = "test";
    return {"http://ha.local:8123", true};
}
std::string PanelStorage::GetHaDashboard() { return dashboard; }
}
int main() {
    std::string error;
    auto valid = [&](std::string json) {
        CJsonUniquePtr cards(cJSON_Parse(json.c_str()));
        return ha::ValidateDashboard(cards.get(), error);
    };
    assert(valid("[]"));
    assert(!valid("{}"));
    assert(!valid(R"([{"id":"sensor.a","name":"a"},{"id":"sensor.a","name":"b"}])"));
    assert(!valid(R"([{"id":"light.a' + bad","name":""}])"));
    assert(!valid(R"([{"id":"light.a","name":false}])"));
    assert(!valid(R"([{"id":"light.a","name":"bad\nline"}])"));
    std::string many = "[";
    for (int i=0; i<21; ++i) {
        if (i) many += ",";
        many += R"({"id":"sensor.n)" + std::to_string(i) + R"(","name":""})";
        assert(valid(many + "]") == (i < 20));
    }
    response = R"([["sensor.a","Temperature","23"]])";
    assert(ha::Catalog(80,error));
    assert(payload.find("[80:160]") != std::string::npos);
    assert(paths.back()=="http://ha.local:8123/api/template");
    response = "<html>proxy</html>";
    assert(!ha::Catalog(0,error));
    dashboard = R"([{"id":"light.lamp","name":"Стол"},{"id":"sensor.a","name":""}])";
    response = R"([["light.lamp","Lamp","on"],["sensor.a","Temperature","23"]])";
    ha::RefreshAsync("light.lamp");
    run(job);
    assert(paths[paths.size()-2]=="http://ha.local:8123/api/services/light/toggle");
    auto cards = ha::GetCachedEntities(error);
    assert(error.empty() && cards.size()==2);
    assert(cards[0].name=="Стол" && cards[0].can_toggle);
    assert(cards[1].name=="Temperature" && !cards[1].can_toggle);
    auto count = paths.size();
    ha::RefreshAsync("sensor.a");
    run(job);
    assert(paths.size()==count);
    assert(valid(R"([{"id":"sensor.a","name":"","icon":13}])"));
    assert(valid(R"([{"id":"sensor.a","name":"","icon":101}])"));
    assert(!valid(R"([{"id":"sensor.a","name":"","icon":102}])"));
    assert(!valid(R"([{"id":"sensor.a","name":"","icon":1.2}])"));
    assert(!valid(R"([{"id":"sensor.a","name":"","icon":"2"}])"));
    assert(!valid(R"({"pages":[]})"));
    assert(!valid(R"({"pages":[{"title":"","cards":[]}]})"));
    assert(!valid(R"({"pages":[{"title":"a","cards":[{"id":"sensor.a","name":"","box":[3,0,2,1]}]}]})"));
    assert(!valid(R"({"pages":[{"title":"a","cards":[{"id":"sensor.a","name":"","box":[0,4,1,2]}]}]})"));
    assert(!valid(R"({"pages":[{"title":"a","cards":[{"id":"sensor.a","name":"","box":[0,0,2,2]},
        {"id":"sensor.b","name":"","box":[1,1,1,1]}]}]})"));
    dashboard = R"({"pages":[{"title":"Дом","cards":[{"id":"button.lamp","name":"Свет","icon":2,"box":[2,1,2,2]}]},
        {"title":"Этаж","cards":[{"id":"input_button.test","name":"","box":[0,0,1,1]}]}]})";
    assert(valid(dashboard));
    ha::Invalidate();
    response = R"([["button.lamp","Lamp","unknown"]])";
    ha::RefreshAsync("button.lamp");
    run(job);
    ha::Panel page;
    cards=ha::GetCachedEntities(error,&page);
    assert(error.empty() && page.title=="Дом" && page.count==2);
    assert(cards.size()==1 && cards[0].button && cards[0].can_toggle);
    assert(cards[0].icon==2);
    assert(cards[0].box.x==2 && cards[0].box.h==2);
    assert(paths[paths.size()-2]=="http://ha.local:8123/api/services/button/press");
    assert(payload.find("input_button.test")==std::string::npos);
    response = R"([["input_button.test","Test","unknown"]])";
    ha::ChangePanel(1);
    run(job);
    cards=ha::GetCachedEntities(error,&page);
    assert(page.title=="Этаж" && page.index==1 && cards.size()==1);
    response = R"([["input_button.test","Test","unknown"]])";
    ha::RefreshAsync("input_button.test");
    run(job);
    assert(paths[paths.size()-2]=="http://ha.local:8123/api/services/input_button/press");
    assert(payload.find("button.lamp")==std::string::npos);
    count=paths.size();
    // A successful press followed by a lost read must never replay the press.
    statuses={200,0,200};
    response=R"([["input_button.test","Test","unknown"]])";
    ha::RefreshAsync("input_button.test");
    run(job);
    assert(paths.size()==count+3 && pauses==1 && statuses.empty());
    assert(paths[count].find("/press")!=std::string::npos);
    assert(paths[count+1]==paths[count+2] && paths.back().find("/template")!=std::string::npos);
    assert(ha::GetCachedEntities(error).size()==1 && error.empty());
    count=paths.size();
    statuses={0};
    ha::RefreshAsync("input_button.test");
    run(job);
    assert(paths.size()==count+1 && pauses==1);
    statuses={503,0};
    ha::RefreshAsync();
    run(job);
    assert(ha::GetCachedEntities(error).size()==1 && error.find("Старые данные")!=std::string::npos);
    assert(paths.size()==count+3 && pauses==2);
    statuses={401};
    ha::RefreshAsync();
    run(job);
    assert(paths.size()==count+4 && pauses==2);
    count=paths.size();
    assert(!valid(R"({"pages":[{"title":"A","cards":[]}],"energy":{"grid":"sensor.bad"}})"));
    assert(!valid(R"({"pages":[{"title":"A","cards":[]}],"energy":{"load":"sensor.x'+"}})"));
    assert(!valid(R"({"pages":[{"title":"A","cards":[]}],"energy":{"queue":"7.1"}})"));
    assert(!valid(R"({"pages":[{"title":"A","cards":[]}],"energy":{"other":"sensor.x"}})"));
    dashboard=R"({"pages":[{"title":"A","cards":[]},{"title":"B","cards":[]}],"energy":{"grid":"binary_sensor.grid","soc":"sensor.soc","queue":"3.2"}})";
    assert(valid(dashboard));
    ha::SelectView(ha::View::Energy);
    response=R"([["binary_sensor.grid","","unavailable"],["sensor.soc","%","76"]])";
    run(job);
    cards=ha::GetCachedEntities(error,&page);
    assert(error.empty() && page.view==ha::View::Energy && cards.size()==2);
    assert(cards[0].state=="Нет данных" && cards[1].state=="76 %" && !cards[0].can_toggle);
    auto partial=ha::EnergyValues(cards);
    assert(partial.charge=="76%" && partial.grid_power=="--" && partial.segments==24);
    assert(!partial.grid_flow && !partial.house_flow && !partial.connected && !partial.offline);
    assert(valid(R"({"pages":[{"title":"A","cards":[]}],"energy":{"outputVoltage":"sensor.volts",
        "batteryVoltage":"sensor.battery","temperature":"sensor.temp","today":"sensor.today",
        "reserve":"sensor.ah","runtime":"sensor.soc","soc":"sensor.soc"}})"));
    auto meter=[](const char* key,const char* reading){
        ha::Entity entity;entity.meter=key;entity.state=reading;return entity;
    };
    ha::EnergyValues live({meter("grid","Есть"),meter("voltage","231 V"),meter("outputVoltage","230 V"),
        meter("load","500 W"),meter("import","1.7 kW"),meter("inverter","Есть"),meter("soc","80 %"),
        meter("battery","-1200 W"),meter("batteryVoltage","25 V"),meter("temperature","24 °C"),
        meter("today","8400 Wh"),meter("reserve","160 Ah"),meter("runtime","80 %")});
    assert(live.connected && live.grid_flow && live.house_flow && !live.reverse);
    assert(live.grid_voltage=="231 В" && live.output_voltage=="230 В");
    assert(live.grid_power=="1 700 Вт" && live.mode=="Зарядка" && live.direction==1);
    assert(live.reserve=="4 кВт·ч" && live.runtime=="~ 7 ч 0 мин" && live.today=="8,4 кВт·ч");
    assert(live.segments==26 && live.battery_power=="1 200 Вт");
    ha::EnergyValues outage({meter("grid","Нет"),meter("inverter","Есть"),meter("battery","210 W"),
        meter("runtime","380 min"),meter("outputVoltage","50 Hz"),meter("load","0.21 kW")});
    assert(outage.offline && !outage.grid_flow && outage.house_flow && outage.mode=="Разряд");
    assert(outage.output_voltage=="--" && outage.runtime=="6 ч 20 мин");
    ha::EnergyValues missing({meter("soc","101 %"),meter("load","0 W"),meter("reserve","12 Ah"),
        meter("runtime","76 %"),meter("batteryVoltage","unavailable")});
    assert(missing.segments==-1 && missing.runtime=="--" && missing.reserve=="--");
    assert(payload.find("sensor.soc")!=std::string::npos);
    ha::RefreshAsync();
    statuses={401};
    run(job);
    assert(ha::GetCachedEntities(error).size()==2 && error.find("401")!=std::string::npos);
    ha::SelectView(ha::View::Light);
    response="[[\"binary_sensor.grid\",\""+ha::Utc(time(nullptr)-5400)+"\",\"off\"]]";
    schedule="{}";
    history=R"([[{"state":"off","last_changed":"2024-01-01T00:00:00Z"}]])";
    run(job);
    cards=ha::GetCachedEntities(error,&page);
    assert(cards.size()==1 && cards[0].state=="Нет" && page.timeline.minute>=0);
    assert(page.timeline.grid_since.find("1 ч 30 мин")!=std::string::npos);

    assert(error.find("недоступен")!=std::string::npos && paths.back().find("filter_entity_id=binary_sensor.grid")!=std::string::npos);
    // A broken schedule must not invent an outage or discard the live grid state.
    response=R"([["binary_sensor.grid","","on"]])";
    schedule=R"([{"start":"bad","end":"bad"}])";
    history="[]";
    ha::RefreshAsync({},true);
    run(job);
    cards=ha::GetCachedEntities(error,&page);
    assert(cards.size()==1 && cards[0].state=="Есть" && page.timeline.today.empty());
    assert(error.find("недоступен")!=std::string::npos);
    if(page.timeline.minute>0)
        assert(!page.timeline.actual.empty() && error.find("устарела")!=std::string::npos);
    assert(page.timeline.grid_since.empty());
    // A selected queue still works when HA is offline. No stale grid status is presented as current.
    char date[20]{};
    time_t today=time(nullptr);
    tm local{};
    localtime_r(&today,&local);
    strftime(date,sizeof(date),"%d.%m.%Y",&local);
    schedule=std::string(R"({"data":{"date_today":")")+date+R"(","cherga_n":"3.2","no_data":false,
        "gpv_schedule":[{"start_time":"01:00","end_time":"01:30","status":1}]}})";
    statuses={401};
    ha::RefreshAsync({},true);
    run(job);
    cards=ha::GetCachedEntities(error,&page);
    assert(cards.size()==3 && cards[0].state=="Нет данных");
    assert(page.timeline.today.size()==1 && page.timeline.today[0].start==60);
    assert(error.find("3.2")!=std::string::npos && error.find("нет связи")!=std::string::npos);
    count=paths.size();
    response=R"([["binary_sensor.grid","","on"]])";
    history=R"([[{"state":"on","last_changed":"2024-01-01T00:00:00Z"}]])";
    ha::RefreshAsync({},true);
    run(job);
    cards=ha::GetCachedEntities(error,&page);
    assert(paths.size()==count+3 && cards.size()==3 && cards[0].state=="Есть");
    assert(page.timeline.today.size()==1 && page.timeline.today[0].end==90);
    ha::SelectView(ha::View::Home);
    run(job);
    assert(ha::GetCachedEntities(error,&page).empty() && page.index==1 && page.title=="B");
    // A round trip through Home must not clear the light snapshot or start a new fetch.
    auto tasks=launched;
    ha::SelectView(ha::View::Light);
    ha::RefreshAsync();
    ha::PollLight();
    assert(launched==tasks);
    cards=ha::GetCachedEntities(error,&page);
    assert(cards.size()==3 && cards[0].state=="Есть" && page.timeline.today.size()==1);
    // A background response belongs to Light even if Home is already visible.
    ha::RefreshAsync({},true);
    auto finishLight=run;
    auto lightJob=job;
    ha::SelectView(ha::View::Home);
    run(job);
    response=R"([["binary_sensor.grid","","off"]])";
    finishLight(lightJob);
    assert(ha::GetCachedEntities(error,&page).empty() && page.view==ha::View::Home);
    tasks=launched;
    ha::SelectView(ha::View::Light);
    cards=ha::GetCachedEntities(error,&page);
    assert(tasks==launched && cards.size()==3 && cards[0].state=="Нет");
    // Keep serving while a refresh is running. Drop a response after a settings change.
    ha::RefreshAsync({},true);
    ha::RefreshAsync({},true);
    assert(launched==tasks+1 && ha::GetCachedEntities(error).size()==3);
    response=R"([["binary_sensor.grid","","on"]])";
    schedule="{}";
    run(job);
    assert(ha::GetCachedEntities(error,&page).size()==3);
    assert(page.timeline.today.size()==1 && error.find("устарела")!=std::string::npos);
    ha::RefreshAsync({},true);
    ha::Invalidate();
    response=R"([["binary_sensor.grid","","off"]])";
    run(job);
    assert(ha::GetCachedEntities(error,&page).empty() && page.timeline.today.empty());
    ha::SelectView(ha::View::Home);
    run(job);
    ha::SelectView(ha::View::Energy);
    ha::SelectView(ha::View::Home);
    response=R"([["binary_sensor.grid","","on"],["sensor.soc","%","70"]])";
    run(job);
    assert(ha::GetCachedEntities(error,&page).empty() && page.view==ha::View::Home);
    setenv("TZ","EET-2EEST,M3.5.0/3,M10.5.0/4",1);
    tzset();
    auto now=ha::Instant("2026-12-27T07:00:00+02:00");
    ha::LightRefresh polling;
    assert(!polling.Begin(0,false,false));
    assert(!polling.Begin(now,false,false));
    assert(!polling.Begin(now+14,false,false));
    assert(polling.Begin(now+15,false,false));
    assert(!polling.Begin(now+20,true,true));
    polling.Finish(true);
    assert(!polling.Begin(now+3614,true,false));
    assert(polling.Begin(now+3615,false,false));
    polling.Finish(false);
    assert(!polling.Begin(now+3674,false,false));
    assert(polling.Begin(now+3675,false,false));
    polling.Finish(true);
    assert(polling.Begin(now+3680,true,true));
    polling.Finish(true);
    auto midnight=ha::Midnight(now,1);
    assert(polling.Begin(midnight-10,false,false));
    polling.Finish(true);
    assert(polling.Begin(midnight,false,false));
    polling.Finish(true);
    assert(!polling.Begin(now,false,false));
    assert(polling.Begin(now+15,false,false));
    assert(now==ha::Instant("2026-12-27T05:00:00.123456Z") && now>0);
    assert(!ha::Instant("2026-02-30T00:00:00Z"));
    ha::Timeline graph;
    assert(ha::sumy::ValidQueue("1.1") && ha::sumy::ValidQueue("6.2"));
    assert(!ha::sumy::ValidQueue("3.0") && !ha::sumy::ValidQueue("3.2&test"));
    CJsonUniquePtr plan(cJSON_Parse(R"({"data":{"date_today":"27.12.2026","cherga_n":"3.2","no_data":false,
      "gpv_schedule":[{"start_time":"17:00","end_time":"18:00","status":3},
                      {"start_time":"18:00","end_time":"18:30","status":1}],
      "lst_time_disc":[{"start_time":"18:00","end_time":"20:00"},{"start_time":"23:30","end_time":"00:00"}],
      "dict_tom":{"date_today":"28.12.2026","no_data":true}}})"));
    ha::sumy::Schedule parsed;
    assert(parsed.Parse(plan.get(),"3.2",now));
    assert(parsed.today.published && !parsed.tomorrow.published);
    const auto& bars=parsed.today.outages;
    assert(bars.size()==2 && bars[0].start==1080 && bars[0].end==1200);
    assert(bars[1].start==1410 && bars[1].end==1440);
    assert(!ha::sumy::Schedule{}.Parse(plan.get(),"3.1",now));
    assert(!ha::sumy::Schedule{}.Parse(plan.get(),"3.2",now+86400));
    assert(ha::sumy::Clock("24:01")==-1 && ha::sumy::Clock("23:60")==-1);
    CJsonUniquePtr events(cJSON_Parse(R"([{"state":"on","last_changed":"2026-12-26T22:00:00Z"},
        {"state":"unavailable","last_changed":"2026-12-26T23:00:00Z"},
        {"state":"off","last_changed":"2026-12-27T01:00:00Z"}])"));
    assert(graph.ParseHistory(events.get(),now));
    assert(graph.actual.size()==2 && graph.actual[0].powered && graph.actual[0].end==60);
    assert(!graph.actual[1].powered && graph.actual[1].start==180 && graph.actual[1].end==420);
    count=paths.size();
    dashboard = "[]";
    ha::Invalidate();
    ha::RefreshAsync();
    run(job);
    assert(ha::GetCachedEntities(error).empty() && error.empty() && paths.size()==count);
}
'''


class TestDashboard(unittest.TestCase):
    def test_ha_client(self):
        cjson = ROOT / "managed_components/espressif__cjson/cJSON"
        if not (cjson / "cJSON.c").exists():
            self.skipTest("ESP-IDF cJSON component not downloaded")
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            (directory / "freertos").mkdir()
            (directory / "device_clock.h").write_text('namespace device_clock { inline const char* GetTimezone(){return "Europe/Kyiv";} }')
            for header in ["freertos/FreeRTOS.h", "freertos/task.h", "http.h",
                           "network_interface.h", "system_info.h"]:
                (directory / header).touch()
            (directory / "board.h").write_text(FAKES)
            (directory / "test.cc").write_text(MAIN)
            subprocess.run(["cc", "-c", cjson / "cJSON.c", "-o", "json.o"], cwd=tmp, check=True)
            subprocess.run(["c++", "-std=c++20", "-I.", f"-I{ROOT / 'main'}", f"-I{cjson}",
                            ROOT / "main/home_assistant/ha_client.cc",
                            ROOT / "main/panel/panel_validation.cc",
                            "test.cc", "json.o", "-o", "test"], cwd=tmp, check=True)
            subprocess.run(["./test"], cwd=tmp, check=True)
