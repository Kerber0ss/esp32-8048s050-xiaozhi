"""Exercise the firmware's actual NEPTUN decoder and RGB565 rasterizer offline."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
TEST = r'''
#include <cassert>
#include <string>
#include <vector>
#include "radar/map.h"
using namespace radar;
int main() {
    std::string prefix = R"({"generatedAt":1800000000,
        "sources":{"alerts":{"fresh":true,"age":4},
        "targets":{"fresh":true,"age":1,"ttl":30,"snapshotAge":22}},
        "districts":[],"regions":[{"id":"oblast:волинська","level":"red"}],"targets":[)";
    std::string item = R"({"kind":"missile","lat":49,"lon":30,"heading":90})";
    auto json = prefix + item + R"(,{"areaOnly":true},{"lon":999,"lat":48}]})";
    Snapshot data;
    assert(Parse(json,data,1800000002));
    assert(data.alerts_ms==24000 && data.targets_ms==6000);
    assert(data.levels[3]==Level::Red);
    assert(data.n==1 && data.area==1 && data.skipped==1);
    assert(data.markers[0].kind==Kind::Missile && data.markers[0].heading==90);
    std::vector<uint16_t> a(Width*Height+1), b(a.size());
    Paint(a.data(),data,true,true);
    Paint(b.data(),data,true,false);
    assert(a!=b && a.back()==0 && b.back()==0);
    Paint(a.data(),data,false,false);
    assert(a!=b);
    int district=AreaIndex("raion:конотопський");
    assert(IsDistrict(district) && !IsDistrict(Parent(district)));
    assert(IsDistrict(AreaIndex("oblast:м. київ")));
    assert(!IsDistrict(AreaIndex("missing")));
    int options=0;
    for(int i=1;Parent(i);++i) options+=IsDistrict(i);
    assert(options==138);
    std::string local=R"({"generatedAt":1800000000,
        "sources":{"alerts":{"fresh":true,"age":0},"targets":{"fresh":true,"age":0}},
        "regions":[],"districts":[{"id":"raion:конотопський","level":"red",
        "alerts":[{"level":"red","since":"2027-01-15T05:38:00.121Z"}]}],
        "targets":[{"districtId":"raion:конотопський","kind":"drone","count":3,"lat":49,"lon":30},
        {"districtId":"raion:конотопський","kind":"missile","count":null,"lat":48,"lon":28},
        {"kind":"recon","districtId":null,"areaOnly":true},
        {"kind":"drone","districtId":"other","count":12,"lat":49,"lon":32}]})";
    Snapshot detail;
    assert(Parse(local,detail,1800000000,district));
    assert(detail.total==4 && detail.drones==3 && detail.missiles==1);
    assert(detail.level==Level::Red && (detail.generated-detail.since)/60==142);
    assert(detail.markers[0].heading==-1);
    // Check nose direction after raster rotation, including screen Y increasing down.
    for(int h=0;h<360;h+=90){
        data.markers[0].heading=h;
        Paint(a.data(),data,true,true);
        int p=data.markers[0].y*Width+data.markers[0].x;
        int dir=h==0?-Width:h==90?1:h==180?Width:-1;
        assert(a[p+dir*6]==a[p] && a[p-dir*5]!=a[p]);
    }
    Snapshot stale;
    assert(Parse(json,stale,1800000032));
    assert(!stale.alerts_ms && !stale.targets_ms);
    Snapshot bad;
    assert(!Parse(json+"garbage",bad,0));
    assert(!Parse("{}",bad,0));
    assert(!Parse(std::string(30,'[')+std::string(30,']'),bad,0));
    assert(!Parse(prefix+item,bad,0));
    Snapshot full;
    for(int i=0;i<130;++i) prefix+=item+",";
    assert(Parse(prefix+item+"]}",full,0));
    assert(full.n==128 && full.skipped==3);
}
'''


class RadarMapTests(unittest.TestCase):
    def test_decode_and_paint(self):
        cjson = ROOT / 'managed_components/espressif__cjson/cJSON'
        if not (cjson / 'cJSON.c').exists():
            self.skipTest('ESP-IDF cJSON component not downloaded')
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)
            (path / 'test.cc').write_text(TEST)
            subprocess.run(['cc', '-c', cjson / 'cJSON.c', '-o', 'json.o'], cwd=path, check=True)
            subprocess.run(['c++', '-std=c++20', '-I', ROOT / 'main', '-I', cjson,
                            ROOT / 'main/radar/map.cc', 'test.cc', 'json.o', '-o', 'test'],
                           cwd=path, check=True)
            subprocess.run([path / 'test'], cwd=path, check=True)
