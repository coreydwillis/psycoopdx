"""DisplaySettings.ini reader/writer, game auto-discovery, and launcher execution."""
from __future__ import annotations

import json
import os
import platform
import plistlib
import shlex
import shutil
import subprocess
import sys
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Any


from .controller_prompts import (
    apply_controller_prompt_pack,
    build_sdl_gamecontroller_config,
)
from .controls import ControlSettings, read_controls_from_profile_ini
from .gameplay import GameplaySettings, build_tweak_list, load_gameplay_settings
from .graphics import (
    EnhancedGraphicsSettings,
    build_graphics_env_vars,
    build_linux_graphics_env,
    load_enhanced_graphics,
    sync_windows_d3d9_proxy,
)
from .fixes import (
    BUG_FIXES,
    ModernizationFixes,
    apply_linux_openal_fix,
    apply_profile_fixes,
    apply_windows_cpu_affinity,
    build_os_env_overrides,
    find_profile_inis,
)


def current_os() -> str:
    if sys.platform.startswith("win"):
        return "windows"
    if sys.platform == "darwin":
        return "macos"
    return "linux"

PRESET_RESOLUTIONS: tuple[tuple[int, int, str], ...] = (
    (1280, 720, "1280 × 720 (720p)"),
    (1280, 800, "1280 × 800 (16:10)"),
    (1920, 1080, "1920 × 1080 (1080p)"),
    (2560, 1440, "2560 × 1440 (1440p)"),
    (3840, 2160, "3840 × 2160 (4K)"),
)


@dataclass
class DisplaySettings:
    screen_width: int = 1920
    screen_height: int = 1080
    fullscreen: bool = True
    vsync: bool = False
    fsaa: bool = True
    fsfx: bool = True
    advanced_shading: bool = True
    shadows: bool = True
    gamma_correction: float = 1.0


def launcher_config_path() -> Path:
    os_name = current_os()
    if os_name == "windows":
        base = Path(os.environ.get("APPDATA") or Path.home() / "AppData" / "Roaming")
        path = base / "BrainTumbler" / "config.json"
    elif os_name == "macos":
        path = Path.home() / "Library" / "Application Support" / "BrainTumbler" / "config.json"
    else:
        base = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config")
        path = base / "brain-tumbler" / "config.json"
    path.parent.mkdir(parents=True, exist_ok=True)
    return path


# Settings saved before Brain Tumbler have no defaults_version. They get the bug fixes, recommended graphics
# and automatic button prompts once, unless the player had changed the graphics or picked prompts.
DEFAULTS_VERSION = 2


def _use_new_defaults(data: dict[str, Any]) -> None:
    fixes = data.get("fixes")
    if isinstance(fixes, dict):
        for name in BUG_FIXES:
            fixes.pop(name, None)
    graphics = data.get("enhanced_graphics")
    if not isinstance(graphics, dict) or EnhancedGraphicsSettings.from_dict(graphics).is_default():
        data["enhanced_graphics"] = EnhancedGraphicsSettings.recommended().to_dict()
    controls = data.get("controls")
    if isinstance(controls, dict) and controls.get("controller_prompts") == "original":
        controls["controller_prompts"] = "auto"
    data["defaults_version"] = DEFAULTS_VERSION


def load_launcher_config() -> dict[str, Any]:
    """Saved settings. A new install starts with the recommended graphics."""
    defaults: dict[str, Any] = {
        "game_dir": "",
        "video_driver": "auto",  # "auto" | "x11" | "wayland"
        "use_gamescope": True,   # Fixes Wayland HiDPI zoom/crop & fullscreen on Bazzite/SteamOS
        "extra_args": "",
        "multiplayer": False,    # Play starts multiplayer instead of the game on its own
        "fixes": ModernizationFixes().to_dict(),
        "defaults_version": DEFAULTS_VERSION,
    }
    p = launcher_config_path()
    if not p.is_file():
        defaults["enhanced_graphics"] = EnhancedGraphicsSettings.recommended().to_dict()
    else:
        try:
            data = json.loads(p.read_text(encoding="utf-8"))
            if isinstance(data, dict):
                if "defaults_version" not in data:
                    _use_new_defaults(data)
                raw_fixes = data.get("fixes")
                defaults.update(data)
                defaults["fixes"] = ModernizationFixes.from_dict(
                    raw_fixes if isinstance(raw_fixes, dict) else None
                ).to_dict()
        except (OSError, ValueError):
            pass
    return defaults


