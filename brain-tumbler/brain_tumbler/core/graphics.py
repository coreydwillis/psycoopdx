"""Enhanced runtime graphics options for Psychonauts (draw distance, LOD, AF, MSAA, fog, FOV)."""
from __future__ import annotations

import os
import shutil
import sys
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Any

LOD_MODES: tuple[tuple[str, str], ...] = (
    ("default", "Default"),
    ("extended", "Extended (2x)"),
    ("ultra", "Ultra (3x)"),
    ("max", "Maximum (No Pop-In)"),
)
LOD_MODE_DESCRIPTIONS: dict[str, str] = {
    "default": "Original distance-based mesh pop-in.",
    "extended": "Pushes 3D mesh LOD transitions 2x farther out.",
    "ultra": "Pushes 3D mesh LOD transitions 3x farther out.",
    "max": "Forces highest polygon detail at all distances (zero pop-in).",
}
_VALID_LOD_MODES = {k for k, _ in LOD_MODES}

FOG_MODES: tuple[tuple[str, str], ...] = (
    ("default", "Default"),
    ("far", "2x Farther"),
    ("minimal", "4x Farther"),
    ("off", "Disabled"),
)
FOG_MODE_DESCRIPTIONS: dict[str, str] = {
    "default": "Uses the game's original horizon fog.",
    "far": "Pushes horizon fog 2x farther back so distant scenery stays visible.",
    "minimal": "Pushes horizon fog 4x farther back for a wide clear view.",
    "off": "Disables distance fog completely for a clear horizon.",
}
_VALID_FOG_MODES = {k for k, _ in FOG_MODES}

AF_LEVELS: tuple[tuple[int, str], ...] = (
    (0, "Default"),
    (2, "2x"),
    (4, "4x"),
    (8, "8x"),
    (16, "16x (Best)"),
)
_VALID_AF_LEVELS = {k for k, _ in AF_LEVELS}

MSAA_LEVELS: tuple[tuple[int, str], ...] = (
    (0, "Default (4x)"),
    (2, "2x MSAA"),
    (4, "4x MSAA"),
    (8, "8x MSAA"),
)
_VALID_MSAA_LEVELS = {k for k, _ in MSAA_LEVELS}

SHARPNESS_LEVELS: tuple[tuple[float, str], ...] = (
    (0.0, "Default (0.0)"),
    (-0.5, "Sharp (-0.5)"),
    (-1.0, "Extra Sharp (-1.0)"),
)
_VALID_SHARPNESS = {k for k, _ in SHARPNESS_LEVELS}

BLUR_QUALITY_LEVELS: tuple[int, ...] = (1, 2, 4, 8)
_VALID_BLUR_QUALITY = set(BLUR_QUALITY_LEVELS)

SHADOW_RESOLUTION_LEVELS: tuple[int, ...] = (1, 2, 4, 8)
_VALID_SHADOW_RESOLUTION = set(SHADOW_RESOLUTION_LEVELS)

SHADOW_DISTANCE_LEVELS: tuple[float, ...] = (1.0, 2.0, 4.0, 10.0)
_VALID_SHADOW_DISTANCE = set(SHADOW_DISTANCE_LEVELS)


