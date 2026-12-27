"""Exercise the in-tree station picker with a deterministic event loop and fake radio."""
from pathlib import Path
import subprocess
import tempfile
import unittest

SRC = Path(__file__).resolve().parents[2] / "third_party/esp-wifi-connect"

DRIVER = r"""
#include <cassert>
#include <functional>
#include <cstring>
#include "wifi_picker.h"
#include "ssid_manager.h"

using P = WifiPicker;
using A = P::Action;
using S = P::State;
class WifiStation {
public:
    bool online = true;
    std::string ssid_="home", password_="original";
    int reconnect_count_=0;
    std::function<void(std::string)> on_connect_;
    bool IsConnected(){return online;}
    void StartScan(){assert(false);}
    void attach(){P::Attach(this);}
    void scan(){assert(P::ScanDone(*this,true));}
    void lost(int reason){online=false; assert(P::Disconnected(*this,reason));}
    void ip(){online=true; P::GotIp(*this);}
};
SsidManager::SsidManager() = default;
SsidManager::~SsidManager() = default;
void SsidManager::AddSsid(const std::string& name,const std::string& key,uint8_t){
    for(auto& row:ssid_list_) if(row.ssid==name){row.password=key;return;}
    ssid_list_.insert(ssid_list_.begin(),{name,key});
}
void SsidManager::RemoveSsid(int index){ssid_list_.erase(ssid_list_.begin()+index);}
void SsidManager::SetDefaultSsid(int index){std::swap(ssid_list_.front(),ssid_list_[index]);}
#define ESP_EVENT_DEFINE_BASE(name) int name
enum {ESP_OK,ESP_EVENT_ANY_ID,WIFI_AUTH_OPEN,WIFI_AUTH_WPA_PSK,WIFI_STORAGE_RAM,
      WIFI_ALL_CHANNEL_SCAN,WIFI_IF_STA,WIFI_REASON_AUTH_FAIL,WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT,
      WIFI_REASON_HANDSHAKE_TIMEOUT,WIFI_REASON_NO_AP_FOUND};
void (*callback)(void*,int,int,void*);
void* ctx;
using esp_event_handler_instance_t = int;
int esp_event_handler_instance_register(int,int,decltype(callback) cb,void* arg,int*){
    callback=cb;ctx=arg;return 0;
}
void esp_event_handler_instance_unregister(int,int,int){}
int esp_event_post(int b,int id,void* data,size_t,int){callback(ctx,b,id,data);return 0;}
struct wifi_config_t {struct {char ssid[32], password[64];int scan_method,listen_interval;
                              struct {int authmode;} threshold;} sta;};
struct wifi_ap_record_t {char ssid[33];int rssi,authmode;};
std::vector<wifi_ap_record_t> aps={{"guest",-35,WIFI_AUTH_OPEN},{"guest",-65,WIFI_AUTH_OPEN},
                                   {"home",-74,WIFI_AUTH_WPA_PSK},{"",-90,WIFI_AUTH_OPEN}};
long long clock_us=0;
auto esp_timer_get_time(){return clock_us;}
int esp_wifi_scan_get_ap_num(uint16_t* count){*count=aps.size();return 0;}
int esp_wifi_scan_get_ap_record(wifi_ap_record_t* ap){*ap=aps.front();aps.erase(aps.begin());return 0;}
void esp_wifi_clear_ap_list(){aps.clear();}
int esp_wifi_scan_start(void*,bool block){assert(!block);return 0;}
void esp_wifi_scan_stop(){}
int esp_wifi_set_storage(int type){assert(type==WIFI_STORAGE_RAM);return 0;}
int esp_wifi_disconnect(){return 0;}
int esp_wifi_connect(){return 0;}
wifi_config_t config;
int esp_wifi_set_config(int,wifi_config_t* c){config=*c;return 0;}
#include "wifi_picker.cc"
int main(){
    WifiStation station;
    station.attach();
    auto& db=SsidManager::GetInstance();
    db.AddSsid("home","original");
    const auto& profiles=db.GetSsidList();
    P::View result;
    assert(P::Request(A::Scan));
    assert(!P::Request(A::Scan));
    station.scan();
    assert(P::Read(result) && result.rows.size()==2 && result.state==S::Ready);
    assert(result.rows[0].signal==-35 && !result.rows[0].locked);
    assert(result.rows[1].current && result.rows[1].locked && result.rows[1].saved);
    assert(!P::Request(A::Join,"",""));
    assert(!P::Request(A::Join,std::string(33,'x'),""));
    assert(!P::Request(A::Join,"home","short"));
    assert(P::Request(A::Join,"home","incorrect"));
    station.lost(0);
    assert(profiles.front().password=="original");
    station.lost(WIFI_REASON_AUTH_FAIL);
    assert(P::Read(result) && result.state==S::Password);
    assert(std::string(config.sta.password)=="original");
    station.ip();
    assert(P::Read(result) && result.rows[1].current);
    assert(P::Request(A::Join,"guest"));
    station.lost(0);
    clock_us+=26000000; P::Tick();
    station.lost(0);
    assert(profiles.size()==1 && station.ssid_=="home");
    station.ip();
    assert(P::Request(A::Join,"guest"));
    station.lost(0);
    assert(profiles.size()==1);
    station.ip();
    assert(P::Read(result) && result.state==S::Connected && profiles.front().ssid=="guest");
    assert(P::Request(A::Forget,"guest") && profiles.size()==2);
    assert(P::Request(A::Join,"home"));
    station.lost(0);
    assert(std::string(config.sta.password)=="original");
    station.ip();
    assert(profiles.front().ssid=="home");
    assert(P::Request(A::Forget,"guest") && profiles.size()==1);
}
"""


class WifiPickerTests(unittest.TestCase):
    def test_station_events(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            for header in ("esp_wifi.h", "esp_timer.h", "wifi_station.h"):
                (root / header).touch()
            (root / "esp_event.h").write_text("#pragma once\n#include <cstdint>\nusing esp_event_base_t=int;")
            subprocess.run(["c++", "-std=c++20", "-I.", f"-I{SRC}", f"-I{SRC / 'include'}",
                            "-x", "c++", "-", "-o", "test"], input=DRIVER,
                           text=True, cwd=root, check=True)
            subprocess.run(["./test"], cwd=root, check=True)
