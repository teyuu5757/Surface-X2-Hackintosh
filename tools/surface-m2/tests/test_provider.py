# SPDX-License-Identifier: MIT
"""Negative cases for the host observer. Only QEMU can establish runtime success."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "stage1-kernel"))
from k27_full import provider_state


class ProviderTests(unittest.TestCase):
    def setUp(self):
        self.values = {
            "_surface_m2_crypto_stage": 4, "_source_corecrypto14_status": 0,
            "_crypto_init": 1, "_g_crypto_funcs": 0x1234567800000000,
            "_prng_ready": 1, "_ks_rng_ctx": 0x1122334400000000,
            "_armcpu_gic_ready": 1, "_armcpu_timer_interrupts": 2, "_armcpu_irq_phase": 0,
            "_source_pthread_status": 0, "_pthread_functions": 1, "_surface_pt_pthread_kern": 1,
            "_pth_glob_hashtbl": 1, "_psynch_thcall": 1,
            "__ZZ13IOFindBSDRootE13mountAttempts": 0, "_rootvnode": 0,
        }

    def read(self, name, size=4):
        return self.values[name] & ((1 << (8 * size)) - 1)

    def test_complete(self):
        ok, report = provider_state(self.read, "timer")
        self.assertTrue(ok)
        self.assertNotIn("12345678", report)
        self.assertNotIn("11223344", report)

    def test_incomplete(self):
        for name, bad in (("_surface_m2_crypto_stage", 3), ("_source_corecrypto14_status", 5),
                          ("_crypto_init", 0), ("_g_crypto_funcs", 0), ("_prng_ready", 0),
                          ("_ks_rng_ctx", 0)):
            with self.subTest(field=name):
                saved = self.values[name]
                self.values[name] = bad
                self.assertFalse(provider_state(self.read, "crypto")[0])
                self.assertFalse(provider_state(self.read, "timer")[0])
                self.values[name] = saved

    def test_irq_needs_completed_dispatch(self):
        for name, bad in (("_armcpu_gic_ready", 0), ("_armcpu_timer_interrupts", 0), ("_armcpu_irq_phase", 2)):
            with self.subTest(field=name):
                saved = self.values[name]
                self.values[name] = bad
                self.assertTrue(provider_state(self.read, "crypto")[0])
                self.assertFalse(provider_state(self.read, "timer")[0])
                self.assertFalse(provider_state(self.read, "pthread")[0])
                self.values[name] = saved

    def test_pthread_requires_both_registration_and_init(self):
        self.assertTrue(provider_state(self.read, "pthread")[0])
        for name in ("_source_pthread_status", "_pthread_functions", "_surface_pt_pthread_kern",
                     "_pth_glob_hashtbl", "_psynch_thcall"):
            with self.subTest(field=name):
                self.values[name] ^= 1
                self.assertTrue(provider_state(self.read, "timer")[0])
                self.assertFalse(provider_state(self.read, "pthread")[0])
                self.values[name] ^= 1

    def test_root_search_is_distinct_from_mount(self):
        self.assertFalse(provider_state(self.read, "root-search")[0])
        self.values["__ZZ13IOFindBSDRootE13mountAttempts"] = 1
        ok, report = provider_state(self.read, "root-search")
        self.assertTrue(ok)
        self.assertIn("root_vnode=0", report)
        self.values["_psynch_thcall"] = 0
        self.assertFalse(provider_state(self.read, "root-search")[0])
        with self.assertRaises(ValueError):
            provider_state(self.read, "unknown")


if __name__ == "__main__":
    unittest.main()
