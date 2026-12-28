"""Check the wire format independently of the packer's struct definitions."""
import hashlib
import json
from pathlib import Path
import tempfile
import unittest

from scripts.panel_ota import package
from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import ec, utils


class PanelOtaTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.key = ec.generate_private_key(ec.SECP256R1())
        (self.root / "config").mkdir()
        (self.root / "partition_table").mkdir()
        self.config = self.root / "config/sdkconfig.json"
        self.config.write_text(json.dumps({"SUNTON_VOICE": True,
                                           "BOOTLOADER_APP_ROLLBACK_ENABLE": True}))
        (self.root / "CMakeCache.txt").write_text("BOARD_NAME:STRING=esp32-8048s050c-voice\n")
        (self.root / "partition_table/partition-table.bin").write_bytes(bytes(3072))
        (self.root / "generated_assets.bin").write_bytes(b"assets")
        (self.root / "xiaozhi.bin").write_bytes(b"\xe9app")

    def test_signed_header_binds_profile_layout_resources_and_image(self):
        data = package(self.root, self.key)
        self.assertEqual(data[:8], b"SUNOTA01")
        self.assertEqual(data[8:16], b"\x04\0\0\0\x06\0\0\0")
        self.assertEqual(data[16:64].rstrip(b"\0"), b"esp32-8048s050c-voice")
        self.assertEqual(data[224:], b"\xe9app")
        for start, content in [(64, bytes(3072)), (96, b"assets"), (128, data[224:])]:
            self.assertEqual(data[start:start+32], hashlib.sha256(content).digest())
        sig = utils.encode_dss_signature(int.from_bytes(data[160:192], "big"),
                                         int.from_bytes(data[192:224], "big"))
        verify = self.key.public_key().verify
        verify(sig, data[:160], ec.ECDSA(hashes.SHA256()))
        for offset in (0, 8, 16, 64, 96, 128):
            bad = bytearray(data[:160])
            bad[offset] ^= 1
            with self.assertRaises(InvalidSignature):
                verify(sig, bytes(bad), ec.ECDSA(hashes.SHA256()))

    def test_rejects_full_flash_and_missing_rollback(self):
        app = self.root / "xiaozhi.bin"
        app.write_bytes(b"\xe9" + bytes(0x3f0000))
        with self.assertRaises(ValueError):
            package(self.root, self.key)
        app.write_bytes(b"\xe9app")
        self.config.write_text('{"SUNTON_VOICE":true}')
        with self.assertRaises(ValueError):
            package(self.root, self.key)

    def test_streamed_upload_with_interrupted_write_and_readback_failure(self):
        import subprocess
        from test_startup_wake_word_hint import definition

        server = (Path(__file__).resolve().parents[2] / "main/panel/panel_server.cc").read_text()
        self.assertIn('"/api/v1/ota", HTTP_POST, Guarded<HandleOta>', server)
        source = self.root / "upload.cc"
        source.write_text(r'''
#include <algorithm>
#include <cassert>
#include <cstring>
#include <cstdint>
#include <memory>
#include <vector>
#define BOARD_NAME "esp32-8048s050c-voice"
#define ESP_LOGI(...)
using esp_err_t = int;
using esp_ota_handle_t = int;
constexpr int ESP_OK=0, ESP_FAIL=-1, ESP_PARTITION_TYPE_DATA=0, ESP_PARTITION_SUBTYPE_ANY=0,
              kDeviceStateIdle=0, OTA_WITH_SEQUENTIAL_WRITES=0;
constexpr size_t kChunk=4096;
struct Partition { size_t size=16384; } targetSlot, resources;
int covers=0, cover_starts=0;
struct Display {
    void SetFirmwareUpdateMode(bool on) {
        covers+=on?1:-1;
        cover_starts+=on;
    }
};
struct Board {
    static Board GetInstance() { return {}; }
    Display* GetDisplay() { static Display d; return &d; }
};
struct Application {
    static Application GetInstance() { return {}; }
    int GetDeviceState() { return kDeviceStateIdle; }
};
struct httpd_req_t {
    size_t content_len=224+5000, pos=0;
    std::vector<uint8_t> bytes=std::vector<uint8_t>(content_len, 0);
};
int httpd_req_recv(httpd_req_t* req, void* dst, size_t count) {
    count=std::min({count, req->bytes.size()-req->pos, size_t(37)});
    memcpy(dst, req->bytes.data()+req->pos, count);
    req->pos+=count;
    return count;
}
int esp_timer_get_time() { return 0; }
Partition* esp_ota_get_next_update_partition(void*) { return &targetSlot; }
Partition* esp_partition_find_first(int,int,const char*) { return &resources; }
int esp_ota_get_boot_partition() { return 1; }
int esp_ota_get_running_partition() { return 1; }
int SendError(httpd_req_t*,const char*,const char*) { return ESP_FAIL; }
int begins=0, aborts=0, writes=0, selects=0, reboots=0;
bool verified=true, compatible=true, intact=true;
int esp_ota_begin(Partition* slot,int,int* handle) {
    assert(slot==&targetSlot); *handle=1; ++begins; writes=0; return ESP_OK;
}
int esp_ota_write(int,const void*,size_t n) { writes+=n; return ESP_OK; }
int esp_ota_abort(int) { ++aborts; return ESP_OK; }
int esp_ota_end(int) { assert(writes==5000); return ESP_OK; }
int esp_ota_set_boot_partition(Partition* slot) {
    assert(slot==&targetSlot); ++selects; return ESP_OK;
}
int HandleReboot(httpd_req_t*) { ++reboots; return ESP_OK; }
bool MatchesFlash(Partition* p,size_t,const uint8_t*,uint8_t*) {
    assert(covers==1);
    return p==&targetSlot ? intact : compatible;
}
''' + definition(server, "struct OtaHeader") + r''';
bool VerifyHeader(const OtaHeader&,const uint8_t*) { return verified; }
''' + definition(server, "esp_err_t HandleOta(") + r'''
int main() {
    auto upload=[](int missing=0, bool wrong=false) {
        httpd_req_t req;
        OtaHeader header{};
        memcpy(header.magic,"SUNOTA01",8);
        strcpy(header.profile,wrong ? "other" : BOARD_NAME);
        header.assets_size=100;
        header.image_size=5000;
        memcpy(req.bytes.data(), &header, sizeof(header));
        req.bytes.resize(req.content_len-missing);
        return HandleOta(&req);
    };
    assert(upload(0,true)==ESP_FAIL);
    verified=false; assert(upload()==ESP_FAIL); verified=true;
    assert(cover_starts==0);
    compatible=false; assert(upload()==ESP_FAIL); compatible=true;
    assert(begins==0 && cover_starts==1 && covers==0);
    assert(upload(1)==ESP_FAIL && aborts==1 && writes==4096);
    intact=false; assert(upload()==ESP_FAIL); intact=true;
    assert(selects==0 && reboots==0 && covers==0);
    assert(upload()==ESP_OK && selects==1 && reboots==1 && covers==1);
}
''')
        exe = self.root / "upload"
        subprocess.run(["c++", "-std=c++17", source, "-o", exe], check=True)
        subprocess.run([exe], check=True)
