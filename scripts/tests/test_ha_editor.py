"""Regression checks for the offline Home Assistant editor."""
import json
import re
import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


class HaEditorTests(unittest.TestCase):
    def test_persistent_icons(self):
        web = (ROOT / "main/panel/ha_icons.inc").read_text()
        names = json.loads(re.search(r"const haIcons = (\[.*\]);", web).group(1))
        board = (ROOT / "main/home_assistant/ha_icons.inc").read_text()
        glyphs = re.findall(r"MATERIAL_SYMBOLS_(\w+),", board)
        self.assertEqual(glyphs[:12], [
            "DEVICE_THERMOSTAT", "BATTERY_ANDROID_FRAME_BOLT", "BRIGHTNESS_6",
            "POWER_SETTINGS_NEW", "HOME", "LOCK", "WIFI", "MUSIC_NOTE",
            "FAVORITE", "SCHEDULE", "NOTIFICATIONS", "STAR",
        ])
        self.assertEqual(len(set(glyphs)), 95)
        self.assertEqual(names[96:98], ["Лампочка", "Лампочка включена"])
        self.assertEqual(len(names), 102)
        font = ROOT / "managed_components/78__xiaozhi-fonts/include/material_symbols.h"
        if font.exists():
            self.assertEqual(set(glyphs), set(re.findall(
                r'#define MATERIAL_SYMBOLS_(\w+) "', font.read_text())))

    @unittest.skipUnless(shutil.which("node"), "Node.js unavailable")
    def test_energy_search(self):
        panel = (ROOT / "main/panel/panel_ui.html").read_text()
        source = panel[panel.index("function powerChoices"):panel.index("function drawPower")]
        subprocess.run(["node", "-e", source + r"""
const assert=require("node:assert/strict");
const rows=[
  ["sensor.unusual_value","Мой резерв","47"],
  ["binary_sensor.grid_connected","Сеть","on"],
  ["sensor.grid_voltage","Сеть","230"],
  ["switch.test","Сеть","off"]
];
const haCatalog=new Map(rows.map(row=>[row[0],row]));
assert.deepEqual(powerChoices("soc",""),rows.slice(0,3));
assert.deepEqual(powerChoices("grid",""),[rows[1]]);
assert.deepEqual(powerChoices("soc","  РЕЗЕРВ  unusual "),[rows[0]]);
assert.deepEqual(powerChoices("runtime","GRID_"),rows.slice(1,3));
assert.deepEqual(powerChoices("load","notfound"),[]);
"""], check=True)