@dataclass
class EnhancedGraphicsSettings:
    """Optional runtime graphics enhancements applied via native graphics hooks."""

    lod_mode: str = "default"
    draw_distance_scale: float = 1.0
    fog_mode: str = "default"
    anisotropic_filtering: int = 0
    msaa_samples: int = 0
    texture_lod_bias: float = 0.0
    fov_override: int = 0
    hud_scale: float = 1.0
    hud_fix_aspect: bool = False
    blur_quality: int = 1
    shadow_resolution: int = 1
    shadow_distance_scale: float = 1.0
    alpha_to_coverage: bool = False
    trilinear_filtering: bool = False
    disable_bloom: bool = False
    disable_motion_blur: bool = False
    disable_screen_distortion: bool = False

    @classmethod
    def recommended(cls) -> "EnhancedGraphicsSettings":
        """What new installs and Reset to Recommended use. The same on every platform."""
        return cls(
            lod_mode="max",
            draw_distance_scale=4.0,
            fog_mode="minimal",
            anisotropic_filtering=16,
            msaa_samples=8,
            fov_override=115,
            hud_fix_aspect=True,
            blur_quality=8,
            shadow_resolution=8,
            shadow_distance_scale=4.0,
            alpha_to_coverage=True,
            trilinear_filtering=True,
        )

    def to_dict(self) -> dict[str, Any]:
        return asdict(self)

    def is_default(self) -> bool:
        """Return True when every enhanced setting is at the stock game default."""
        return (
            self.lod_mode == "default"
            and abs(self.draw_distance_scale - 1.0) < 0.01
            and self.fog_mode == "default"
            and self.anisotropic_filtering == 0
            and self.msaa_samples == 0
            and abs(self.texture_lod_bias) < 0.01
            and self.fov_override == 0
            and abs(self.hud_scale - 1.0) < 0.01
            and not self.hud_fix_aspect
            and self.blur_quality == 1
            and self.shadow_resolution == 1
            and abs(self.shadow_distance_scale - 1.0) < 0.01
            and not self.alpha_to_coverage
            and not self.trilinear_filtering
            and not self.disable_bloom
            and not self.disable_motion_blur
            and not self.disable_screen_distortion
        )

    def needs_native_hook(self) -> bool:
        """Return True when at least one runtime graphics hook option is non-default."""
        return (
            self.lod_mode != "default"
            or abs(self.draw_distance_scale - 1.0) >= 0.01
            or self.fog_mode != "default"
            or self.anisotropic_filtering != 0
            or self.msaa_samples != 0
            or abs(self.texture_lod_bias) >= 0.01
            or self.fov_override != 0
            or abs(self.hud_scale - 1.0) >= 0.01
            or self.hud_fix_aspect
            or self.blur_quality != 1
            or self.shadow_resolution != 1
            or abs(self.shadow_distance_scale - 1.0) >= 0.01
            or self.alpha_to_coverage
            or self.trilinear_filtering
            or self.disable_bloom
            or self.disable_motion_blur
            or self.disable_screen_distortion
        )

    @classmethod
    def from_dict(cls, raw: dict[str, Any] | None) -> "EnhancedGraphicsSettings":
        if not isinstance(raw, dict):
            return cls()
        defaults = cls()

        lod = str(raw.get("lod_mode", defaults.lod_mode)).strip().lower()
        if lod not in _VALID_LOD_MODES:
            lod = defaults.lod_mode

        try:
            dd = float(raw.get("draw_distance_scale", defaults.draw_distance_scale))
            dd = round(max(1.0, min(4.0, dd)) * 2.0) / 2.0
        except (TypeError, ValueError):
            dd = defaults.draw_distance_scale

        fog = str(raw.get("fog_mode", defaults.fog_mode)).strip().lower()
        if fog not in _VALID_FOG_MODES:
            fog = defaults.fog_mode

        try:
            af = int(raw.get("anisotropic_filtering", defaults.anisotropic_filtering))
            if af not in _VALID_AF_LEVELS:
                af = defaults.anisotropic_filtering
        except (TypeError, ValueError):
            af = defaults.anisotropic_filtering

        try:
            msaa = int(raw.get("msaa_samples", defaults.msaa_samples))
            if msaa not in _VALID_MSAA_LEVELS:
                msaa = defaults.msaa_samples
        except (TypeError, ValueError):
            msaa = defaults.msaa_samples

        try:
            bias = float(raw.get("texture_lod_bias", defaults.texture_lod_bias))
            bias = min(_VALID_SHARPNESS, key=lambda x: abs(x - bias))
        except (TypeError, ValueError):
            bias = defaults.texture_lod_bias

        try:
            fov = int(raw.get("fov_override", defaults.fov_override))
            if fov != 0:
                fov = max(75, min(120, fov))
        except (TypeError, ValueError):
            fov = defaults.fov_override

        try:
            hs = float(raw.get("hud_scale", defaults.hud_scale))
            hs = round(max(0.50, min(1.00, hs)) * 20.0) / 20.0
        except (TypeError, ValueError):
            hs = defaults.hud_scale

        hud_aspect = bool(raw.get("hud_fix_aspect", defaults.hud_fix_aspect))

        try:
            bq = int(raw.get("blur_quality", defaults.blur_quality))
            if bq not in _VALID_BLUR_QUALITY:
                bq = min(_VALID_BLUR_QUALITY, key=lambda x: abs(x - bq))
        except (TypeError, ValueError):
            bq = defaults.blur_quality

        try:
            sr = int(raw.get("shadow_resolution", defaults.shadow_resolution))
            if sr not in _VALID_SHADOW_RESOLUTION:
                sr = min(_VALID_SHADOW_RESOLUTION, key=lambda x: abs(x - sr))
        except (TypeError, ValueError):
            sr = defaults.shadow_resolution

        try:
            sd = float(raw.get("shadow_distance_scale", defaults.shadow_distance_scale))
            sd = min(_VALID_SHADOW_DISTANCE, key=lambda x: abs(x - sd))
        except (TypeError, ValueError):
            sd = defaults.shadow_distance_scale

        a2c = bool(raw.get("alpha_to_coverage", defaults.alpha_to_coverage))
        trilinear = bool(raw.get("trilinear_filtering", defaults.trilinear_filtering))
        no_bloom = bool(raw.get("disable_bloom", defaults.disable_bloom))
        no_motion_blur = bool(raw.get("disable_motion_blur", defaults.disable_motion_blur))
        no_distortion = bool(raw.get("disable_screen_distortion", defaults.disable_screen_distortion))

        return cls(
            lod_mode=lod,
            draw_distance_scale=dd,
            fog_mode=fog,
            anisotropic_filtering=af,
            msaa_samples=msaa,
            texture_lod_bias=bias,
            fov_override=fov,
            hud_scale=hs,
            hud_fix_aspect=hud_aspect,
            blur_quality=bq,
            shadow_resolution=sr,
            shadow_distance_scale=sd,
            alpha_to_coverage=a2c,
            trilinear_filtering=trilinear,
            disable_bloom=no_bloom,
            disable_motion_blur=no_motion_blur,
            disable_screen_distortion=no_distortion,
        )


