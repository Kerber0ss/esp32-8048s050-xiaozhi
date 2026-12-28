"""Run the actual panel backup logic against a simulated board."""

from pathlib import Path
import shutil
import subprocess
import unittest


ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(shutil.which("node"), "requires Node.js")
class SettingsBackupTest(unittest.TestCase):
    def test_backup(self):
        html = (ROOT / "main/panel/panel_ui.html").read_text()
        model = html.split("// Settings backup v1.")[1].split("\n", 1)[1].split("// End backup model")[0]
        subprocess.run(["node", "-"], input=model + r"""
const assert = require('node:assert/strict');
const powerLabels={grid:'Grid'}, haIcons=['','lamp'];
const state={
  settings:{audio:{volume:25},screen:{brightness:75,theme:'dark'},clock:{timezone:'UTC'},
    modules:{weather:true,radio:true,home_assistant:true},ssid:'SECRET'},
  'screen-timers':{dark_enabled:false,start:1260,end:480,idle_enabled:true,minutes:true,delay:5,brightness:10},
  'home-assistant/dashboard':{pages:[{title:'Дом',cards:[{id:'light.one',name:'Свет',box:[0,0,1,1],icon:1}]}],
    energy:{grid:'binary_sensor.grid',queue:'3.2'}},
  'radio/export':{stations:[{name:'Jazz',id:'ab',url:'https://example.org/live',favorite:true}]},
  'wake-word':{model:'jarvis',enabled:true,supported:true,available:[{model:'jarvis'}],threshold:0.6},
  radar:{district:'city',areas:[['city','City','city']]},
  weather:{source:'open-meteo',city:'City',has_location:true,country:'UA',latitude:50,longitude:31,key:'SECRET'}
};
let writes=0, fail=false;
async function api(method,path,body) {
  const name=path.slice('/api/v1/'.length);
  if(method==='GET') return structuredClone(state[name]);
  writes++;
  if(name==='weather') {
    state.weather.city=body.city;
    if(fail) {fail=false;throw Error('interrupted');}
  } else if(name==='screen-timers') state[name]=structuredClone(body);
  else assert.fail(name);
}
(async()=>{
  const {data,context}=await backupSnapshot();
  assert.deepEqual(context.districts,['city']);
  const raw=encodeBackup(data);
  assert(!raw.includes('SECRET'));
  assert.deepEqual(decodeBackup(raw),data);
  assert.equal((await backupSnapshot(false)).data.radio,null);
  for(const bad of ['{',raw.slice(0,-2),raw.replace('"version":1','"version":2'),
      raw.replace(backupBoard,'another'),raw.replace('"volume":25','"volume":26'),' '.repeat(32769)])
    assert.throws(()=>decodeBackup(bad));
  for (const edit of [x=>x.device.volume=101,x=>x.weather.key='SECRET',
      x=>x.weather.location.latitude=99,x=>x.dashboard.energy.queue='7.1',
      x=>x.dashboard.pages[0].cards[0].box=[4,0,1,1],x=>x.radio[0].url+='?token=SECRET',
      x=>x.timers.end=x.timers.start,x=>x.wake.threshold=1]) {
    const bad=structuredClone(data);
    edit(bad);
    assert.throws(()=>encodeBackup(bad));
  }
  assert.equal(writes,0);
  const next=structuredClone(data);
  next.timers.delay=19;
  next.weather.city='Other';
  fail=true;
  await assert.rejects(restoreBackup(['timers','weather'],data,next),/interrupted/);
  assert.deepEqual((await backupSnapshot()).data,data);
  await restoreBackup(['timers'],data,next);
  assert.equal(state['screen-timers'].delay,19);
  await assert.rejects(restoreBackup(['timers'],data,next),/изменились/);
  assert.equal(state.weather.key,'SECRET');
  state['radio/export'].stations[0].url='https://user:SECRET@example.org/live';
  assert.equal((await backupSnapshot()).data.radio,null);
})().catch(err=>{console.error(err);process.exitCode=1;});
""", text=True, check=True)
