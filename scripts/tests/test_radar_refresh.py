"""Run radar timing rules with a deterministic monotonic clock."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

TEST = r'''
#include <cassert>
#include "radar/service.h"

int main() {
    radar::RefreshSchedule s;
    assert(s.Begin(0, false, false));             // initial idle tick
    assert(!s.Begin(1000, true, true));           // join in-flight request
    s.Finish(1500, true);
    assert(!s.Begin(14999, true, false));
    assert(s.Begin(15000, true, false));
    s.Finish(16000, true);
    assert(!s.Begin(30000, false, false));        // page closed
    assert(!s.Begin(134999, false, false));
    assert(s.Begin(135000, false, false));
    s.Finish(136000, true);
    assert(!s.Begin(137000, true, true));
    assert(s.Begin(141000, true, true));          // entering forces refresh
    s.Finish(142000, false);
    assert(!s.Begin(152000, true, false));
    assert(s.Begin(172000, true, false));         // retry after 30 s
    s.Invalidate();                               // changed district
    assert(!s.Begin(172500, true, false));
    s.Finish(173000, false);
    assert(s.Begin(178000, true, false));
    s.Finish(179000, false);
    assert(!s.Begin(210000, false, false));       // even errors respect background cadence
    assert(s.Begin(298000, false, false));

    // One tap queues one request during cooldown. Taps during a fetch join it.
    radar::RefreshSchedule manual;
    assert(manual.Begin(0,true,false));
    manual.Finish(1000,false);
    assert(!manual.Begin(1500,true,true) && manual.pending);
    assert(!manual.Begin(2500,true,true));
    assert(manual.Begin(6000,true,false) && !manual.pending);
    assert(!manual.Begin(6500,true,true) && !manual.pending);
    manual.Finish(7000,true);
    assert(!manual.Begin(12000,true,false));
    assert(manual.Begin(12001,true,true));

    radar::Frame cache;
    radar::Snapshot alerts,targets;
    alerts.alerts_ms=30000;
    alerts.level=radar::Level::Red;
    targets.targets_ms=22000;
    targets.total=7;
    cache.Publish(radar::Feed::Alerts,alerts,1000);
    assert(cache.data.valid && cache.data.level==radar::Level::Red && !cache.data.targets_ms);
    cache.Publish(radar::Feed::Threats,targets,9000);
    assert(cache.data.alerts_ms==22000 && cache.data.total==7);
    cache.Fail();
    assert(cache.failed && cache.received==9000);
    cache.Publish(radar::Feed::Alerts,alerts,20000);
    assert(!cache.failed && cache.data.targets_ms==11000);
    cache.Publish(radar::Feed::Alerts,alerts,32000);
    assert(cache.data.targets_ms==0 && cache.data.alerts_ms==30000);

    radar::OpeningPreview p;
    assert(!p.Show(true, 1, 10000, 10000, false));
    assert(p.Show(true, 1, 90000, 90000, true));
    assert(p.Show(false, 1, 91000, 91000, true));
    assert(!p.Show(false, 2, 92000, 0, true));    // replacement frame ends preview
    assert(p.Show(true, 2, 135000, 43000, true));
    assert(!p.Show(false, 2, 147000, 55000, true));
    assert(!p.Show(true, 2, 272000, 180000, true));
}
'''


class RadarRefreshTests(unittest.TestCase):
    def test_schedule_and_preview(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            (path / 'test.cc').write_text(TEST)
            subprocess.run(['c++', '-std=c++17', '-I', ROOT / 'main',
                            'test.cc', '-o', 'test'], cwd=path, check=True)
            subprocess.run([path / 'test'], cwd=path, check=True)