def load_modernization_fixes(cfg: dict[str, Any] | None = None) -> ModernizationFixes:
    source = cfg if cfg is not None else load_launcher_config()
    raw = source.get("fixes") if isinstance(source, dict) else None
    return ModernizationFixes.from_dict(raw if isinstance(raw, dict) else None)


def load_control_settings(
    cfg: dict[str, Any] | None = None,
    *,
    data_dir: Path | None = None,
    game_dir: Path | str | None = None,
) -> ControlSettings:
    """Loads ControlSettings from config.json, or seeds from the newest existing Profile .ini."""
    source = cfg if cfg is not None else load_launcher_config()
    raw_ctrl = source.get("controls") if isinstance(source, dict) else None
    if isinstance(raw_ctrl, dict):
        return ControlSettings.from_dict(raw_ctrl)

    fixes = load_modernization_fixes(source)
    inis = find_profile_inis(data_dir=data_dir, game_dir=game_dir)
    if inis:
        newest = max(inis, key=lambda p: p.stat().st_mtime if p.exists() else 0.0)
        ctrl = read_controls_from_profile_ini(newest)
    else:
        ctrl = ControlSettings()
        ctrl.auto_center_camera = not fixes.disable_smart_camera

    if fixes.uninvert_camera:
        ctrl.modern_cam_horiz = True
        ctrl.modern_cam_vert = True
        ctrl.invert_fp_vert = False
    if fixes.disable_smart_camera:
        ctrl.auto_center_camera = False
    return ctrl


def sync_fixes_from_controls(fixes: ModernizationFixes, controls: ControlSettings) -> None:
    """Keeps legacy ModernizationFixes booleans aligned with ControlSettings for multiplayer sync."""
    fixes.uninvert_camera = bool(controls.modern_cam_horiz and controls.modern_cam_vert and not controls.invert_fp_vert)
    fixes.disable_smart_camera = not bool(controls.auto_center_camera)


