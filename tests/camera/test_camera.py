# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.1.10. The cameras' parts that need no hardware, and what keeps them private."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
FLAGS = ["-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address,undefined"]


class Camera(unittest.TestCase):
    def test_parts(self):
        with tempfile.TemporaryDirectory() as tmp:
            objects = []
            for part in ("drivers/camera/SurfaceISP.c", "drivers/touch/i2c-hid/geni-i2c.c"):
                objects.append(Path(tmp) / (Path(part).name + ".o"))
                subprocess.run(["clang", "-c", "-Wall", "-g", "-fsanitize=address,undefined", ROOT / part, "-o", objects[-1]], check=True)
            tool = Path(tmp) / "test"
            subprocess.run(["clang++", "-std=c++20", *FLAGS, Path(__file__).with_name("test_camera.cpp"), *objects, "-o", tool], check=True)
            done = subprocess.run([tool], capture_output=True, text=True)
            self.assertEqual((done.returncode, done.stdout.splitlines()[-1:]), (0, ["PASS"]), done.stderr[-2000:])

    def test_light(self):
        """No camera gets power before its light is on, and the light goes last. Only the system's camera service, or root, may ask."""
        board = (ROOT / "drivers/camera/CameraBoard.h").read_text()
        power = board[board.index("int power(Lens lens, bool on)"):board.index("int identify(")]
        self.assertLess(power.index("light(lens, true)"), power.index("rail(r.rail, r.millivolts, true)"))
        self.assertLess(power.index("rail(w.rails[i].rail, 0, false)"), power.index("light(lens, false)"))
        self.assertEqual(board.count("light(lens, false)"), 1)
        driver = (ROOT / "drivers/camera/SurfaceCamera.cpp").read_text()
        client = driver[driver.index("IOReturn SurfaceCamera::newUserClient"):]
        self.assertLess(client.index("who != cameraServer && who"), client.index("OSTypeAlloc"))
        self.assertIn("uid_t cameraServer = 262;", driver)


if __name__ == "__main__":
    unittest.main()
