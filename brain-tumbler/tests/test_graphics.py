"""Unit tests for EnhancedGraphicsSettings and Linux libpsygraphics env wiring."""
from __future__ import annotations

import json
import sys
import unittest
from unittest.mock import patch
from pathlib import Path

from brain_tumbler.core.graphics import (
    EnhancedGraphicsSettings,
    build_graphics_env_vars,
    build_linux_graphics_env,
    load_enhanced_graphics,
    sync_windows_d3d9_proxy,
)
from brain_tumbler.core.settings import load_launcher_config
import tempfile


class TestEnhancedGraphics(unittest.TestCase):
    def test_defaults_and_is_default(self) -> None:
        eg = EnhancedGraphicsSettings()
        self.assertTrue(eg.is_default())
        self.assertEqual(eg.lod_mode, "default")
        self.assertEqual(eg.draw_distance_scale, 1.0)
        self.assertEqual(eg.fog_mode, "default")
        self.assertEqual(eg.anisotropic_filtering, 0)
        self.assertEqual(eg.msaa_samples, 0)
        self.assertEqual(eg.texture_lod_bias, 0.0)
        self.assertEqual(eg.fov_override, 0)
        self.assertEqual(eg.hud_scale, 1.0)
        self.assertFalse(eg.hud_fix_aspect)
        self.assertEqual(eg.blur_quality, 1)

    def test_recommended_shows_more_than_the_game(self) -> None:
        best = EnhancedGraphicsSettings.recommended()
        self.assertGreater(best.draw_distance_scale, 1.0)
        self.assertNotEqual(best.lod_mode, "default")
        self.assertEqual(best.fov_override, 90)
        self.assertEqual(EnhancedGraphicsSettings.from_dict(best.to_dict()), best)

    def test_recommended_is_the_default_once(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            config = Path(tmp) / "config.json"
            with patch("brain_tumbler.core.settings.launcher_config_path", return_value=config):
                new = load_enhanced_graphics(load_launcher_config())
                config.write_text("{}", encoding="utf-8")
                before_brain_tumbler = load_enhanced_graphics(load_launcher_config())
                changed = EnhancedGraphicsSettings(fov_override=110).to_dict()
                config.write_text(json.dumps({"enhanced_graphics": changed}), encoding="utf-8")
                kept = load_enhanced_graphics(load_launcher_config())
                original = EnhancedGraphicsSettings().to_dict()
                config.write_text(json.dumps({"defaults_version": 2, "enhanced_graphics": original}), encoding="utf-8")
                turned_off = load_enhanced_graphics(load_launcher_config())
        self.assertEqual(new, EnhancedGraphicsSettings.recommended())
        self.assertEqual(before_brain_tumbler, EnhancedGraphicsSettings.recommended())
        self.assertEqual(kept.to_dict(), changed)
        self.assertTrue(turned_off.is_default())

    def test_every_platform_recommends_the_same(self) -> None:
        best = EnhancedGraphicsSettings.recommended()
        root = Path(__file__).resolve().parents[1]
        windows = (root / "platforms/windows/launcher/LauncherCore.cs").read_text(encoding="utf-8")
        windows = windows[windows.index("EnhancedGraphicsData Recommended()"):].split("};")[0]
        macos = (root / "platforms/macos/Sources/BrainTumblerApp.swift").read_text(encoding="utf-8")
        macos = macos[macos.index("static let recommended = "):].split("\n    )")[0]
        for name, value in (
            ("lod_mode", f'"{best.lod_mode}"'),
            ("draw_distance_scale", str(best.draw_distance_scale)),
            ("fog_mode", f'"{best.fog_mode}"'),
            ("anisotropic_filtering", str(best.anisotropic_filtering)),
            ("fov_override", str(best.fov_override)),
            ("blur_quality", str(best.blur_quality)),
            ("shadow_resolution", str(best.shadow_resolution)),
            ("alpha_to_coverage", "true"),
            ("trilinear_filtering", "true"),
        ):
            self.assertIn(f"{name}: {value}", macos)
            self.assertIn(f"{name.title().replace('_', '')} = {value},", windows)

    def test_from_dict_sanitizes_and_clamps(self) -> None:
        eg = EnhancedGraphicsSettings.from_dict({
            "lod_mode": "MAX",
            "draw_distance_scale": 9.5,
            "fog_mode": "minimal",
            "anisotropic_filtering": 16,
            "msaa_samples": 8,
            "texture_lod_bias": -0.9,
            "fov_override": 140,
            "hud_scale": 0.73,
            "hud_fix_aspect": True,
            "blur_quality": 4,
        })
        self.assertFalse(eg.is_default())
        self.assertEqual(eg.lod_mode, "max")
        self.assertEqual(eg.draw_distance_scale, 4.0)
        self.assertEqual(eg.fog_mode, "minimal")
        self.assertEqual(eg.anisotropic_filtering, 16)
        self.assertEqual(eg.msaa_samples, 8)
        self.assertEqual(eg.texture_lod_bias, -1.0)
        self.assertEqual(eg.fov_override, 120)
        self.assertAlmostEqual(eg.hud_scale, 0.75, places=2)
        self.assertTrue(eg.hud_fix_aspect)
        self.assertEqual(eg.blur_quality, 4)

    def test_from_dict_rejects_invalid_values(self) -> None:
        eg = load_enhanced_graphics({
            "enhanced_graphics": {
                "lod_mode": "bogus",
                "draw_distance_scale": "not-a-number",
                "fog_mode": "nope",
                "anisotropic_filtering": 99,
                "msaa_samples": 3,
                "fov_override": 20,
            }
        })
        self.assertEqual(eg.lod_mode, "default")
        self.assertEqual(eg.draw_distance_scale, 1.0)
        self.assertEqual(eg.fog_mode, "default")
        self.assertEqual(eg.anisotropic_filtering, 0)
        self.assertEqual(eg.msaa_samples, 0)
        self.assertEqual(eg.fov_override, 75)

    def test_build_linux_graphics_env_skips_when_default(self) -> None:
        self.assertEqual(build_linux_graphics_env(EnhancedGraphicsSettings()), {})

    def test_build_linux_graphics_env_enables_for_camera_and_wayland_fixes(self) -> None:
        if not sys.platform.startswith("linux"):
            self.skipTest("Linux-only env test")
        fake_so = Path("/tmp/libpsygraphics.so")
        with patch("brain_tumbler.core.graphics.stage_linux_graphics_library", return_value=fake_so):
            env = build_linux_graphics_env(
                EnhancedGraphicsSettings(),
                no_auto_level_camera=True,
                fix_wayland_textinput=True,
            )
        self.assertEqual(env["PSY_CAM_NO_AUTO_LEVEL"], "1")
        self.assertEqual(env["PSY_WAYLAND_FIX_TEXTINPUT"], "1")
        self.assertEqual(env["LD_PRELOAD"], "/tmp/libpsygraphics.so")

    def test_build_linux_graphics_env_prepends_ld_preload(self) -> None:
        if not sys.platform.startswith("linux"):
            self.skipTest("Linux-only env test")
        eg = EnhancedGraphicsSettings(
            lod_mode="max",
            draw_distance_scale=2.5,
            fog_mode="far",
            anisotropic_filtering=16,
            msaa_samples=8,
            texture_lod_bias=-0.5,
            fov_override=110,
            hud_scale=0.75,
            hud_fix_aspect=True,
            blur_quality=4,
        )
        fake_so = Path("/tmp/libpsygraphics.so")
        with patch("brain_tumbler.core.graphics.stage_linux_graphics_library", return_value=fake_so):
            env = build_linux_graphics_env(eg, existing_ld_preload="/usr/lib/libmangohud.so")
        self.assertEqual(env["PSY_GFX_LOD"], "max")
        self.assertEqual(env["PSY_GFX_DRAW_DIST"], "2.50")
        self.assertEqual(env["PSY_GFX_FOG"], "far")
        self.assertEqual(env["PSY_GFX_AF"], "16")
        self.assertEqual(env["PSY_GFX_MSAA"], "8")
        self.assertEqual(env["PSY_GFX_MIP_BIAS"], "-0.50")
        self.assertEqual(env["PSY_GFX_FOV"], "110")
        self.assertEqual(env["PSY_GFX_HUD_SCALE"], "0.75")
        self.assertEqual(env["PSY_GFX_HUD_ASPECT"], "1")
        self.assertEqual(env["PSY_GFX_BLUR_QUALITY"], "4")
        self.assertEqual(env["LD_PRELOAD"], "/tmp/libpsygraphics.so:/usr/lib/libmangohud.so")

    def test_new_graphics_fields_and_env_vars(self) -> None:
        eg = EnhancedGraphicsSettings.from_dict({
            "shadow_resolution": 8,
            "shadow_distance_scale": 10.0,
            "alpha_to_coverage": True,
            "trilinear_filtering": True,
            "disable_bloom": True,
            "disable_motion_blur": True,
            "disable_screen_distortion": True,
        })
        self.assertFalse(eg.is_default())
        self.assertTrue(eg.needs_native_hook())
        env = build_graphics_env_vars(eg)
        self.assertEqual(env["PSY_GFX_SHADOW_RES"], "8")
        self.assertEqual(env["PSY_GFX_SHADOW_DIST"], "10.00")
        self.assertEqual(env["PSY_GFX_ALPHA_TO_COV"], "1")
        self.assertEqual(env["PSY_GFX_TRILINEAR"], "1")
        self.assertEqual(env["PSY_GFX_NO_BLOOM"], "1")
        self.assertEqual(env["PSY_GFX_NO_MOTION_BLUR"], "1")
        self.assertEqual(env["PSY_GFX_NO_DISTORTION"], "1")

    def test_sync_windows_d3d9_proxy_respects_third_party_dll(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            gdir = Path(tmp) / "game"
            gdir.mkdir()
            fake_src = Path(tmp) / "psygraphics_d3d9.dll"
            fake_src.write_bytes(b"MZ...PSYGRAPHICS_D3D9_PROXY_V1...")
            eg = EnhancedGraphicsSettings(anisotropic_filtering=16, shadow_resolution=4)

            with patch("brain_tumbler.core.graphics.find_windows_d3d9_proxy", return_value=fake_src):
                # Install when active
                self.assertTrue(sync_windows_d3d9_proxy(gdir, eg))
                self.assertTrue((gdir / "d3d9.dll").is_file())
                self.assertIn("PSY_GFX_SHADOW_RES=4", (gdir / "psygraphics.ini").read_text(encoding="utf-8"))

                # Remove cleanly when back to default
                self.assertFalse(sync_windows_d3d9_proxy(gdir, EnhancedGraphicsSettings()))
                self.assertFalse((gdir / "d3d9.dll").exists())
                self.assertFalse((gdir / "psygraphics.ini").exists())

                # Never overwrite a third-party d3d9.dll (e.g. ReShade)
                (gdir / "d3d9.dll").write_bytes(b"MZ...RESHADE_CUSTOM_DLL...")
                self.assertFalse(sync_windows_d3d9_proxy(gdir, eg))
                self.assertIn(b"RESHADE_CUSTOM_DLL", (gdir / "d3d9.dll").read_bytes())


if __name__ == "__main__":
    unittest.main()
