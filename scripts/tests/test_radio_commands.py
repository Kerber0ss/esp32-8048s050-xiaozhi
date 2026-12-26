"""Check the voice stop/cancel matching used by Application."""

import os
import pathlib
import shlex
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
HEADER = ROOT / "main" / "radio" / "stop_command.h"


class RadioCommandTests(unittest.TestCase):
    def test_stop_and_cancel_commands(self):
        compiler = shlex.split(os.environ.get("CXX", "c++"))
        if not compiler or shutil.which(compiler[0]) is None:
            self.skipTest("requires a host C++ compiler")
        driver = f'''
            #include <cassert>
            #include "{HEADER}"

            int main() {{
                using radio::IsCancelCommand;
                using radio::IsStopCommand;

                assert(IsStopCommand("Выключи радио", false));
                assert(IsStopCommand("Джарвис, выключи радио!", false));
                assert(IsStopCommand("Дарвис, Вык Радио.", true));
                assert(!IsStopCommand("Вык Радио", false));
                assert(!IsStopCommand("Включи радио", false));
                assert(!IsStopCommand("Выключи радио погромче", false));
                assert(IsStopCommand("Джарвис, выключи.", true));
                assert(!IsStopCommand("Джарвис, выключи.", false));
                assert(IsStopCommand("Выключи радион.", false));
                assert(!IsStopCommand("Включи радио", false));
                assert(!IsStopCommand("Выключи радио погромче", false));

                assert(IsCancelCommand("Всё, отмена"));
                assert(IsCancelCommand("Джарвис, отмена!"));
                assert(IsCancelCommand("все отмена"));
                assert(!IsCancelCommand("включи радио"));
            }}
        '''
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory)
            source = path / "commands.cc"
            source.write_text(driver, encoding="utf-8")
            executable = path / "commands"
            compiled = subprocess.run(
                compiler + ["-std=c++23", str(source), "-o", str(executable)],
                capture_output=True, text=True,
            )
            self.assertEqual(compiled.returncode, 0, compiled.stdout + compiled.stderr)
            result = subprocess.run([str(executable)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