def load_enhanced_graphics(cfg: dict[str, Any]) -> EnhancedGraphicsSettings:
    raw = cfg.get("enhanced_graphics")
    return EnhancedGraphicsSettings.from_dict(raw if isinstance(raw, dict) else None)


def find_linux_graphics_library() -> Path | None:
    """Locate the bundled 32-bit libpsygraphics.so on Linux."""
    pkg_dir = Path(__file__).resolve().parent.parent
    candidates = (
        pkg_dir / "native" / "libpsygraphics.so",
        pkg_dir.parent / "native" / "linux" / "libpsygraphics.so",
        Path("/app/lib/brain-tumbler/libpsygraphics.so"),
    )
    for cand in candidates:
        if cand.is_file():
            return cand
    return None


def stage_linux_graphics_library(data_dir: Path | None = None) -> Path | None:
    """Copy libpsygraphics.so to a host-accessible path so Flatpak host launches can preload it."""
    src = find_linux_graphics_library()
    if src is None:
        return None
    if not Path("/.flatpak-info").exists():
        return src
    target_dir = data_dir or (Path.home() / ".local" / "share" / "Psychonauts")
    try:
        target_dir.mkdir(parents=True, exist_ok=True)
        dst = target_dir / "libpsygraphics.so"
        needs_copy = (
            not dst.exists()
            or dst.stat().st_size != src.stat().st_size
            or dst.stat().st_mtime != src.stat().st_mtime
        )
        if needs_copy:
            # Write to a temp file and atomically rename so any already-running
            # Psychonauts process keeps its old mapped inode instead of faulting.
            tmp = target_dir / f".libpsygraphics.so.tmp.{os.getpid()}"
            shutil.copy2(src, tmp)
            os.replace(tmp, dst)
        return dst
    except OSError:
        return src


def build_graphics_env_vars(enh: EnhancedGraphicsSettings) -> dict[str, str]:
    """Build cross-platform PSY_GFX_* environment variables from EnhancedGraphicsSettings."""
    return {
        "PSY_GFX_LOD": enh.lod_mode,
        "PSY_GFX_DRAW_DIST": f"{enh.draw_distance_scale:.2f}",
        "PSY_GFX_FOG": enh.fog_mode,
        "PSY_GFX_AF": str(enh.anisotropic_filtering),
        "PSY_GFX_MSAA": str(enh.msaa_samples),
        "PSY_GFX_MIP_BIAS": f"{enh.texture_lod_bias:.2f}",
        "PSY_GFX_FOV": str(enh.fov_override),
        "PSY_GFX_HUD_SCALE": f"{enh.hud_scale:.2f}",
        "PSY_GFX_HUD_ASPECT": "1" if enh.hud_fix_aspect else "0",
        "PSY_GFX_BLUR_QUALITY": str(enh.blur_quality),
        "PSY_GFX_SHADOW_RES": str(enh.shadow_resolution),
        "PSY_GFX_SHADOW_DIST": f"{enh.shadow_distance_scale:.2f}",
        "PSY_GFX_ALPHA_TO_COV": "1" if enh.alpha_to_coverage else "0",
        "PSY_GFX_TRILINEAR": "1" if enh.trilinear_filtering else "0",
        "PSY_GFX_NO_BLOOM": "1" if enh.disable_bloom else "0",
        "PSY_GFX_NO_MOTION_BLUR": "1" if enh.disable_motion_blur else "0",
        "PSY_GFX_NO_DISTORTION": "1" if enh.disable_screen_distortion else "0",
    }