def save_launcher_config(cfg: dict[str, Any]) -> None:
    p = launcher_config_path()
    p.parent.mkdir(parents=True, exist_ok=True)
    if current_os() == "linux" and isinstance(cfg.get("controls"), dict):
        # Multiplayer reads this, so the A/B and X/Y swap works there too
        swap = ControlSettings.from_dict(cfg["controls"]).controller_swap_abxy
        cfg = {**cfg, "sdl_controller_config": build_sdl_gamecontroller_config(swap_abxy=swap)}
    # Write beside the file and swap it in, so a crash can't leave half a config behind
    tmp = p.with_name(p.name + ".tmp")
    tmp.write_text(json.dumps(cfg, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    os.replace(tmp, p)


def display_settings_path(game_dir: Path | str | None = None) -> Path:
    """Platform-native Psychonauts DisplaySettings.ini path.

    - Linux: ~/.local/share/Psychonauts/DisplaySettings.ini (uses Path.home() so Flatpak
      does not redirect into ~/.var/app/...).
    - macOS: ~/Library/Application Support/Psychonauts/DisplaySettings.ini
    - Windows: <game_dir>/DisplaySettings.ini (or %APPDATA%/Psychonauts/DisplaySettings.ini)
    """
    override = os.environ.get("PSYCHONAUTS_INI_PATH")
    if override:
        return Path(override)
    os_name = current_os()
    if os_name == "windows":
        if game_dir and Path(game_dir).is_dir():
            return Path(game_dir) / "DisplaySettings.ini"
        base = Path(os.environ.get("APPDATA") or Path.home() / "AppData" / "Roaming")
        return base / "Psychonauts" / "DisplaySettings.ini"
    if os_name == "macos":
        return Path.home() / "Library" / "Application Support" / "Psychonauts" / "DisplaySettings.ini"
    return Path.home() / ".local" / "share" / "Psychonauts" / "DisplaySettings.ini"


def _parse_bool(val: str, default: bool) -> bool:
    low = val.strip().lower()
    if low in ("true", "1", "yes"):
        return True
    if low in ("false", "0", "no"):
        return False
    return default


def load_display_settings(path: Path | None = None) -> DisplaySettings:
    settings = DisplaySettings()
    ini_path = path or display_settings_path()
    if not ini_path.is_file():
        return settings

    kv: dict[str, str] = {}
    for line in ini_path.read_text(encoding="utf-8", errors="replace").splitlines():
        stripped = line.strip()
        if not stripped or stripped.startswith(("#", ";", "[")) or "=" not in stripped:
            continue
        key, val = stripped.split("=", 1)
        kv[key.strip().lower()] = val.strip()

    if "screenwidth" in kv:
        try:
            settings.screen_width = max(640, min(7680, int(kv["screenwidth"])))
        except ValueError:
            pass
    if "screenheight" in kv:
        try:
            settings.screen_height = max(480, min(4320, int(kv["screenheight"])))
        except ValueError:
            pass
    if "gammacorrection" in kv:
        try:
            settings.gamma_correction = max(0.5, min(2.0, float(kv["gammacorrection"])))
        except ValueError:
            pass

    if "fullscreen" in kv:
        settings.fullscreen = _parse_bool(kv["fullscreen"], settings.fullscreen)
    if "vsync" in kv:
        settings.vsync = _parse_bool(kv["vsync"], settings.vsync)
    if "fsaa" in kv:
        settings.fsaa = _parse_bool(kv["fsaa"], settings.fsaa)
    if "fsfx" in kv:
        settings.fsfx = _parse_bool(kv["fsfx"], settings.fsfx)
    if "advancedshading" in kv:
        settings.advanced_shading = _parse_bool(kv["advancedshading"], settings.advanced_shading)
    if "shadows" in kv:
        settings.shadows = _parse_bool(kv["shadows"], settings.shadows)
    return settings


def save_display_settings(
    settings: DisplaySettings,
    path: Path | None = None,
    game_dir: Path | str | None = None,
) -> Path:
    ini_path = path or display_settings_path()
    ini_path.parent.mkdir(parents=True, exist_ok=True)

    def _b(v: bool) -> str:
        return "true" if v else "false"

    content = (
        "[DisplaySettings]\n"
        f"ScreenWidth={int(settings.screen_width)}\n"
        f"ScreenHeight={int(settings.screen_height)}\n"
        f"FullScreen={_b(settings.fullscreen)}\n"
        f"VSync={_b(settings.vsync)}\n"
        f"FSAA={_b(settings.fsaa)}\n"
        f"FSFX={_b(settings.fsfx)}\n"
        f"AdvancedShading={_b(settings.advanced_shading)}\n"
        f"Shadows={_b(settings.shadows)}\n"
        f"GammaCorrection={settings.gamma_correction:.6f}\n"
    )
    ini_path.write_text(content, encoding="utf-8")

    # Also mirror into <game_dir>/game/DisplaySettings.ini (or <game_dir>/DisplaySettings.ini)
    # if writable, but never write inside a macOS .app bundle (preserves code signatures).
    if game_dir:
        g = Path(game_dir)
        if g.suffix.lower() != ".app":
            mirror = (g / "game" / "DisplaySettings.ini") if (g / "game").is_dir() else (g / "DisplaySettings.ini")
            try:
                if mirror.parent.is_dir() and mirror.resolve() != ini_path.resolve():
                    mirror.write_text(content, encoding="utf-8")
            except OSError:
                pass
    return ini_path


def find_game_dir() -> Path | None:
    """Searches common install folders for Psychonauts on Linux, macOS, and Windows."""
    home = Path.home()
    os_name = current_os()
    if os_name == "windows":
        candidates = [
            Path("C:/GOG Games/Psychonauts"),
            Path("C:/Program Files (x86)/GOG Galaxy/Games/Psychonauts"),
            Path("C:/Program Files (x86)/Steam/steamapps/common/Psychonauts"),
            Path("C:/Program Files/Steam/steamapps/common/Psychonauts"),
            home / "Games" / "GOG" / "Psychonauts",
        ]
    elif os_name == "macos":
        candidates = [
            Path("/Applications/Psychonauts.app"),
            home / "Applications" / "Psychonauts.app",
            home / "Library/Application Support/Steam/steamapps/common/Psychonauts",
            home / "Games" / "GOG" / "Psychonauts",
        ]
    else:
        candidates = [
            home / "Games" / "GOG" / "Psychonauts",
            home / "Games" / "Psychonauts",
            home / "GOG Games" / "Psychonauts",
            home / ".local/share/Steam/steamapps/common/Psychonauts",
            home / ".steam/root/steamapps/common/Psychonauts",
        ]
    for cand in candidates:
        if is_valid_game_dir(cand):
            return cand
    return None


def is_valid_game_dir(path: Path | str | None) -> bool:
    if not path:
        return False
    p = Path(path)
    if p.suffix.lower() == ".app" and p.is_dir():
        return True
    return (
        (p / "start.sh").is_file()
        or (p / "Psychonauts").is_file()
        or (p / "game" / "Psychonauts").is_file()
        or (p / "Psychonauts.exe").is_file()
        or (p / "Psychonauts.app").is_dir()
    )


def resolve_macos_bundle_executable(app_bundle: Path) -> Path | None:
    """Resolve Contents/MacOS/<CFBundleExecutable> inside a macOS .app bundle."""
    plist_path = app_bundle / "Contents" / "Info.plist"
    macos_dir = app_bundle / "Contents" / "MacOS"
    if plist_path.is_file():
        try:
            with open(plist_path, "rb") as fh:
                info = plistlib.load(fh)
            exe_name = str(info.get("CFBundleExecutable") or "").strip()
            if exe_name:
                cand = macos_dir / exe_name
                if cand.is_file():
                    return cand
        except Exception:
            pass
    if macos_dir.is_dir():
        for name in ("Psychonauts", "psychonauts"):
            cand = macos_dir / name
            if cand.is_file():
                return cand
    return None


def gamescope_available() -> bool:
    """Checks whether gamescope is installed on Linux."""
    if current_os() != "linux":
        return False
    return shutil.which("gamescope") is not None


def build_launch_command(
    exe: Path,
    settings: DisplaySettings,
    *,
    video_driver: str = "auto",
    use_gamescope: bool = False,
    output_size: tuple[int, int] | None = None,
    extra_args: str = "",
    fixes: ModernizationFixes | None = None,
    os_name: str | None = None,
) -> tuple[list[str], dict[str, str]]:
    """Builds (argv, env_overrides) for launching Psychonauts."""
    raw_cmd = [str(exe)]
    if extra_args.strip():
        raw_cmd.extend(shlex.split(extra_args.strip()))

    env_overrides: dict[str, str] = {}
    if fixes is not None:
        os_env, _ = build_os_env_overrides(
            fixes,
            os_name or current_os(),
            existing_compat_layer=os.environ.get("__COMPAT_LAYER", ""),
        )
        env_overrides.update(os_env)

    if use_gamescope:
        gs_cmd = [
            "gamescope",
            "-w", str(int(settings.screen_width)),
            "-h", str(int(settings.screen_height)),
            "--force-grab-cursor",
        ]
        if output_size:
            gs_cmd.extend(["-W", str(int(output_size[0])), "-H", str(int(output_size[1]))])
        if settings.fullscreen:
            gs_cmd.append("-f")
        gs_cmd.append("--")
        gs_cmd.extend(raw_cmd)
        # Inside gamescope, SDL should always talk to gamescope's XWayland display.
        env_overrides["SDL_VIDEODRIVER"] = "x11"
        return gs_cmd, env_overrides

    if video_driver in ("x11", "wayland"):
        env_overrides["SDL_VIDEODRIVER"] = video_driver
    return raw_cmd, env_overrides


def launch_psychonauts(
    game_dir: Path,
    settings: DisplaySettings | None = None,
    video_driver: str = "auto",
    use_gamescope: bool = True,
    output_size: tuple[int, int] | None = None,
    extra_args: str = "",
    fixes: ModernizationFixes | None = None,
    controls: ControlSettings | None = None,
    enhanced_graphics: EnhancedGraphicsSettings | None = None,
    gameplay: GameplaySettings | None = None,
    cut_level: str = "",
) -> subprocess.Popen:
    game_dir = Path(game_dir)
    os_name = current_os()
    cfg = load_launcher_config()
    active_fixes = fixes if fixes is not None else load_modernization_fixes(cfg)
    active_controls = controls
    if active_controls is None and isinstance(cfg.get("controls"), dict):
        active_controls = ControlSettings.from_dict(cfg["controls"])
    active_gfx = (
        enhanced_graphics
        if enhanced_graphics is not None
        else load_enhanced_graphics(cfg)
    )
    tweaks = build_tweak_list(
        gameplay if gameplay is not None else load_gameplay_settings(cfg),
        active_fixes,
    )
    saved_tweaks = tweaks
    if cut_level:
        if os_name == "macos":
            raise RuntimeError("Use the native macOS launcher to play cut levels.")
        tweaks = f"cut_level_{cut_level},{tweaks}".rstrip(",")

    # Apply universal profile .ini modernization fixes & control bindings before launching
    apply_profile_fixes(
        active_fixes,
        data_dir=display_settings_path(game_dir).parent,
        game_dir=game_dir,
        controls=active_controls,
    )

    if active_controls is not None and os_name != "macos":
        apply_controller_prompt_pack(game_dir, active_controls.controller_prompts)

    os_env_set, os_env_unset = build_os_env_overrides(
        active_fixes,
        os_name,
        existing_compat_layer=os.environ.get("__COMPAT_LAYER", ""),
    )

    if os_name == "windows":
        exe = game_dir / "Psychonauts.exe"
        if not exe.is_file():
            raise RuntimeError(f"Could not find Psychonauts.exe in {game_dir}")
        cmd = [str(exe)]
        if extra_args.strip():
            cmd.extend(shlex.split(extra_args.strip()))
        env = dict(os.environ)
        for k in os_env_unset:
            env.pop(k, None)
        env.update(os_env_set)
        # Only the game process gets the temporary level. Never persist it in the INI.
        if sync_windows_d3d9_proxy(game_dir, active_gfx, saved_tweaks, require_proxy=bool(cut_level)):
            env.update(build_graphics_env_vars(active_gfx))
            env["PSY_TWEAKS"] = tweaks
        elif cut_level:
            raise RuntimeError("The graphics library could not be installed, so the level can't start.")
        proc = subprocess.Popen(
            cmd,
            cwd=str(game_dir),
            env=env,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        if active_fixes.windows_limit_cpu_cores:
            apply_windows_cpu_affinity(proc)
        return proc

    if os_name == "macos":
        app_bundle = game_dir if game_dir.suffix.lower() == ".app" else (game_dir / "Psychonauts.app")
        if app_bundle.is_dir():
            active_settings = settings or load_display_settings(display_settings_path(game_dir))
            env = dict(os.environ)
            for k in os_env_unset:
                env.pop(k, None)
            env.update(os_env_set)
            if active_controls is not None:
                sdl_cfg = build_sdl_gamecontroller_config(swap_abxy=active_controls.controller_swap_abxy)
                existing_sdl = env.get("SDL_GAMECONTROLLERCONFIG", "").strip()
                env["SDL_GAMECONTROLLERCONFIG"] = f"{existing_sdl}\n{sdl_cfg}" if existing_sdl else sdl_cfg
            game_args: list[str] = [
                "-width",
                str(int(active_settings.screen_width)),
                "-height",
                str(int(active_settings.screen_height)),
            ]
            if active_settings.fullscreen:
                game_args.append("-fullscreen")
            if extra_args.strip():
                game_args.extend(shlex.split(extra_args.strip()))
            mac_exe = resolve_macos_bundle_executable(app_bundle)
            if mac_exe is not None:
                return subprocess.Popen(
                    [str(mac_exe), *game_args],
                    cwd=str(mac_exe.parent),
                    env=env,
                    stdin=subprocess.DEVNULL,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                    start_new_session=True,
                )
            cmd = ["open", "-a", str(app_bundle), "--args", *game_args]
            return subprocess.Popen(
                cmd,
                env=env,
                stdin=subprocess.DEVNULL,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                start_new_session=True,
            )

    # Linux-specific OpenAL fix (only touches bundled libopenal.so.1 if 32-bit system OpenAL exists)
    if os_name == "linux":
        apply_linux_openal_fix(game_dir, active_fixes.linux_use_system_openal)

    if (game_dir / "start.sh").is_file():
        exe = game_dir / "start.sh"
        cwd = game_dir
    elif (game_dir / "game" / "Psychonauts").is_file():
        exe = game_dir / "game" / "Psychonauts"
        cwd = game_dir / "game"
    elif (game_dir / "Psychonauts").is_file():
        exe = game_dir / "Psychonauts"
        cwd = game_dir
    else:
        raise RuntimeError(f"Could not find Psychonauts executable in {game_dir}")

    try:
        exe.chmod(exe.stat().st_mode | 0o755)
    except OSError:
        pass
    active_settings = settings or load_display_settings()
    enable_gs = bool(use_gamescope) and gamescope_available()
    raw_cmd, env_overrides = build_launch_command(
        exe,
        active_settings,
        video_driver=video_driver,
        use_gamescope=enable_gs,
        output_size=output_size,
        extra_args=extra_args,
        fixes=active_fixes,
        os_name=os_name,
    )

    if os_name == "linux":
        if active_controls is not None:
            sdl_cfg = build_sdl_gamecontroller_config(swap_abxy=active_controls.controller_swap_abxy)
            existing_sdl = os.environ.get("SDL_GAMECONTROLLERCONFIG", "").strip()
            env_overrides["SDL_GAMECONTROLLERCONFIG"] = f"{existing_sdl}\n{sdl_cfg}" if existing_sdl else sdl_cfg
        no_auto_level = (
            (not active_controls.auto_level_camera_pitch)
            if active_controls is not None
            else True
        )
        using_wayland = (
            not enable_gs
            and video_driver != "x11"
            and bool(os.environ.get("WAYLAND_DISPLAY"))
        )
        gfx_env = build_linux_graphics_env(
            active_gfx,
            data_dir=display_settings_path(game_dir).parent,
            existing_ld_preload=env_overrides.get("LD_PRELOAD") or os.environ.get("LD_PRELOAD", ""),
            no_auto_level_camera=no_auto_level,
            fix_wayland_textinput=using_wayland,
            tweaks=tweaks,
        )
        if cut_level and not gfx_env:
            raise RuntimeError("the graphics library is missing, so the level can't start")
        if gfx_env:
            if enable_gs and "--" in raw_cmd:
                # Apply LD_PRELOAD only to the 32-bit game command after gamescope's "--"
                ld_val = gfx_env.pop("LD_PRELOAD", "")
                env_overrides.update(gfx_env)
                if ld_val:
                    sep = raw_cmd.index("--")
                    raw_cmd = raw_cmd[: sep + 1] + ["env", f"LD_PRELOAD={ld_val}"] + raw_cmd[sep + 1 :]
            else:
                env_overrides.update(gfx_env)

    env = dict(os.environ)
    for k in os_env_unset:
        env.pop(k, None)
    env.update(env_overrides)

    if Path("/.flatpak-info").exists():
        # Point Psychonauts to ~/.local/share/Psychonauts so it reads the launcher's
        # DisplaySettings.ini and the user's real Profiles instead of ~/.var/app/.../data.
        env["XDG_DATA_HOME"] = str(Path.home() / ".local" / "share")
        env.pop("GSK_RENDERER", None)
        # Run 32-bit Psychonauts directly inside the Flatpak sandbox via Compat.i386 + GL32 + bundled sdl12-compat
        compat_sdl_dir = Path("/app/share/brain-tumbler/lib32")
        has_sdl_compat = (compat_sdl_dir / "libSDL-1.2.so.0").is_file()
        ld_parts: list[str] = []
        if has_sdl_compat:
            ld_parts.append(str(compat_sdl_dir))
            ld_parts.append("/app/lib/i386-linux-gnu")
        ld_parts.append(".")
        existing_ld = env.get("LD_LIBRARY_PATH", "")
        if existing_ld:
            ld_parts.append(existing_ld)
        if "/app/lib/i386-linux-gnu" not in ld_parts and "/app/lib/i386-linux-gnu" not in existing_ld:
            ld_parts.append("/app/lib/i386-linux-gnu")
        env["LD_LIBRARY_PATH"] = ":".join(ld_parts)
        if has_sdl_compat and not enable_gs:
            env["SDL12COMPAT_OPENGL_SCALING"] = "0"
            if video_driver == "auto":
                if env.get("WAYLAND_DISPLAY"):
                    env["SDL_VIDEODRIVER"] = "wayland"
                    env["SDL_VIDEO_WAYLAND_ALLOW_LIBDECOR"] = "1"
                    env["SDL_ENABLE_SCREEN_KEYBOARD"] = "0"
                elif env.get("DISPLAY"):
                    env["SDL_VIDEODRIVER"] = "x11"
            if env.get("SDL_AUDIODRIVER") == "pulse":
                env.pop("SDL_AUDIODRIVER", None)

    return subprocess.Popen(raw_cmd, cwd=str(cwd), env=env)
