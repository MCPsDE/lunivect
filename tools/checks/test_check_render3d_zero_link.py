#!/usr/bin/env python3
"""Unit tests for tools/checks/check_render3d_zero_link.py (T6-R3D-01)."""
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import check_render3d_zero_link as guard


SAMPLE_OFF_MAP = """
 0001:00001000       lnv_context_create        0000000180002000 f   lunivect_core:context.c.obj
 0001:00004000       lnv_gpu_device_create     0000000180005000 f   lunivect_gpu:device.c.obj
"""

SAMPLE_ON_MAP = SAMPLE_OFF_MAP + """
 0001:00010000       lnv_r3d_create                      0000000180011000 f   lunivect_render3d:r3d_core.c.obj
 0001:00011000       lnv_r3d_mat4_look_at                0000000180012000 f   lunivect_render3d:r3d_math.c.obj
 0001:00012000       lnv_r3d_mesh_create                 0000000180013000 f   lunivect_render3d:r3d_mesh_mat.c.obj
 0001:00013000       lnv_r3d_begin                       0000000180014000 f   lunivect_render3d:r3d_frame.c.obj
 0001:00014000       lnv_r3d_env_create_procedural_sky   0000000180015000 f   lunivect_render3d:r3d_ibl_csm.c.obj
 0001:00015000       lnv_r3d_particles_create            0000000180016000 f   lunivect_render3d:r3d_post_particles.c.obj
"""


class TestCheckRender3DZeroLink(unittest.TestCase):
    def test_off_map_clean_passes(self) -> None:
        self.assertEqual(guard.check_map_text(SAMPLE_OFF_MAP, expect_present=False), [])

    def test_off_map_with_r3d_symbol_fails(self) -> None:
        errs = guard.check_map_text(SAMPLE_ON_MAP, expect_present=False)
        self.assertTrue(any("zero-link FAIL" in e for e in errs))

    def test_off_map_missing_gpu_fails(self) -> None:
        errs = guard.check_map_text("lnv_context_create\n", expect_present=False)
        self.assertTrue(any("gpu-intact FAIL" in e for e in errs))

    def test_on_map_passes_counter_proof(self) -> None:
        self.assertEqual(guard.check_map_text(SAMPLE_ON_MAP, expect_present=True), [])

    def test_on_map_missing_group_fails_counter_proof(self) -> None:
        errs = guard.check_map_text(SAMPLE_OFF_MAP, expect_present=True)
        self.assertEqual(len(errs), len(guard.EXPECTED_RENDER3D_ON_GROUPS))

    def test_exports_off_and_on(self) -> None:
        base_exports = ["lnv_context_create", "lnv_gpu_device_create"]
        self.assertEqual(guard.check_exports_list(base_exports, expect_present=False), [])
        self.assertTrue(guard.check_exports_list(base_exports + ["lnv_r3d_create"], expect_present=False))
        full_exports = base_exports + list(guard.EXPECTED_RENDER3D_EXPORTS)
        self.assertEqual(guard.check_exports_list(full_exports, expect_present=True), [])
        self.assertTrue(guard.check_exports_list(base_exports, expect_present=True))

    def test_cli_roundtrip(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            p = pathlib.Path(td) / "lunivect.map"
            p.write_text(SAMPLE_OFF_MAP, encoding="utf-8")
            self.assertEqual(guard.main(["--map", str(p)]), 0)
            self.assertEqual(guard.main(["--map", str(p), "--expect-present"]), 1)
            p.write_text(SAMPLE_ON_MAP, encoding="utf-8")
            self.assertEqual(guard.main(["--map", str(p), "--expect-present"]), 0)
            self.assertEqual(guard.main(["--map", str(p)]), 1)


if __name__ == "__main__":
    unittest.main()