def build_linux_graphics_env(
    enh: EnhancedGraphicsSettings | None,
    *,
    data_dir: Path | None = None,
    existing_ld_preload: str | None = None,
    no_auto_level_camera: bool = False,
    fix_wayland_textinput: bool = False,
    tweaks: str = "",
) -> dict[str, str]:
    """Build environment variables to activate libpsygraphics.so on Linux."""
    needs_gfx = enh is not None and enh.needs_native_hook()
    needed = needs_gfx or no_auto_level_camera or fix_wayland_textinput or bool(tweaks)
    if not sys.platform.startswith("linux") or not needed:
        return {}
    so_path = stage_linux_graphics_library(data_dir=data_dir)
    if so_path is None:
        return {}

    env = build_graphics_env_vars(enh) if enh is not None else {}
    if no_auto_level_camera:
        env["PSY_CAM_NO_AUTO_LEVEL"] = "1"
    if fix_wayland_textinput:
        env["PSY_WAYLAND_FIX_TEXTINPUT"] = "1"
    if tweaks:
        env["PSY_TWEAKS"] = tweaks

    preload = str(so_path)
    existing = (existing_ld_preload if existing_ld_preload is not None else os.environ.get("LD_PRELOAD", "")).strip()
    if existing:
        parts = [p for p in existing.split(":") if p and p != preload]
        parts.insert(0, preload)
        env["LD_PRELOAD"] = ":".join(parts)
    else:
        env["LD_PRELOAD"] = preload
    return env


_WINDOWS_PROXY_MARKER = b"PSYGRAPHICS_D3D9_PROXY_V1"


def find_windows_d3d9_proxy() -> Path | None:
    """Locate the bundled 32-bit Windows d3d9.dll graphics proxy."""
    pkg_dir = Path(__file__).resolve().parent.parent
    candidates = (
        pkg_dir / "native" / "psygraphics_d3d9.dll",
        pkg_dir.parent / "native" / "windows" / "psygraphics_d3d9.dll",
        pkg_dir.parent.parent / "native" / "psygraphics_d3d9.dll",
    )
    for cand in candidates:
        if cand.is_file():
            return cand
    return None


def _is_our_windows_proxy(dll_path: Path) -> bool:
    try:
        return _WINDOWS_PROXY_MARKER in dll_path.read_bytes()
    except OSError:
        return False


def sync_windows_d3d9_proxy(
    game_dir: Path | str | None,
    enh: EnhancedGraphicsSettings | None,
    tweaks: str = "",
    *, require_proxy: bool = False,
) -> bool:
    """Install or remove the Windows d3d9.dll proxy and psygraphics.ini inside game_dir.

    Never overwrites or removes a third-party d3d9.dll (such as ReShade or dgVoodoo2).
    Returns True if the proxy is active after sync.
    """
    if not game_dir:
        return False
    gdir = Path(game_dir)
    if not gdir.is_dir():
        return False
    dst_dll = gdir / "d3d9.dll"
    dst_ini = gdir / "psygraphics.ini"

    if (enh is None or not enh.needs_native_hook()) and not tweaks and not require_proxy:
        if dst_dll.is_file() and _is_our_windows_proxy(dst_dll):
            try:
                dst_dll.unlink()
            except OSError:
                pass
        if dst_ini.is_file():
            try:
                dst_ini.unlink()
            except OSError:
                pass
        return False

    src_dll = find_windows_d3d9_proxy()
    if src_dll is None:
        return False

    if dst_dll.exists() and not _is_our_windows_proxy(dst_dll):
        # Respect user's custom third-party d3d9.dll
        return False

    try:
        if (
            not dst_dll.exists()
            or dst_dll.stat().st_size != src_dll.stat().st_size
            or dst_dll.stat().st_mtime < src_dll.stat().st_mtime
        ):
            shutil.copy2(src_dll, dst_dll)
        lines = ["[EnhancedGraphics]"]
        for k, v in build_graphics_env_vars(enh or EnhancedGraphicsSettings()).items():
            lines.append(f"{k}={v}")
        if tweaks:
            lines.append(f"PSY_TWEAKS={tweaks}")
        dst_ini.write_text("\n".join(lines) + "\n", encoding="utf-8")
        return True
    except OSError:
        return False
