"""Exercise the panel's real password and session code with a host PSA build."""

import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]


class PanelAuthTest(unittest.TestCase):
    def test_gate_and_browser_only_configuration(self):
        server = (ROOT / 'main/panel/panel_server.cc').read_text()
        self.assertIn('uri.handler = Dispatch;', server)
        self.assertIn('!auth::Allow(SessionCookie(req))', server)
        self.assertIn('HTTP_POST, Guarded<AuthAction>', server)
        self.assertIn('HttpOnly; SameSite=Strict', server)
        html = (ROOT / 'main/panel/panel_ui.html').read_text()
        device = html.split('id="tab-device"')[1].split('</section>')[0]
        self.assertIn('id="access-enabled" type="checkbox" role="switch">', device)
        self.assertIn('id="backup-save"', device)
        self.assertNotIn('data-tab="backup"', html)
        self.assertNotIn('data-tab="access"', html)

    @unittest.skipUnless(os.environ.get('PANEL_PSA_LIBS'), 'requires host TF-PSA-Crypto')
    def test_sessions_and_recovery(self):
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            (folder/'freertos').mkdir()
            for header in ['esp_random.h','esp_timer.h','freertos/FreeRTOS.h','freertos/task.h','nvs.h']:
                (folder/header).touch()
            test = folder/'panel_auth_test.cc'
            test.write_text(r'''
#include <cassert>
#include <cstring>
#include <vector>
#include <cstdint>
#include <string>
#include <cstdlib>

int64_t now = 111;
int64_t esp_timer_get_time() { return now; }
void esp_fill_random(void* out, size_t size) {
    auto* bytes=static_cast<uint8_t*>(out);
    while(size--) *bytes++=std::rand();
}
constexpr int ESP_OK=0,ESP_ERR_NVS_NOT_FOUND=1,NVS_READONLY=0,NVS_READWRITE=1;
using nvs_handle_t=int;
static std::vector<uint8_t> blob,legacy_blob;
bool broken=false;
int nvs_open(const char*,int,nvs_handle_t* h){ *h=1;return broken?2:ESP_OK; }
int nvs_get_blob(int,const char* key,void* ptr,size_t* n){
    auto& src=std::strcmp(key,"access_v1")==0?legacy_blob:blob;
    if(src.empty())return ESP_ERR_NVS_NOT_FOUND;
    assert(*n>=src.size());
    *n=src.size(); memcpy(ptr,src.data(),*n);return ESP_OK;
}
int nvs_set_blob(int,const char* key,const void* ptr,size_t n){
    auto* p=static_cast<const uint8_t*>(ptr);
    auto& dst=std::strcmp(key,"access_v2")==0?blob:legacy_blob;
    dst.assign(p,p+n);return ESP_OK;
}
int nvs_erase_key(int,const char* key){
    auto& dst=std::strcmp(key,"access_v1")==0?legacy_blob:blob;
    if(dst.empty())return ESP_ERR_NVS_NOT_FOUND;
    dst.clear();return ESP_OK;
}
int nvs_commit(int){return ESP_OK;}
void nvs_close(int){}
constexpr int tskIDLE_PRIORITY=0,pdPASS=1;
using UBaseType_t=unsigned;
void vTaskDelete(void*){}
void (*worker)(void*);
void* args;
int xTaskCreate(void (*f)(void*),const char*,int,void* arg,UBaseType_t priority,void*){
    assert(priority==tskIDLE_PRIORITY+1);
    worker=f;args=arg;return pdPASS;
}
#include "panel_auth.cc"
using namespace panel::auth;
Reply run(Action action,std::string current,std::string pass,Result want=Result::Success){
    Reply start,r;
    assert(Begin(action,current,pass,start)==Result::Pending);
    assert(Finish(start.ticket,r)==Result::Pending);
    assert(Begin(action,current,pass,r)==Result::Busy);
    worker(args);
    assert(Finish("wrong",r)==Result::Invalid);
    assert(Finish(start.ticket,r)==want);
    Reply second;
    assert(Finish(start.ticket,second)==want);
    assert(second.cookie==r.cookie && second.recovery==r.recovery);
    return r;
}
int main(){
    // Independent PBKDF2-HMAC-SHA256 vector for the legacy access_v1 parameters.
    assert(psa_crypto_init()==PSA_SUCCESS);
    LegacyCredential vector_record;
    for(size_t i=0;i<vector_record.salt.size();i++) vector_record.salt[i]=i;
    const Digest expected={
        0xf7,0xe3,0xce,0x07,0x6a,0x83,0x15,0x96,0xe5,0x62,0xd8,0xe2,0x1d,0x79,0x5a,0x85,
        0xea,0x41,0x3c,0x2c,0x13,0x5c,0x1a,0x2f,0x9c,0x23,0xa4,0x6a,0xda,0x3b,0x17,0x15
    };
    Digest actual;
    DeriveLegacy("проверка",vector_record,actual);
    assert(actual==expected);
    const Digest long_password_expected={
        0xcd,0x77,0xe3,0xc7,0x36,0xf3,0x47,0x73,0x6a,0xe3,0x8b,0xab,0x03,0x3c,0x31,0xeb,
        0xc3,0xb6,0xf4,0x15,0xa4,0xa3,0xb9,0xab,0x0c,0xe1,0xf1,0xd6,0x43,0x01,0x2e,0xd0
    };
    DeriveLegacy(std::string(100,'x'),vector_record,actual);
    assert(actual==long_password_expected);
    broken=true;
    assert(!Allow(""));
    broken=false;
    assert(Allow(""));
    Reply r;
    assert(Begin(Action::Enable,"","short",r)==Result::Invalid);
    auto a=run(Action::Enable,"","test password");
    assert(blob.size()==sizeof(Credential));
    assert(std::string(blob.begin(),blob.end()).find("test password")!=std::string::npos);
    assert(legacy_blob.empty());
    assert(!Allow("") && Allow(a.cookie) && !Allow(a.cookie+"x"));
    assert(!a.recovery.empty() && !Allow(a.recovery));
    assert(Begin(Action::Enable,"","new password",r)==Result::Unavailable);
    ClearSessions();
    mode=Mode::StorageError;
    assert(!Allow(a.cookie));
    run(Action::Login,"wrong password","",Result::Invalid);
    auto b=run(Action::Login,"test password","");
    assert(Allow(b.cookie));
    const auto logged_out_ticket=completion.ticket;
    Logout(b.cookie);
    assert(!Allow(b.cookie));
    assert(Finish(logged_out_ticket,r)==Result::Invalid);
    Reply login;
    assert(Begin(Action::Login,"test password","",login)==Result::Pending);
    worker(args);
    assert(Finish(login.ticket,r)==Result::Success);
    now+=30LL*1000000;
    assert(Finish(login.ticket,r)==Result::Invalid);
    auto c=run(Action::Change,"test password","new password");
    assert(Allow(c.cookie) && c.recovery!=a.recovery);
    run(Action::Recover,a.recovery,"invalidated",Result::Invalid);
    auto d=run(Action::Recover,c.recovery,"после сброса");
    assert(Allow(d.cookie) && !Allow(c.cookie));
    now+=8LL*3600*1000000;
    assert(!Allow(d.cookie));
    for(int i=1;i<=5;i++)
        run(Action::Recover,"invalid code","password",i==5?Result::Limited:Result::Invalid);
    assert(Begin(Action::Login,"после сброса","",r)==Result::Limited);
    now+=60000000;
    run(Action::Disable,"после сброса","");
    assert(Allow("") && blob.empty() && legacy_blob.empty());
    assert(Begin(Action::Enable,"","abandoned",r)==Result::Pending);
    ClearSessions(); worker(args);
    Reply gone;
    assert(Finish(r.ticket,gone)==Result::Invalid && Allow(""));
    // A legacy access_v1 hash migrates to a plaintext access_v2 record on login.
    vector_record.password=expected;
    assert(HashCode("recovery-code",vector_record.recovery));
    legacy_blob.assign(reinterpret_cast<const uint8_t*>(&vector_record),
                       reinterpret_cast<const uint8_t*>(&vector_record)+sizeof(vector_record));
    mode=Mode::StorageError; saved={}; legacy=false;
    assert(GetMode()==Mode::Protected);
    auto legacy_login=run(Action::Login,"проверка","");
    assert(Allow(legacy_login.cookie));
    assert(legacy_blob.empty() && blob.size()==sizeof(Credential) && !legacy);
    assert(std::string(blob.begin(),blob.end()).find("проверка")!=std::string::npos);
    auto migrated_login=run(Action::Login,"проверка","");
    assert(Allow(migrated_login.cookie));
    auto recovered=run(Action::Recover,"recovery-code","после сброса");
    assert(Allow(recovered.cookie) && !Allow(migrated_login.cookie));
}
''')
            cifra = ROOT / 'third_party/cifra'
            objects = []
            for name in ('blockwise', 'chash', 'hmac', 'pbkdf2', 'sha256'):
                obj = folder / f'{name}.o'
                subprocess.run(shlex.split(os.environ.get('CC', 'cc')) + [
                    '-std=gnu99', '-O2', '-I', cifra, '-I', cifra/'ext',
                    '-c', cifra/f'{name}.c', '-o', obj
                ], check=True)
                objects.append(obj)
            binary=folder/'test'
            subprocess.run(shlex.split(os.environ.get('CXX','c++')) + [
                '-std=c++23', '-I',folder,'-I',ROOT/'main/panel','-I',cifra,
                *shlex.split(os.environ.get('PANEL_PSA_CFLAGS','')),test,*objects,
                *shlex.split(os.environ['PANEL_PSA_LIBS']),'-o',binary
            ],check=True)
            subprocess.run([binary],check=True)
