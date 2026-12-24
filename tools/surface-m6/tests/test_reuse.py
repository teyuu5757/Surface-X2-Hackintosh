# SPDX-License-Identifier: MIT
"""Exercise unchanged driver components on the host, without any device I/O."""

from pathlib import Path
import subprocess
import tempfile
import unittest


HERE = Path(__file__).resolve().parent
TOOLS = HERE.parents[1]
KC = TOOLS / "stage1-kc"


class DriverReuse(unittest.TestCase):
    def run_host(self, component, *sources):
        src = KC / ("native-" + component)
        cxx = any(Path(name).suffix == ".cpp" for name in sources)
        compiler = ["clang++", "-std=c++17"] if cxx else ["clang", "-std=c11"]
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "check"
            subprocess.run([*compiler, "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-I", src, *(src / name for name in sources), "-o", exe],
                           check=True)
            subprocess.run([exe], check=True, timeout=30)

    def test_battery_estimator(self):
        self.run_host("display", "test_battery_policy.cpp")

    def test_touch_transport(self):
        self.run_host("input", HERE / "touch.c", "hid-rdesc.c", "i2c-hid.c", "geni-i2c.c")

    def test_wifi_quality(self):
        self.run_host("wifi", "test_wifi_quality.cpp")

    def test_wifi_scan_policy(self):
        self.run_host("wifi", HERE / "scan.c")

    def test_bluetooth_h4_coexistence(self):
        self.run_host("bt", TOOLS / "stage5-wifi/test_bt_h4_coex.c", "X1EBtH4.c")


if __name__ == "__main__":
    unittest.main()
