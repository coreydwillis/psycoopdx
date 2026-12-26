"""Main resizable libadwaita window for Brain Tumbler."""
from __future__ import annotations

from collections.abc import Callable
from pathlib import Path
import threading
import time

import gi

gi.require_version("Gtk", "4.0")
gi.require_version("Adw", "1")
from gi.repository import Adw, Gdk, Gio, GLib, Gtk, Pango  # noqa: E402

from .. import APP_ID, APP_NAME, VERSION  # noqa: E402
from ..core.controller_prompts import (  # noqa: E402
    PROMPT_STYLES,
    apply_controller_prompt_pack,
)
from ..core.controls import (  # noqa: E402
    GAMEPAD_OPTIONS,
    INPUT_ACTIONS,
    KEYBOARD_MOUSE_OPTIONS,
    ControlSettings,
)
from ..core.fixes import (  # noqa: E402
    ModernizationFixes,
    apply_linux_openal_fix,
    apply_profile_fixes,
    find_profile_inis,
    list_profile_names,
    system_openal_32bit_available,
)
from ..core.gameplay import (  # noqa: E402
    PERCENT_CHOICES,
    GameplaySettings,
    build_tweak_list,
    load_gameplay_settings,
)
from ..core.graphics import (  # noqa: E402
    AF_LEVELS,
    BLUR_QUALITY_LEVELS,
    FOG_MODE_DESCRIPTIONS,
    FOG_MODES,
    LOD_MODE_DESCRIPTIONS,
    LOD_MODES,
    MSAA_LEVELS,
    SHADOW_DISTANCE_LEVELS,
    SHADOW_RESOLUTION_LEVELS,
    SHARPNESS_LEVELS,
    EnhancedGraphicsSettings,
    build_graphics_env_vars,
    find_linux_graphics_library,
    load_enhanced_graphics,
)
from ..core import flatpak, hosting, multiplayer, online, recomp  # noqa: E402
from ..core.screen import is_old_wrong_size, read_screen_modes, real_size  # noqa: E402
from ..core.settings import (  # noqa: E402
    PRESET_RESOLUTIONS,
    DisplaySettings,
    display_settings_path,
    find_game_dir,
    gamescope_available,
    is_valid_game_dir,
    launch_psychonauts,
    launcher_config_path,
    load_control_settings,
    load_display_settings,
    load_launcher_config,
    load_modernization_fixes,
    save_display_settings,
    save_launcher_config,
    sync_fixes_from_controls,
)
from ..core.updater import (  # noqa: E402
    ReleaseUpdate,
    can_self_install,
    check_for_update,
    describe_update,
    install_update,
    is_flatpak,
    wants_test_versions,
)
from .cut_content_page import CutContentPage  # noqa: E402
from .hosting_page import HostingPage  # noqa: E402
from .rows import make_combo_row as _make_combo_row  # noqa: E402


def _esc(text: str) -> str:
    return GLib.markup_escape_text(text or "")


def _can_offer_recomp() -> bool:
    """A Flatpak can't use the computer's compiler, so it needs its own."""
    return not is_flatpak() or recomp.FLATPAK_TOOLS.is_dir()


def _downloads_dir() -> Path:
    """The Downloads folder, which has another name in other languages."""
    folder = GLib.get_user_special_dir(GLib.UserDirectory.DIRECTORY_DOWNLOAD)
    return Path(folder) if folder else Path.home() / "Downloads"


_ACTION_LABELS = {k: lbl for k, lbl, _ in INPUT_ACTIONS}
_KB_TOKENS = [tok for tok, _ in KEYBOARD_MOUSE_OPTIONS]
_KB_LABELS = [lbl for _, lbl in KEYBOARD_MOUSE_OPTIONS]
_GP_TOKENS = [tok for tok, _ in GAMEPAD_OPTIONS]
_GP_LABELS = [lbl for _, lbl in GAMEPAD_OPTIONS]
_KB_PRESET_KEYS = ("modern", "classic", "esdf", "custom")
_GP_PRESET_KEYS = ("modern", "classic", "custom")

_CAM_HORIZ_DESCS = (
    "Push right to look right (standard modern controls).",
    "Original 2005 orbital camera (push right to orbit left).",
)
_CAM_VERT_DESCS = (
    "Push up to look up (standard modern controls).",
    "Flight-style vertical look (push down to look up).",
)
_FP_VERT_DESCS = (
    "Push up to aim up in first-person and PSI Blast aiming.",
    "Flight-style vertical aim (push down to aim up).",
)
_KB_PRESET_DESCS = (
    "WASD move, E interact, C cancel, V first-person, Q / F / Right-Click PSI powers.",
    "Original defaults: WASD move, F interact, X cancel, Z first-person, Q / E / Right-Click PSI.",
    "Ergonomic ESDF move, R interact, C cancel, V first-person, W / G / Right-Click PSI.",
    "Custom bindings; pick any action below to remap with automatic conflict swapping.",
)
_GP_PRESET_DESCS = (
    "Jump on A/Cross, Attack on X/Square, Cancel on B/Circle, PSI on RB + D-Pad.",
    "Original Psychonauts 2005 gamepad button layout.",
    "Custom controller bindings; pick any action below to remap.",
)


class PsychonautsWindow(Adw.ApplicationWindow):
    def __init__(self, app: Adw.Application, initial_game_dir: Path | None = None):
        super().__init__(application=app, title=APP_NAME)
        self.set_default_size(960, 760)
        self.set_size_request(440, 520)
        self._load_css()

        first_start = not launcher_config_path().is_file()
        self.cfg = load_launcher_config()
        if initial_game_dir and is_valid_game_dir(initial_game_dir):
            self.cfg["game_dir"] = str(initial_game_dir)
            save_launcher_config(self.cfg)
        elif not is_valid_game_dir(self.cfg.get("game_dir")):
            found = find_game_dir()
            if found:
                self.cfg["game_dir"] = str(found)
                save_launcher_config(self.cfg)

        self.has_gamescope = gamescope_available()
        self.has_system_openal = system_openal_32bit_available()
        self.monitor_size = self._detect_monitor_size()
        self.settings = load_display_settings()
        self._picked_size = first_start or not display_settings_path().is_file()
        if self._picked_size and self.monitor_size:
            self.settings.screen_width, self.settings.screen_height = self.monitor_size
        self.fixes = load_modernization_fixes(self.cfg)
        self.enhanced_graphics = load_enhanced_graphics(self.cfg)
        self.gameplay = load_gameplay_settings(self.cfg)
        self.has_graphics_mod = find_linux_graphics_library() is not None
        self.controls = load_control_settings(
            self.cfg,
            data_dir=display_settings_path().parent,
            game_dir=self.cfg.get("game_dir") or None,
        )
        if isinstance(self.cfg.get("controls"), dict):
            apply_profile_fixes(
                self.fixes,
                data_dir=display_settings_path().parent,
                game_dir=self.cfg.get("game_dir") or None,
                controls=self.controls,
            )
        self._pending_update: ReleaseUpdate | None = None
        self._restart_ready = False
        self._updating = False
        self._online_checking = False
        self._online_checked = float("-inf")
        self._game_status = ""  # while the game starts or runs
        self._profile_note = "Auto-sync ready"
        self._loading = False
        self._watched_game_proc = None
        self._profile_watch_source: int | None = None
        self._debounced_saves: dict[str, int] = {}
        self._debounced_callbacks: dict[str, object] = {}
        self._register_actions()
        self.connect("notify::is-active", self._on_window_active_changed)
        self.connect("close-request", self._on_close_request)

        self.toast_overlay = Adw.ToastOverlay()
        self.root_stack = Gtk.Stack(transition_type=Gtk.StackTransitionType.CROSSFADE)
        self.toast_overlay.set_child(self.root_stack)
        self.set_content(self.toast_overlay)

        self._recomp_building = False
        if not _can_offer_recomp():
            if recomp.EngineMode.parse(self.cfg.get("engine_mode")) == recomp.EngineMode.RECOMP:
                self.cfg["engine_mode"] = recomp.EngineMode.NATIVE.value
                save_launcher_config(self.cfg)
        elif not self.cfg.get("recomp_source"):
            detected_src = recomp.auto_detect_windows_source(downloads=_downloads_dir())
            if detected_src is not None:
                self.cfg["recomp_source"] = str(detected_src)
                save_launcher_config(self.cfg)
        self._recomp_readiness = recomp.check_recomp_readiness(
            Path(self.cfg.get("recomp_source", "")) if self.cfg.get("recomp_source") else None
        )
        self.root_stack.add_named(self._build_home_page(), "home")

        toolbar = Adw.ToolbarView()
        self.root_stack.add_named(toolbar, "settings")
        self.root_stack.set_visible_child_name("home")

        # The same frame as on Windows and macOS: a banner with the menu, tabs down the left side, and a
        # bottom bar with the status and Play
        self.view_stack = Adw.ViewStack(hexpand=True, vexpand=True)

        # Header bar
        header = Adw.HeaderBar(title_widget=Adw.WindowTitle(title="Brain Tumbler"))
        back_btn = Gtk.Button(label="Back")
        back_btn.connect("clicked", lambda *_: self._show_home())
        header.pack_start(back_btn)

        menu = Gio.Menu()
        updates = Gio.Menu()
        updates.append("Check for Updates", "win.check-updates")
        updates.append("Get Test Versions", "win.test-versions")
        menu.append_submenu("Updates", updates)
        advanced = Gio.Menu()
        advanced.append("Open Settings Folder", "win.open-config")
        advanced.append("Open Multiplayer Mods Folder", "win.open-mods")
        advanced.append("Open Multiplayer Logs", "win.open-logs")
        menu.append_submenu("Advanced", advanced)
        menu.append(f"About {APP_NAME}", "win.about")
        header.pack_end(
            Gtk.MenuButton(icon_name="open-menu-symbolic", menu_model=menu, tooltip_text="Menu", primary=True)
        )
        toolbar.add_top_bar(header)

        toolbar.add_top_bar(self._build_banner())
        self.update_banner = Adw.Banner(title="", button_label="Update", use_markup=False, revealed=False)
        self.update_banner.connect("button-clicked", lambda *_: self._on_update_clicked())
        toolbar.add_top_bar(self.update_banner)

        self.tab_list = Gtk.ListBox(selection_mode=Gtk.SelectionMode.BROWSE, css_classes=["navigation-sidebar"])
        self.tab_list.set_size_request(220, -1)
        self.tab_list.connect("row-selected", self._on_tab_selected)
        sidebar_col = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        self.search_entry = Gtk.SearchEntry(placeholder_text="Find a setting…", margin_start=10, margin_end=10, margin_top=10)
        self.search_entry.connect("search-changed", lambda e: self._on_search_changed(e.get_text()))
        sidebar_col.append(self.search_entry)
        sidebar_col.append(self.tab_list)
        self.sidebar = Gtk.Box()
        self.sidebar.append(sidebar_col)
        self.sidebar.append(Gtk.Separator(orientation=Gtk.Orientation.VERTICAL))
        body = Gtk.Box()
        body.append(self.sidebar)
        body.append(self.view_stack)
        toolbar.set_content(body)

        # In a narrow window the tabs move to the bottom
        switcher_bar = Adw.ViewSwitcherBar(stack=self.view_stack)
        toolbar.add_bottom_bar(switcher_bar)
        toolbar.add_bottom_bar(self._build_play_bar())
        narrow = Adw.Breakpoint.new(Adw.BreakpointCondition.parse("max-width: 680px"))
        narrow.add_setter(self.sidebar, "visible", False)
        narrow.add_setter(switcher_bar, "reveal", True)
        self.add_breakpoint(narrow)

        # =====================================================================
        # TAB 1: Display
        # =====================================================================
        display_page = Adw.PreferencesPage()
        self._add_tab(display_page, "display", "Display", "video-display-symbolic")

        # Prepare Launch page early so engine & game groups attach cleanly
        launch_page = Adw.PreferencesPage()

        # ---- Engine group (Native Linux vs Linux Recomp) ----
        engine_group = Adw.PreferencesGroup(
            title="Engine",
            description=(
                "This Flatpak runs the native Linux build." if not _can_offer_recomp() else
                "Run the native Linux build or compile the local Linux Recomp (Vulkan) from a Windows Steam/GOG copy or GOG offline installer."
            ),
        )
        self.engine_row = _make_combo_row(
            "Runtime Engine",
            ["Native Linux", "Linux Recomp (Vulkan)"] if _can_offer_recomp() else ["Native Linux"],
            subtitle=(
                "Linux Recomp has to be built on your computer, and this Flatpak has no compiler. To use it, install the .deb or Arch package."
                if not _can_offer_recomp() else "Switch between the store's Linux build and the local static recompilation."
            ),
        )
        self.engine_row.set_selected(1 if recomp.EngineMode.parse(self.cfg.get("engine_mode")) == recomp.EngineMode.RECOMP else 0)
        self.engine_row.connect("notify::selected", lambda *_: self._on_engine_changed())
        engine_group.add(self.engine_row)

        self.recomp_source_row = Adw.ActionRow(
            title="Windows Copy or GOG Offline Installer",
            subtitle=_esc(self.cfg.get("recomp_source") or "Pick Psychonauts.exe in a Windows copy, or GOG's setup_psychonauts_*.exe with its .bin files beside it"),
        )
        self.recomp_browse_btn = Gtk.Button(label="Choose…", valign=Gtk.Align.CENTER)
        self.recomp_browse_btn.connect("clicked", lambda *_: self._choose_recomp_source())
        self.recomp_source_row.add_suffix(self.recomp_browse_btn)
        engine_group.add(self.recomp_source_row)

        self.recomp_status_row = Adw.ActionRow(title="Linux Recomp Status", subtitle="")
        self.recomp_build_btn = Gtk.Button(label="Build Linux Recomp", valign=Gtk.Align.CENTER)
        self.recomp_build_btn.add_css_class("suggested-action")
        self.recomp_build_btn.connect("clicked", lambda *_: self._build_recomp())
        self.recomp_status_row.add_suffix(self.recomp_build_btn)
        self.recomp_copy_btn = Gtk.Button(label="Copy Command", valign=Gtk.Align.CENTER, visible=False)
        self.recomp_copy_btn.connect("clicked", lambda *_: self._copy_recomp_command())
        self.recomp_status_row.add_suffix(self.recomp_copy_btn)
        self.recomp_cancel_btn = Gtk.Button(label="Cancel", valign=Gtk.Align.CENTER, visible=False)
        self.recomp_cancel_btn.connect("clicked", lambda *_: self._cancel_recomp_build())
        self.recomp_status_row.add_suffix(self.recomp_cancel_btn)
        engine_group.add(self.recomp_status_row)

        self.recomp_progress_bar = Gtk.ProgressBar(
            show_text=True,
            margin_top=6,
            margin_bottom=6,
            visible=False,
        )
        engine_group.add(self.recomp_progress_bar)

        self.recomp_log_view = Gtk.TextView(
            editable=False, cursor_visible=False, monospace=True, wrap_mode=Gtk.WrapMode.WORD_CHAR,
            left_margin=8, right_margin=8, top_margin=8, bottom_margin=8,
        )
        self.recomp_log_row = Adw.ExpanderRow(title="Build Log", visible=False)
        self.recomp_log_row.add_row(Gtk.ScrolledWindow(child=self.recomp_log_view, height_request=180))
        engine_group.add(self.recomp_log_row)

        self.recomp_cache_row = Adw.ActionRow(
            title="Build Cache",
            subtitle="Downloaded source and compiled files. Your finished build, game files and saves stay.",
        )
        self.recomp_clear_btn = Gtk.Button(label="Clear Build Cache", valign=Gtk.Align.CENTER)
        self.recomp_clear_btn.connect("clicked", lambda *_: self._clear_recomp_cache())
        self.recomp_cache_row.add_suffix(self.recomp_clear_btn)
        engine_group.add(self.recomp_cache_row)

        self.recomp_fresh_row = Adw.ActionRow(
            title="Start Fresh",
            subtitle="Still not working after a rebuild? This deletes everything earlier builds made. Your saves and your own copy of the game stay.",
        )
        self.recomp_fresh_btn = Gtk.Button(label="Start Fresh…", valign=Gtk.Align.CENTER)
        self.recomp_fresh_btn.connect("clicked", lambda *_: self._ask_start_fresh())
        self.recomp_fresh_row.add_suffix(self.recomp_fresh_btn)
        engine_group.add(self.recomp_fresh_row)
        launch_page.add(engine_group)
        self._refresh_recomp_ui()

        # ---- Reset group ----
        reset_group = Adw.PreferencesGroup(title="Reset All Settings")
        for title, subtitle, handler in (
            (
                "Reset to Recommended",
                "See farther with more detail and a wider view, and use modern controls.",
                self._restore_defaults,
            ),
            (
                "Reset to Game Defaults",
                "Everything the way the game shipped in 2005.",
                self._restore_game_defaults,
            ),
        ):
            reset_btn = Gtk.Button(label="Reset", valign=Gtk.Align.CENTER)
            reset_btn.connect("clicked", lambda _btn, t=title, h=handler: self._confirm_reset(t, h))
            reset_row = Adw.ActionRow(title=title, subtitle=subtitle)
            reset_row.add_suffix(reset_btn)
            reset_group.add(reset_row)

        # ---- Display group ----
        display_group = Adw.PreferencesGroup(
            title="Display",
            description="Configured directly in DisplaySettings.ini before Psychonauts starts.",
        )

        res_labels = [label for _, _, label in PRESET_RESOLUTIONS] + ["Custom"]
        self.res_row = _make_combo_row(
            "Resolution",
            res_labels,
            subtitle="Sets ScreenWidth and ScreenHeight in DisplaySettings.ini.",
        )
        self.res_row.connect("notify::selected", self._on_res_preset_changed)
        display_group.add(self.res_row)

        self.width_row = Adw.SpinRow.new_with_range(640, 7680, 1)
        self.width_row.set_title("Custom Width")
        self.width_row.connect("notify::value", lambda *_: self._save_from_ui())
        display_group.add(self.width_row)

        self.height_row = Adw.SpinRow.new_with_range(480, 4320, 1)
        self.height_row.set_title("Custom Height")
        self.height_row.connect("notify::value", lambda *_: self._save_from_ui())
        display_group.add(self.height_row)

        self.fullscreen_row = Adw.SwitchRow(
            title="Fullscreen",
            subtitle="Disable to play in a movable window.",
        )
        self.fullscreen_row.connect("notify::active", lambda *_: self._save_from_ui())
        display_group.add(self.fullscreen_row)

        self.vsync_row = Adw.SwitchRow(
            title="Vertical Sync (VSync)",
            subtitle="Prevents screen tearing; keep off if you notice mouse lag.",
        )
        self.vsync_row.connect("notify::active", lambda *_: self._save_from_ui())
        display_group.add(self.vsync_row)

        gamma_scale = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, 0.5, 2.0, 0.05)
        gamma_scale.set_size_request(160, -1)
        gamma_scale.set_valign(Gtk.Align.CENTER)
        self.gamma_label = Gtk.Label(width_chars=5, xalign=1, css_classes=["numeric", "dim-label"])
        gamma_scale.connect("value-changed", self._on_gamma_changed)
        self.gamma_scale = gamma_scale
        gamma_row = Adw.ActionRow(title="Gamma Correction", subtitle="Adjust overall brightness (default 1.00).")
        gamma_row.add_suffix(gamma_scale)
        gamma_row.add_suffix(self.gamma_label)
        display_group.add(gamma_row)
        display_page.add(display_group)

        # =====================================================================
        # TAB 2: Graphics
        # =====================================================================
        graphics_page = Adw.PreferencesPage()
        self._add_tab(graphics_page, "graphics", "Graphics", "applications-graphics-symbolic")

        # ---- Graphics group ----
        gfx_group = Adw.PreferencesGroup(title="Graphics Quality")

        self.shadows_row = Adw.SwitchRow(title="Shadows", subtitle="Dynamic character and world shadows.")
        self.shadows_row.connect("notify::active", lambda *_: self._save_from_ui())
        gfx_group.add(self.shadows_row)

        self.fsaa_row = Adw.SwitchRow(
            title="Anti-Aliasing (FSAA)",
            subtitle="Smooth jagged edges; turn off if you see cursor or rendering glitches.",
        )
        self.fsaa_row.connect("notify::active", lambda *_: self._save_from_ui())
        gfx_group.add(self.fsaa_row)

        self.fsfx_row = Adw.SwitchRow(
            title="Full-Screen Effects (FSFX)",
            subtitle="Bloom, psychic vision tints, and post-processing effects.",
        )
        self.fsfx_row.connect("notify::active", lambda *_: self._save_from_ui())
        gfx_group.add(self.fsfx_row)

        self.shading_row = Adw.SwitchRow(
            title="Advanced Shading",
            subtitle="Higher-quality shaders and lighting.",
        )
        self.shading_row.connect("notify::active", lambda *_: self._save_from_ui())
        gfx_group.add(self.shading_row)
        graphics_page.add(gfx_group)

        # ---- Enhanced Graphics (Runtime) group ----
        enh_desc = (
            "Modern rendering enhancements powered by libpsygraphics (draw distance, LOD, filtering, and FOV)."
            if self.has_graphics_mod
            else "Build libpsygraphics.so with scripts/build_linux_graphics.sh to enable runtime graphics enhancements."
        )
        enh_group = Adw.PreferencesGroup(
            title="Enhanced Graphics",
            description=enh_desc,
        )
        gfx_buttons = Gtk.Box(spacing=6, valign=Gtk.Align.CENTER)
        for label, tooltip, values in (
            ("Recommended", "Use the recommended Enhanced Graphics", EnhancedGraphicsSettings.recommended),
            ("Game Defaults", "Turn every Enhanced Graphics option off", EnhancedGraphicsSettings),
        ):
            gfx_btn = Gtk.Button(label=label, tooltip_text=tooltip, css_classes=["flat"])
            gfx_btn.connect("clicked", lambda _btn, v=values: self._set_enhanced_graphics(v()))
            gfx_buttons.append(gfx_btn)
        enh_group.set_header_suffix(gfx_buttons)

        self.lod_row = _make_combo_row(
            "Object Detail Distance (LOD)",
            [lbl for _, lbl in LOD_MODES],
            subtitle=LOD_MODE_DESCRIPTIONS["default"],
        )
        self.lod_row.set_sensitive(self.has_graphics_mod)
        self.lod_row.connect("notify::selected", lambda *_: self._save_enhanced_graphics())
        enh_group.add(self.lod_row)

        dd_scale = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, 1.0, 4.0, 0.5)
        dd_scale.set_size_request(160, -1)
        dd_scale.set_valign(Gtk.Align.CENTER)
        dd_scale.set_sensitive(self.has_graphics_mod)
        self.dd_label = Gtk.Label(width_chars=5, xalign=1, css_classes=["numeric", "dim-label"])
        dd_scale.connect("value-changed", self._on_draw_dist_changed)
        self.dd_scale = dd_scale
        dd_row = Adw.ActionRow(
            title="Draw Distance Multiplier",
            subtitle="Extend the camera far clip plane so distant terrain and structures stay visible.",
        )
        dd_row.add_suffix(dd_scale)
        dd_row.add_suffix(self.dd_label)
        enh_group.add(dd_row)

        self.fog_row = _make_combo_row(
            "Distance Fog",
            [lbl for _, lbl in FOG_MODES],
            subtitle=FOG_MODE_DESCRIPTIONS["default"],
        )
        self.fog_row.set_sensitive(self.has_graphics_mod)
        self.fog_row.connect("notify::selected", lambda *_: self._save_enhanced_graphics())
        enh_group.add(self.fog_row)

        self.af_row = _make_combo_row(
            "Anisotropic Filtering",
            [lbl for _, lbl in AF_LEVELS],
            subtitle="Sharpen angled ground, wall, and distant surfaces.",
        )
        self.af_row.set_sensitive(self.has_graphics_mod)
        self.af_row.connect("notify::selected", lambda *_: self._save_enhanced_graphics())
        enh_group.add(self.af_row)

        self.msaa_row = _make_combo_row(
            "Anti-Aliasing MSAA Level",
            [lbl for _, lbl in MSAA_LEVELS],
            subtitle="Override the default 4x MSAA sample count when Anti-Aliasing (FSAA) is enabled.",
        )
        self.msaa_row.set_sensitive(self.has_graphics_mod)
        self.msaa_row.connect("notify::selected", lambda *_: self._save_enhanced_graphics())
        enh_group.add(self.msaa_row)

        self.sharpness_row = _make_combo_row(
            "Texture Sharpness",
            [lbl for _, lbl in SHARPNESS_LEVELS],
            subtitle="Apply a negative mipmap LOD bias for crisper textures at distance.",
        )
        self.sharpness_row.set_sensitive(self.has_graphics_mod)
        self.sharpness_row.connect("notify::selected", lambda *_: self._save_enhanced_graphics())
        enh_group.add(self.sharpness_row)

        fov_scale = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, 74, 120, 1)
        fov_scale.set_size_request(160, -1)
        fov_scale.set_valign(Gtk.Align.CENTER)
        fov_scale.set_sensitive(self.has_graphics_mod)
        self.fov_label = Gtk.Label(
            width_chars=7, max_width_chars=7, xalign=1, css_classes=["numeric", "dim-label"]
        )
        fov_scale.connect("value-changed", self._on_fov_changed)
        self.fov_scale = fov_scale
        fov_row = Adw.ActionRow(
            title="Camera Field of View (FOV)",
            subtitle="Leftmost is game default (104 deg); slide right for custom gameplay FOV while preserving cutscenes.",
        )
        fov_row.add_suffix(fov_scale)
        fov_row.add_suffix(self.fov_label)
        enh_group.add(fov_row)

        hud_scale = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, 0.50, 1.00, 0.05)
        hud_scale.set_size_request(160, -1)
        hud_scale.set_valign(Gtk.Align.CENTER)
        hud_scale.set_sensitive(self.has_graphics_mod)
        self.hud_scale_label = Gtk.Label(width_chars=6, xalign=1, css_classes=["numeric", "dim-label"])
        hud_scale.connect("value-changed", self._on_hud_scale_changed)
        self.hud_scale = hud_scale
        hud_scale_row = Adw.ActionRow(
            title="HUD / UI Scale",
            subtitle="Shrink in-game HUD icons, health bar, PSI wheel, and counters into the corners on high-res screens.",
        )
        hud_scale_row.add_suffix(hud_scale)
        hud_scale_row.add_suffix(self.hud_scale_label)
        enh_group.add(hud_scale_row)

        self.hud_aspect_row = Adw.SwitchRow(
            title="Fix Widescreen HUD Aspect Ratio",
            subtitle="Un-stretch circular HUD icons and meters from 4:3 to true 1:1 proportions on 16:9 / 16:10 / ultrawide screens.",
        )
        self.hud_aspect_row.set_sensitive(self.has_graphics_mod)
        self.hud_aspect_row.connect("notify::active", lambda *_: self._save_enhanced_graphics())
        enh_group.add(self.hud_aspect_row)

        blur_scale = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, 0, 3, 1)
        blur_scale.set_size_request(160, -1)
        blur_scale.set_valign(Gtk.Align.CENTER)
        blur_scale.set_sensitive(self.has_graphics_mod)
        self.blur_label = Gtk.Label(
            width_chars=7, max_width_chars=7, xalign=1, css_classes=["numeric", "dim-label"]
        )
        blur_scale.connect("value-changed", self._on_blur_quality_changed)
        self.blur_scale = blur_scale
        blur_row = Adw.ActionRow(
            title="Menu Blur / Effects Quality",
            subtitle="Upscale low-res menu blur, pause backdrop, bloom, and psychic projection buffers (1x Default up to 8x).",
        )
        blur_row.add_suffix(blur_scale)
        blur_row.add_suffix(self.blur_label)
        enh_group.add(blur_row)

        self.shadow_res_row = _make_combo_row(
            "Character Shadow Resolution",
            ["Default (1x)", "2x (256 / 128)", "4x (512 / 256)", "8x (1024 / 512)"],
            subtitle="Upscale Raz (128x128) and NPC (64x64) projected shadow maps for crisper shadows.",
        )
        self.shadow_res_row.set_sensitive(self.has_graphics_mod)
        self.shadow_res_row.connect("notify::selected", lambda *_: self._save_enhanced_graphics())
        enh_group.add(self.shadow_res_row)

        self.shadow_dist_row = _make_combo_row(
            "NPC Shadow Draw Distance",
            ["Default (1x)", "2x Farther", "4x Farther", "10x (Match Player)"],
            subtitle="Extend the distance at which NPC projected shadows remain visible.",
        )
        self.shadow_dist_row.set_sensitive(self.has_graphics_mod)
        self.shadow_dist_row.connect("notify::selected", lambda *_: self._save_enhanced_graphics())
        enh_group.add(self.shadow_dist_row)

        self.a2c_row = Adw.SwitchRow(
            title="Alpha-to-Coverage (Foliage Anti-Aliasing)",
            subtitle="Smooth jagged edges on grass, leaves, and fences when MSAA is enabled.",
            sensitive=self.has_graphics_mod,
        )
        self.a2c_row.connect("notify::active", lambda *_: self._save_enhanced_graphics())
        enh_group.add(self.a2c_row)

        self.trilinear_row = Adw.SwitchRow(
            title="Force Trilinear Texture Filtering",
            subtitle="Smooth mipmap transition seams across ground and distant surfaces.",
            sensitive=self.has_graphics_mod,
        )
        self.trilinear_row.connect("notify::active", lambda *_: self._save_enhanced_graphics())
        enh_group.add(self.trilinear_row)

        self.no_bloom_row = Adw.SwitchRow(
            title="Disable Bloom / Glare",
            subtitle="Turn off the glare bloom pass while keeping other full-screen effects active.",
            sensitive=self.has_graphics_mod,
        )
        self.no_bloom_row.connect("notify::active", lambda *_: self._save_enhanced_graphics())
        enh_group.add(self.no_bloom_row)

        self.no_mblur_row = Adw.SwitchRow(
            title="Disable Motion Blur",
            subtitle="Turn off the motion blur overlay without disabling FSFX.",
            sensitive=self.has_graphics_mod,
        )
        self.no_mblur_row.connect("notify::active", lambda *_: self._save_enhanced_graphics())
        enh_group.add(self.no_mblur_row)

        self.no_distort_row = Adw.SwitchRow(
            title="Disable Screen Distortion / Psychedelic Warp",
            subtitle="Turn off full-screen warping effects for visual clarity or motion comfort.",
            sensitive=self.has_graphics_mod,
        )
        self.no_distort_row.connect("notify::active", lambda *_: self._save_enhanced_graphics())
        enh_group.add(self.no_distort_row)

        graphics_page.add(enh_group)

        # ---- Game group (on Launch tab) ----
        game_group = Adw.PreferencesGroup(title="Game")

        choose_btn = Gtk.Button(label="Choose…", valign=Gtk.Align.CENTER)
        choose_btn.connect("clicked", lambda *_: self._choose_game_dir())
        self.game_dir_row = Adw.ActionRow(title="Psychonauts Install Folder")
        self.game_dir_row.add_suffix(choose_btn)
        game_group.add(self.game_dir_row)

        self.args_row = Adw.EntryRow(title="Extra Launch Arguments")
        self.args_row.connect("changed", lambda *_: self._save_launcher_opts())
        game_group.add(self.args_row)

        ini_row = Adw.ActionRow(
            title="Settings File",
            subtitle=_esc(str(display_settings_path())),
        )
        game_group.add(ini_row)
        launch_page.add(game_group)
        launch_page.add(reset_group)

        # =====================================================================
        # TAB 3: Controls
        # =====================================================================
        controls_page = Adw.PreferencesPage()
        self._add_tab(controls_page, "controls", "Controls", "input-gaming-symbolic")

        self.view_stack.connect("notify::visible-child-name", self._on_stack_tab_changed)

        # ---- Save Profiles Sync Status ----
        profiles_group = Adw.PreferencesGroup(
            title="Save Profiles",
            description="Controls and camera fixes are applied automatically to every profile, including new ones created in-game.",
        )
        self.profiles_status_row = Adw.ActionRow(
            title="No save profiles found yet",
            subtitle="Create a profile in-game and the launcher will auto-sync your controls to it.",
        )
        sync_btn = Gtk.Button(label="Sync Profiles", valign=Gtk.Align.CENTER)
        sync_btn.connect("clicked", lambda *_: self._sync_profiles_now(show_toast=True))
        self.profiles_status_row.add_suffix(sync_btn)
        profiles_group.add(self.profiles_status_row)
        controls_page.add(profiles_group)

        # ---- Camera Behavior & Feel ----
        cam_group = Adw.PreferencesGroup(
            title="Camera Behavior &amp; Feel",
            description="Synced automatically across all Psychonauts player profiles.",
        )

        self.cam_horiz_row = _make_combo_row(
            "Horizontal Camera (X)",
            ["Modern", "Classic (Inverted)"],
            subtitle=_CAM_HORIZ_DESCS[0],
        )
        self.cam_horiz_row.connect("notify::selected", lambda *_: self._save_controls_and_fixes())
        cam_group.add(self.cam_horiz_row)

        self.cam_vert_row = _make_combo_row(
            "Vertical Camera (Y)",
            ["Modern", "Inverted (Flight)"],
            subtitle=_CAM_VERT_DESCS[0],
        )
        self.cam_vert_row.connect("notify::selected", lambda *_: self._save_controls_and_fixes())
        cam_group.add(self.cam_vert_row)

        self.fp_vert_row = _make_combo_row(
            "First-Person Vertical Aim",
            ["Standard", "Inverted (Flight)"],
            subtitle=_FP_VERT_DESCS[0],
        )
        self.fp_vert_row.connect("notify::selected", lambda *_: self._save_controls_and_fixes())
        cam_group.add(self.fp_vert_row)

        self.auto_center_row = Adw.SwitchRow(
            title="Auto-Center Camera Behind Raz",
            subtitle="Turn off for free mouse and stick look so the camera stops swinging behind Raz while moving.",
        )
        self.auto_center_row.connect("notify::active", lambda *_: self._save_controls_and_fixes())
        cam_group.add(self.auto_center_row)

        self.auto_level_row = Adw.SwitchRow(
            title="Auto-Level Camera Pitch While Moving",
            subtitle="Off by default so the camera stays at the vertical angle you aimed instead of tilting down when moving Raz.",
        )
        self.auto_level_row.connect("notify::active", lambda *_: self._save_controls_and_fixes())
        cam_group.add(self.auto_level_row)

        sens_scale = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, 0.10, 2.00, 0.05)
        sens_scale.set_size_request(160, -1)
        sens_scale.set_valign(Gtk.Align.CENTER)
        self.sens_label = Gtk.Label(width_chars=5, xalign=1, css_classes=["numeric", "dim-label"])
        sens_scale.connect("value-changed", self._on_sens_changed)
        self.sens_scale = sens_scale
        sens_row = Adw.ActionRow(title="Mouse Look Sensitivity", subtitle="In-game mouse camera speed (default 0.50).")
        sens_row.add_suffix(sens_scale)
        sens_row.add_suffix(self.sens_label)
        cam_group.add(sens_row)

        dz_scale = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, 0.05, 0.40, 0.01)
        dz_scale.set_size_request(160, -1)
        dz_scale.set_valign(Gtk.Align.CENTER)
        self.dz_label = Gtk.Label(width_chars=5, xalign=1, css_classes=["numeric", "dim-label"])
        dz_scale.connect("value-changed", self._on_deadzone_changed)
        self.dz_scale = dz_scale
        dz_row = Adw.ActionRow(title="Controller Stick Deadzone", subtitle="Increase if analog sticks drift (default 0.15).")
        dz_row.add_suffix(dz_scale)
        dz_row.add_suffix(self.dz_label)
        cam_group.add(dz_row)

        self.rumble_row = Adw.SwitchRow(
            title="Controller Vibration (Rumble)",
            subtitle="Haptic feedback on supported controllers.",
        )
        self.rumble_row.connect("notify::active", lambda *_: self._save_controls_and_fixes())
        cam_group.add(self.rumble_row)

        self.controller_spin_row = Adw.SwitchRow(
            title="Fix Modern Controller Camera Spin",
            subtitle="Remaps right-stick look axes so triggers on Xbox, PlayStation, and Steam Deck controllers do not spin the camera.",
        )
        self.controller_spin_row.connect("notify::active", lambda *_: self._save_controls_and_fixes())
        cam_group.add(self.controller_spin_row)

        self.controller_prompts_row = _make_combo_row(
            "In-Game Button Prompts",
            [label for _, label in PROMPT_STYLES],
            subtitle="Replaces in-game controller prompt icons with Xbox, PlayStation, or Nintendo Switch icons (original icons are backed up safely).",
        )
        self.controller_prompts_row.connect("notify::selected", lambda *_: self._save_controls_and_fixes())
        cam_group.add(self.controller_prompts_row)

        self.controller_swap_abxy_row = Adw.SwitchRow(
            title="Swap Nintendo Switch A/B &amp; X/Y Face Buttons",
            subtitle="Matches physical Nintendo Switch Pro Controller layout when launching with SDL gamepad mappings.",
        )
        self.controller_swap_abxy_row.connect("notify::active", lambda *_: self._save_controls_and_fixes())
        cam_group.add(self.controller_swap_abxy_row)

        self.profiles_row = Adw.ActionRow(title="Player Profiles")
        cam_group.add(self.profiles_row)
        controls_page.add(cam_group)

        # ---- Keyboard & Mouse Bindings ----
        kb_group = Adw.PreferencesGroup(
            title="Keyboard &amp; Mouse Bindings",
            description="Choosing a key already used by another action swaps them automatically.",
        )
        self.kb_preset_row = _make_combo_row(
            "Keyboard Layout Preset",
            ["Modern PC", "Classic PC", "ESDF", "Custom"],
            subtitle=_KB_PRESET_DESCS[0],
        )
        self.kb_preset_row.connect("notify::selected", self._on_kb_preset_changed)
        kb_group.add(self.kb_preset_row)

        self.kb_rows: dict[str, Adw.ComboRow] = {}
        for action_key, action_label, _grp in INPUT_ACTIONS:
            row = _make_combo_row(action_label, _KB_LABELS)
            row.connect("notify::selected", self._make_binding_handler(action_key, gamepad=False))
            kb_group.add(row)
            self.kb_rows[action_key] = row
        controls_page.add(kb_group)

        # ---- Controller / Gamepad Bindings ----
        gp_group = Adw.PreferencesGroup(
            title="Controller / Gamepad Bindings",
            description="Secondary bindings mapped to modern Xbox, PlayStation, and Steam Deck button layouts.",
        )
        self.gp_preset_row = _make_combo_row(
            "Controller Layout Preset",
            ["Modern Controller", "Classic Gamepad", "Custom"],
            subtitle=_GP_PRESET_DESCS[0],
        )
        self.gp_preset_row.connect("notify::selected", self._on_gp_preset_changed)
        gp_group.add(self.gp_preset_row)

        self.gp_rows: dict[str, Adw.ComboRow] = {}
        for action_key, action_label, _grp in INPUT_ACTIONS:
            row = _make_combo_row(action_label, _GP_LABELS)
            row.connect("notify::selected", self._make_binding_handler(action_key, gamepad=True))
            gp_group.add(row)
            self.gp_rows[action_key] = row
        controls_page.add(gp_group)

        # =====================================================================
        # TAB 3: Gameplay
        # =====================================================================
        gameplay_page = Adw.PreferencesPage()
        self._add_tab(gameplay_page, "gameplay", "Gameplay", "applications-games-symbolic")

        animals_group = Adw.PreferencesGroup(
            title="Animals",
            description="Gameplay options are for single player. In multiplayer, the host picks the rules.",
        )
        self.hostile_animals_row = self._add_tweak_row(
            animals_group,
            "Friendly Animals at Camp",
            "Bears and cougars leave Raz alone, and he can't hurt them.",
        )
        self.protect_animals_row = self._add_tweak_row(
            animals_group,
            "Protect Harmless Animals",
            "Raz can't attack squirrels, birds, or seagulls, as in Psychonauts 2. Leave off for the Holiday Dinner achievement.",
        )
        gameplay_page.add(animals_group)

        self.percent_rows: dict[str, Adw.ComboRow] = {}
        difficulty_group = Adw.PreferencesGroup(title="Difficulty")
        self.enemies_attack_row = self._add_tweak_row(
            difficulty_group,
            "Enemies Attack",
            "When off, enemies leave Raz alone and nothing hurts him. A boss fight may need this on.",
        )
        self._add_percent_row(difficulty_group, "enemy_health", "Enemy Health", "How many hits enemies and bosses take.")
        self._add_percent_row(difficulty_group, "enemy_speed", "Enemy Speed", "How fast enemies move and attack.")
        self.one_hit_ko_row = self._add_tweak_row(difficulty_group, "One-Hit KO", "Any hit knocks Raz out.")
        gameplay_page.add(difficulty_group)

        body_group = Adw.PreferencesGroup(title="Speed and Size")
        self._add_percent_row(body_group, "gravity", "Gravity", "How fast Raz falls. Lower gravity also means higher jumps.")
        self._add_percent_row(body_group, "player_speed", "Player Speed", "How fast Raz runs, rolls, and grinds.")
        self._add_percent_row(body_group, "player_size", "Player Size", "How big Raz is.")
        gameplay_page.add(body_group)

        cheats_group = Adw.PreferencesGroup(title="Cheats")
        self.powers_row = self._add_tweak_row(
            cheats_group,
            "Unlock All Abilities",
            "Raz has every PSI power. Turn this off to go back to the ones he has earned.",
        )
        self.items_row = self._add_tweak_row(
            cheats_group,
            "Unlock All Items",
            "Raz gets every shop item and tool, but no story items. They stay in your save.",
        )
        self._add_percent_row(
            cheats_group, "damage_taken", "Damage Taken", "How much health Raz loses when he gets hurt."
        )
        self.regen_row = self._add_tweak_row(
            cheats_group,
            "Regenerate Health",
            "Raz slowly heals, as he does at a high rank.",
        )
        self.lives_row = self._add_tweak_row(
            cheats_group,
            "Unlimited Lives",
            "Raz is never thrown out of a mind for running out of lives.",
        )
        self.ammo_row = self._add_tweak_row(
            cheats_group,
            "Unlimited PSI Blast and Confusion",
            "Ammo refills by itself.",
        )
        gameplay_page.add(cheats_group)

        # =====================================================================
        # TAB 4: Fixes
        # =====================================================================
        fixes_page = Adw.PreferencesPage()
        self._add_tab(fixes_page, "fixes", "Fixes", "applications-utilities-symbolic")

        bugs_group = Adw.PreferencesGroup(
            title="Original Game Bugs",
            description="Fixed while the game runs, in single player. The game's files aren't changed.",
        )
        self.fix_bugs_row = Adw.SwitchRow(title="Fix Known Bugs", sensitive=self.has_graphics_mod)
        self.fix_bugs_row.connect("notify::active", lambda *_: self._set_all_bug_fixes())
        bugs_group.add(self.fix_bugs_row)
        self.raz_lines_row = self._add_tweak_row(
            bugs_group,
            "Raz Speaks His Own Lines",
            "Boyd the milkman and Dr. Loboto no longer say Raz's replies for him.",
        )
        self.boyd_items_row = self._add_tweak_row(
            bugs_group,
            "Boyd's Missing Replies",
            "Boyd answers when Raz shows him the hedge trimmers or Lili's bracelet.",
        )
        self.fred_props_row = self._add_tweak_row(
            bugs_group,
            "Fred's Missing Comments",
            "Fred talks about his gnome, teddy bear, and gurney wheel when you use them.",
        )
        self.cleaver_fire_row = self._add_tweak_row(
            bugs_group,
            "Butcher's Leftover Flames",
            "The cleaver flames go out when the Butcher leaves, instead of burning in the air.",
        )
        self.bug_fix_rows = {
            "fix_raz_lines": self.raz_lines_row,
            "fix_boyd_items": self.boyd_items_row,
            "fix_fred_props": self.fred_props_row,
            "fix_cleaver_fire": self.cleaver_fire_row,
        }
        fixes_page.add(bugs_group)

        compat_group = Adw.PreferencesGroup(title="Linux Compatibility")

        self.gamescope_row = Adw.SwitchRow(
            title="Use Gamescope (Fixes Fullscreen &amp; HiDPI Zoom)",
            subtitle=(
                "Runs Psychonauts inside Gamescope so fullscreen, scaling, and mouse alignment work cleanly on Wayland/Bazzite."
                if self.has_gamescope
                else "Gamescope was not detected on this system."
            ),
            sensitive=self.has_gamescope,
        )
        self.gamescope_row.connect("notify::active", lambda *_: self._save_launcher_opts())
        compat_group.add(self.gamescope_row)

        self.openal_row = Adw.SwitchRow(
            title="Prefer System OpenAL (Optional Audio Workaround)",
            subtitle=(
                "Only enable if you hear silent or crackling audio. Backs up bundled libopenal.so.1 and raises OpenAL-Soft's source limit."
                if self.has_system_openal
                else "32-bit system libopenal.so.1 not detected; keeping bundled audio library."
            ),
            sensitive=self.has_system_openal,
        )
        self.openal_row.connect("notify::active", lambda *_: self._save_controls_and_fixes())
        compat_group.add(self.openal_row)

        self.audio_driver_row = _make_combo_row(
            "SDL Audio Driver",
            ["Auto", "PulseAudio", "ALSA"],
            subtitle="Leave on Auto unless you have audio issues (uses SDL 1.2 driver names).",
        )
        self.audio_driver_row.connect("notify::selected", lambda *_: self._save_controls_and_fixes())
        compat_group.add(self.audio_driver_row)

        self.driver_row = _make_combo_row(
            "SDL Video Driver",
            ["Auto", "X11 (XWayland)", "Wayland"],
            subtitle="Applies when Gamescope is off. Use X11 if fullscreen or mouse input behaves oddly.",
        )
        self.driver_row.connect("notify::selected", lambda *_: self._save_launcher_opts())
        compat_group.add(self.driver_row)

        fixes_page.add(compat_group)

        # =====================================================================
        # TAB 6: Launch
        # =====================================================================
        self._add_tab(launch_page, "launch", "Launch", "media-playback-start-symbolic")

        # =====================================================================
        # TAB 7: Hosting
        # =====================================================================
        self.hosting_page = HostingPage(
            start=lambda: self._play_from_home(multiplayer_mode=True, host=True),
            changed=lambda: self._schedule_debounced_save("hosting", self._save_hosting),
            notify=lambda text: self.toast_overlay.add_toast(Adw.Toast.new(text)),
        )
        self._add_tab(self.hosting_page, "hosting", "Hosting", "network-server-symbolic")

        # =====================================================================
        # TAB 8: Cut Content
        # =====================================================================
        self.cut_content_page = CutContentPage(
            game_dir=lambda: self.cfg.get("game_dir", ""),
            game_running=lambda: bool(self._game_status),
            play=self._play_cut_level,
            notify=lambda text: self.toast_overlay.add_toast(Adw.Toast.new(text)),
        )
        self._add_tab(self.cut_content_page, "cut-content", "Cut Content", "media-optical-symbolic")

        self._populate_ui()
        self.connect("realize", self._on_realize)
        self._check_updates_async(manual=False)
        self._refresh_online_players()
        self._online_seconds = online.refresh_seconds(None)
        self._online_timer = GLib.timeout_add_seconds(self._online_seconds, self._on_online_timer)

    def _make_binding_handler(self, action_key: str, *, gamepad: bool):
        def _handler(row: Adw.ComboRow, *_args) -> None:
            if self._loading:
                return
            tokens = _GP_TOKENS if gamepad else _KB_TOKENS
            idx = row.get_selected()
            if idx < 0 or idx >= len(tokens):
                return
            chosen = tokens[idx]
            swapped = self.controls.set_binding_with_swap(action_key, chosen, gamepad=gamepad)
            self._loading = True
            try:
                self._refresh_binding_rows()
            finally:
                self._loading = False
            self._save_controls_and_fixes()
            if swapped:
                other_lbl = _ACTION_LABELS.get(swapped, swapped)
                self.toast_overlay.add_toast(
                    Adw.Toast.new(f"Swapped binding with {other_lbl}.")
                )

        return _handler

    def _add_tweak_row(self, group: Adw.PreferencesGroup, title: str, subtitle: str) -> Adw.SwitchRow:
        """A switch for something that the native library changes while the game runs."""
        row = Adw.SwitchRow(title=title, subtitle=subtitle, sensitive=self.has_graphics_mod)
        row.connect("notify::active", lambda *_: self._save_gameplay())
        group.add(row)
        return row

    def _add_percent_row(self, group: Adw.PreferencesGroup, name: str, title: str, subtitle: str) -> None:
        """A list of percentages for something that the native library changes while the game runs."""
        choices = PERCENT_CHOICES[name]
        row = _make_combo_row(title, [label for _, label in choices], subtitle=subtitle)
        row.set_selected([value for value, _ in choices].index(100))
        row.set_sensitive(self.has_graphics_mod)
        row.connect("notify::selected", lambda *_: self._save_gameplay())
        group.add(row)
        self.percent_rows[name] = row

    def _build_banner(self) -> Gtk.Widget:
        banner = Gtk.Box(spacing=16, css_classes=["psy-banner"])
        icon = self._build_hero_icon()
        icon.set_valign(Gtk.Align.CENTER)
        banner.append(icon)
        words = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=2, hexpand=True, valign=Gtk.Align.CENTER)
        words.append(Gtk.Label(label="PSYCHONAUTS (2005)", xalign=0, css_classes=["caption"]))
        words.append(Gtk.Label(label=APP_NAME, xalign=0, css_classes=["title-2"]))
        words.append(
            Gtk.Label(
                label=f"Display, controls, gameplay, and fixes - v{VERSION}",
                xalign=0,
                ellipsize=Pango.EllipsizeMode.END,
            )
        )
        banner.append(words)
        return banner

    def _build_play_bar(self) -> Gtk.Widget:
        bar = Gtk.Box(spacing=14, css_classes=["psy-play-bar"])
        words = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=2, hexpand=True, valign=Gtk.Align.CENTER)
        self.status_label = Gtk.Label(xalign=0, css_classes=["heading"])
        self.status_detail = Gtk.Label(
            xalign=0, ellipsize=Pango.EllipsizeMode.END, css_classes=["caption", "dim-label"]
        )
        words.append(self.status_label)
        words.append(self.status_detail)
        bar.append(words)
        self.play_content = Adw.ButtonContent(
            icon_name="media-playback-start-symbolic", label="Play Psychonauts"
        )
        self.play_btn = Gtk.Button(
            child=self.play_content, valign=Gtk.Align.CENTER, css_classes=["suggested-action", "pill"]
        )
        self.play_btn.connect("clicked", lambda *_: self._on_play())
        bar.append(self.play_btn)
        return bar

    def _add_tab(self, page: Gtk.Widget, name: str, title: str, icon_name: str) -> None:
        self.view_stack.add_titled_with_icon(page, name, title, icon_name)
        line = Gtk.Box(spacing=12)
        line.append(Gtk.Image.new_from_icon_name(icon_name))
        line.append(Gtk.Label(label=title, xalign=0))
        row = Gtk.ListBoxRow(child=line, name=name)
        self.tab_list.append(row)
        if self.tab_list.get_selected_row() is None:
            self.tab_list.select_row(row)

    def _on_tab_selected(self, _list, row) -> None:
        if row is not None:
            self.view_stack.set_visible_child_name(row.get_name())
            if row.get_name() == "hosting":
                self._reload_hosting()
            elif row.get_name() == "cut-content":
                self.cut_content_page.reload()

    def _on_search_changed(self, text: str) -> None:
        q = (text or "").strip().lower()
        if not q:
            return
        keywords = (
            (0, ("display", "resolution", "fullscreen", "vsync", "gamma")),
            (1, ("graphics", "lod", "fog", "fov", "shadow", "bloom", "fsaa", "fsfx", "shading", "draw", "anisotropic", "msaa", "blur")),
            (2, ("camera", "control", "invert", "mouse", "gamepad", "xbox", "playstation", "switch", "deadzone", "rumble", "key", "bind")),
            (3, ("gameplay", "cheat", "gravity", "speed", "size", "health", "damage", "life", "lives", "ammo", "power", "item", "animal", "enemy", "enemies")),
            (4, ("fix", "bug", "raz", "boyd", "fred", "butcher", "cleaver", "openal", "gamescope", "wayland")),
            (5, ("launch", "engine", "recomp", "gog", "folder", "args", "reset")),
            (6, ("hosting", "multiplayer", "room", "password", "import", "export", "json", "server", "rules")),
            (7, ("cut content", "ps2", "disc", "iso", "level", "unused")),
        )
        for tab_idx, words in keywords:
            if any(w in q or q in w for w in words):
                self._show_tab(tab_idx)
                return

    def _show_home(self) -> None:
        self._refresh_home_status()
        self.root_stack.set_visible_child_name("home")
        self._refresh_online_players()

    def _refresh_online_players(self) -> None:
        """Updates the Multiplayer button's count, at most every 5 seconds."""
        now = time.monotonic()
        if self._online_checking or now - self._online_checked < 5:
            return
        self._online_checking = True
        self._online_checked = now

        def worker() -> None:
            players = None
            try:
                players = online.count_players(online.find_server())
            finally:
                GLib.idle_add(self._on_online_players, players)

        threading.Thread(target=worker, daemon=True).start()

    def _on_online_players(self, players: int | None) -> bool:
        self._online_checking = False
        self.home_online.set_visible(players is not None)
        if players is not None:
            self.home_online.set_label(online.label(players))
        seconds = online.refresh_seconds(players)
        if self._online_timer and seconds != self._online_seconds:
            GLib.source_remove(self._online_timer)
            self._online_seconds = seconds
            self._online_timer = GLib.timeout_add_seconds(seconds, self._on_online_timer)
        return False

    def _on_online_timer(self) -> bool:
        # Not while a game is in front, or in Settings
        if self.is_active() and self.root_stack.get_visible_child_name() == "home":
            self._refresh_online_players()
        return True

    def _show_settings(self, tab_index: int | None = None) -> None:
        self.root_stack.set_visible_child_name("settings")
        if tab_index is not None:
            self._show_tab(tab_index)

    def _draw_goggles(self, area, cr, width: int, height: int, multi: bool) -> None:
        import math
        if multi:
            cr.set_source_rgb(0x06 / 255.0, 0x19 / 255.0, 0x1d / 255.0)
            s = min(width / 314.0, height / 104.0)
            ox = (width - 304.0 * s) / 2.0 - 4.0 * s
            oy = (height - 96.0 * s) / 2.0 - 16.0 * s
            cr.set_line_width(9.0 * s)
            for cx1, cx2, cy, ls, rs in ((46, 94, 38, 4, 118), (218, 266, 38, 176, 290), (132, 180, 90, 90, 204)):
                cr.move_to(ox + ls * s, oy + cy * s)
                cr.line_to(ox + (ls + 18) * s, oy + cy * s)
                cr.move_to(ox + rs * s, oy + cy * s)
                cr.line_to(ox + (rs + 18) * s, oy + cy * s)
                cr.stroke()
                for cx in (cx1, cx2):
                    cr.arc(ox + cx * s, oy + cy * s, 22 * s, 0, 2 * math.pi)
                    cr.stroke()
        else:
            cr.set_source_rgb(0x1c / 255.0, 0x16 / 255.0, 0x08 / 255.0)
            s = min(width / 156.0, height / 60.0)
            ox = (width - 148.0 * s) / 2.0 - 4.0 * s
            oy = (height - 50.0 * s) / 2.0 - 35.0 * s
            cr.set_line_width(9.0 * s)
            cr.move_to(ox + 4 * s, oy + 60 * s)
            cr.line_to(ox + 26 * s, oy + 60 * s)
            cr.move_to(ox + 130 * s, oy + 60 * s)
            cr.line_to(ox + 152 * s, oy + 60 * s)
            cr.stroke()
            for cx in (50, 106):
                cr.arc(ox + cx * s, oy + 60 * s, 25 * s, 0, 2 * math.pi)
                cr.stroke()

    def _build_home_page(self) -> Gtk.Widget:
        outer = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=0)
        outer.add_css_class("bt-home")

        header = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=12,
                         margin_top=24, margin_bottom=16, margin_start=32, margin_end=32)
        title_box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=2, hexpand=True)
        title_row = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=8)
        lbl_title = Gtk.Label(label="Brain Tumbler", xalign=0)
        lbl_title.add_css_class("bt-title")
        lbl_ver = Gtk.Label(label=f"v{VERSION}", valign=Gtk.Align.CENTER)
        lbl_ver.add_css_class("bt-version-pill")
        title_row.append(lbl_title)
        title_row.append(lbl_ver)
        lbl_sub = Gtk.Label(label="Launcher and multiplayer for Psychonauts", xalign=0)
        lbl_sub.add_css_class("bt-subtitle")
        title_box.append(title_row)
        title_box.append(lbl_sub)
        header.append(title_box)

        host_btn = Gtk.Button(label="Host a Game", valign=Gtk.Align.CENTER)
        host_btn.add_css_class("bt-quiet-btn")
        host_btn.connect("clicked", lambda *_: self._show_settings(6))
        header.append(host_btn)
        settings_btn = Gtk.Button(label="Settings", valign=Gtk.Align.CENTER)
        settings_btn.add_css_class("bt-quiet-btn")
        settings_btn.connect("clicked", lambda *_: self._show_settings())
        header.append(settings_btn)
        outer.append(header)

        self.home_update = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=12,
                                   margin_start=32, margin_end=32, visible=False)
        self.home_update.add_css_class("bt-update-bar")
        self.home_update_label = Gtk.Label(xalign=0, hexpand=True, wrap=True)
        self.home_update_label.add_css_class("bt-status-title")
        self.home_update.append(self.home_update_label)
        self.home_whats_new = Gtk.Button(label="What's New", valign=Gtk.Align.CENTER)
        self.home_whats_new.add_css_class("bt-quiet-btn")
        self.home_whats_new.connect("clicked", lambda *_: self._open_release_page())
        self.home_update.append(self.home_whats_new)
        self.home_update_btn = Gtk.Button(label="Update Now", valign=Gtk.Align.CENTER)
        self.home_update_btn.add_css_class("suggested-action")
        self.home_update_btn.add_css_class("bt-update-btn")
        self.home_update_btn.connect("clicked", lambda *_: self._on_update_clicked())
        self.home_update.append(self.home_update_btn)
        outer.append(self.home_update)

        center = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=24, vexpand=True, valign=Gtk.Align.CENTER,
                         margin_start=32, margin_end=32, margin_bottom=32)
        cards = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=24, homogeneous=True)

        def make_hero_card(title: str, subtitle: str, css_class: str, multi: bool, on_click,
                           badge: Gtk.Label | None = None) -> Gtk.Button:
            btn = Gtk.Button()
            btn.add_css_class(css_class)
            btn.set_size_request(-1, 260)
            box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=12)
            top = Gtk.Box(halign=Gtk.Align.END)  # the same height in both, so the pictures line up
            top.set_size_request(-1, 24)
            if badge:
                top.append(badge)
            box.append(top)
            art = Gtk.DrawingArea()
            art.set_content_width(240 if multi else 160)
            art.set_content_height(90)
            art.set_halign(Gtk.Align.CENTER)
            art.set_valign(Gtk.Align.CENTER)
            art.set_vexpand(True)
            art.set_draw_func(lambda a, cr, w, h, m=multi: self._draw_goggles(a, cr, w, h, m))
            box.append(art)
            text_box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6, vexpand=True, valign=Gtk.Align.END)
            t_lbl = Gtk.Label(label=title, xalign=0)
            t_lbl.add_css_class("bt-card-heading")
            s_lbl = Gtk.Label(label=subtitle, xalign=0)
            s_lbl.add_css_class("bt-card-sub")
            text_box.append(t_lbl)
            text_box.append(s_lbl)
            box.append(text_box)
            # Shown in the corner while the game starts or runs
            btn.busy_box = Gtk.Box(spacing=8, halign=Gtk.Align.END, valign=Gtk.Align.END,
                                   margin_bottom=28, visible=False)
            btn.busy_box.add_css_class("bt-card-badge")
            btn.busy_spinner = Gtk.Spinner()
            btn.busy_label = Gtk.Label()
            btn.busy_box.append(btn.busy_spinner)
            btn.busy_box.append(btn.busy_label)
            overlay = Gtk.Overlay(child=box)
            overlay.add_overlay(btn.busy_box)
            btn.set_child(overlay)
            btn.connect("clicked", lambda *_: on_click())
            return btn

        # Hidden until the server has answered
        self.home_online = Gtk.Label(valign=Gtk.Align.CENTER, visible=False)
        self.home_online.add_css_class("bt-card-badge")
        self.home_single = make_hero_card("Single Player", "Play the original story", "bt-card-single", False,
                                          lambda: self._play_from_home(multiplayer_mode=False))
        self.home_multi = make_hero_card("Multiplayer", "Host or join a game with friends", "bt-card-multi", True,
                                         lambda: self._play_from_home(multiplayer_mode=True), self.home_online)
        cards.append(self.home_single)
        cards.append(self.home_multi)
        center.append(cards)
        self.home_cards = cards

        status_bar = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=16)
        status_bar.add_css_class("bt-status-bar")
        status_text = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=2, hexpand=True)
        self.home_status_title = Gtk.Label(label="Ready to play", xalign=0)
        self.home_status_title.add_css_class("bt-status-title")
        self.home_status_sub = Gtk.Label(label="", xalign=0, ellipsize=Pango.EllipsizeMode.END)
        self.home_status_sub.add_css_class("bt-status-sub")
        status_text.append(self.home_status_title)
        status_text.append(self.home_status_sub)
        status_bar.append(status_text)

        change_btn = Gtk.Button(label="Change Game Copy", valign=Gtk.Align.CENTER)
        change_btn.add_css_class("bt-quiet-btn")
        change_btn.connect("clicked", lambda *_: self._show_settings(5))
        status_bar.append(change_btn)
        center.append(status_bar)

        outer.append(center)
        self._refresh_home_status()
        return outer

    def _refresh_home_status(self) -> None:
        if not hasattr(self, "home_status_title"):
            return
        if self._game_status:
            self.home_status_title.set_label(self._game_status)
            return
        mode = recomp.EngineMode.parse(self.cfg.get("engine_mode"))
        if mode == recomp.EngineMode.RECOMP:
            r = self._recomp_readiness
            if self._recomp_building:
                self.home_status_title.set_label("Building Linux Recomp")
            elif r.can_launch:
                self.home_status_title.set_label("Ready to play")
                self.home_status_sub.set_label(f"Linux Recomp (Vulkan) ready · {self.cfg.get('recomp_source', '')}")
            else:
                self.home_status_title.set_label("Linux Recomp setup needed")
                self.home_status_sub.set_label("Open Change Game Copy to select a Windows folder or GOG offline installer and build.")
            return
        gdir = self.cfg.get("game_dir", "")
        if is_valid_game_dir(gdir):
            self.home_status_title.set_label("Ready to play")
            self.home_status_sub.set_label(
                f"Native Linux copy ready · {self.settings.screen_width} x {self.settings.screen_height}"
            )
        else:
            self.home_status_title.set_label("Choose your game copy")
            self.home_status_sub.set_label(
                "Select your Psychonauts folder under Change Game Copy." if not _can_offer_recomp()
                else "Select your Psychonauts folder or switch to Linux Recomp under Change Game Copy."
            )

    def _play_from_home(self, multiplayer_mode: bool, host: bool = False) -> None:
        if self._game_status:  # it's already starting or running, and the Hosting tab has its own button
            return
        mode = recomp.EngineMode.parse(self.cfg.get("engine_mode"))
        if multiplayer_mode:
            # Multiplayer always uses the original Linux version, also when single player uses the Recomp
            gdir = self.cfg.get("game_dir", "")
            if not is_valid_game_dir(gdir):
                self._show_settings(5)
                self.toast_overlay.add_toast(
                    Adw.Toast.new("Multiplayer needs the original Linux version of Psychonauts. Choose its folder here first.")
                )
                return
            if not self._flatpak_is_complete():
                return
            self._save_from_ui()
            self._save_launcher_opts()
            self._save_controls_and_fixes()
            self._save_enhanced_graphics()
            self._save_gameplay()
            self._start_from_home(True, lambda: self._play_multiplayer(gdir, host))
            return
        if mode == recomp.EngineMode.RECOMP:
            if not self._recomp_readiness.can_launch:
                self._show_settings(5)
                return
            self._start_from_home(False, self._on_play)
            return
        gdir = self.cfg.get("game_dir", "")
        if not is_valid_game_dir(gdir):
            self._show_settings(5)
            return
        self._start_from_home(False, self._on_play)

    def _start_from_home(self, multiplayer_mode: bool, start) -> None:
        """Shows on the pressed button that the game is starting, and locks both until it closes or fails to start."""
        if self.cut_content_page.changing_files:
            self.toast_overlay.add_toast(Adw.Toast.new("Wait for the level files to finish updating."))
            return
        status = "Opening the multiplayer menu…" if multiplayer_mode else "Starting Psychonauts…"
        self._set_game_state(multiplayer_mode, "Starting…", status, spin=True)

        def begin() -> bool:
            proc = start()
            if proc is None:
                self._clear_game_state()
                return False
            started = time.monotonic()
            playing = False

            def watch() -> bool:
                nonlocal playing
                if proc.poll() is None:
                    if not playing and time.monotonic() - started > 8:
                        playing = True
                        self._set_game_state(multiplayer_mode, "Running", "Psychonauts is running", spin=False)
                    return True
                self._clear_game_state()
                if not playing and proc.returncode != 0:
                    self.toast_overlay.add_toast(Adw.Toast.new("Psychonauts closed before it opened. Try again, or try other settings."))
                return False

            GLib.timeout_add(500, watch)
            return False

        GLib.timeout_add(50, begin)  # after the button has been drawn

    def _set_game_state(self, multiplayer_mode: bool, badge: str, status: str, *, spin: bool) -> None:
        self.home_cards.set_sensitive(False)
        for card, multi in ((self.home_single, False), (self.home_multi, True)):
            pressed = multi == multiplayer_mode
            card.busy_box.set_visible(pressed)
            card.busy_label.set_label(badge)
            card.busy_spinner.set_visible(spin)
            card.busy_spinner.set_spinning(spin and pressed)
            if pressed:
                card.add_css_class("bt-busy")
        self._game_status = status
        self._refresh_home_status()

    def _clear_game_state(self) -> None:
        self._game_status = ""
        for card in (self.home_single, self.home_multi):
            card.busy_box.set_visible(False)
            card.busy_spinner.set_spinning(False)
            card.remove_css_class("bt-busy")
        self.home_cards.set_sensitive(True)
        self._refresh_home_status()

    def _on_engine_changed(self) -> None:
        mode = recomp.EngineMode.RECOMP if self.engine_row.get_selected() == 1 else recomp.EngineMode.NATIVE
        self.cfg["engine_mode"] = mode.value
        save_launcher_config(self.cfg)
        self._refresh_recomp_ui()
        self._refresh_home_status()

    def _choose_recomp_source(self) -> None:
        # A folder picker hides files, so the installer looked missing
        exe_filter = Gtk.FileFilter(name="Psychonauts.exe or GOG setup_psychonauts_*.exe")
        exe_filter.add_suffix("exe")
        filters = Gio.ListStore.new(Gtk.FileFilter)
        filters.append(exe_filter)
        dlg = Gtk.FileDialog(title="Choose Psychonauts.exe or GOG Offline Installer", filters=filters)
        src_text = self.cfg.get("recomp_source", "")
        src = Path(src_text) if src_text else None
        start = _downloads_dir() if src is None else src if src.is_dir() else src.parent
        if start.is_dir():
            dlg.set_initial_folder(Gio.File.new_for_path(str(start)))
        def on_done(dialog, res) -> None:
            try:
                file = dialog.open_finish(res)
            except GLib.Error:
                return
            if file and file.get_path():
                self.cfg["recomp_source"] = file.get_path()
                save_launcher_config(self.cfg)
                self._refresh_recomp_ui()
                self._refresh_home_status()
        dlg.open(self, None, on_done)

    def _refresh_recomp_ui(self) -> None:
        if not hasattr(self, "engine_row"):
            return
        is_recomp = self.engine_row.get_selected() == 1
        self.recomp_source_row.set_visible(is_recomp)
        self.recomp_status_row.set_visible(is_recomp)
        self.recomp_cancel_btn.set_visible(self._recomp_building)
        self.recomp_progress_bar.set_visible(is_recomp and self._recomp_building)
        self.recomp_build_btn.set_visible(not self._recomp_building)
        self.recomp_cache_row.set_visible(is_recomp and not self._recomp_building and recomp.decomp_repo_dir().exists())
        self.recomp_fresh_row.set_visible(is_recomp and not self._recomp_building and recomp.has_earlier_work())
        self.recomp_log_row.set_visible(is_recomp and (self._recomp_building or self.recomp_log_view.get_buffer().get_char_count() > 0))
        src_text = self.cfg.get("recomp_source", "")
        self.recomp_source_row.set_subtitle(
            _esc(src_text or "Pick Psychonauts.exe in a Windows copy, or GOG's setup_psychonauts_*.exe with its .bin files beside it")
        )
        if not is_recomp:
            return
        src_path = Path(src_text) if src_text else None
        r = recomp.check_recomp_readiness(src_path)
        self._recomp_readiness = r
        needs_install = not self._recomp_building and (not r.can_launch or r.build_outdated) and r.source_kind in (
            recomp.SourceKind.INSTALLED_FOLDER, recomp.SourceKind.GOG_OFFLINE_INSTALLER
        ) and bool(r.missing_tools) and recomp.install_command(r.missing_tools) is not None
        self.recomp_copy_btn.set_visible(needs_install)
        self.recomp_build_btn.set_visible(not self._recomp_building and not needs_install)
        if self._recomp_building:
            self.recomp_status_row.set_subtitle("Building native Linux Recomp (Vulkan) executable...")
            self.recomp_build_btn.set_sensitive(False)
        elif r.can_launch and needs_install:
            self.recomp_status_row.set_subtitle(
                "An engine update is available, and you can keep playing this build. To rebuild, run this in a terminal first:\n"
                + (recomp.install_command(r.missing_tools) or "")
            )
        elif r.can_launch:
            self.recomp_status_row.set_subtitle(
                "An engine update is available. Rebuild to get it, or keep playing this build."
                if r.build_outdated else "Linux Recomp (Vulkan) build is ready to play."
            )
            self.recomp_build_btn.set_label("Rebuild Linux Recomp")
            self.recomp_build_btn.set_sensitive(r.can_build)
        elif r.source_kind == recomp.SourceKind.NONE:
            self.recomp_status_row.set_subtitle("Choose Psychonauts.exe in a Windows Steam or GOG copy, or GOG's setup_psychonauts_*.exe.")
            self.recomp_build_btn.set_sensitive(False)
        elif r.source_kind == recomp.SourceKind.GOG_MISSING_PARTS:
            self.recomp_status_row.set_subtitle("GOG installer .exe found, but missing sibling -1.bin and/or -2.bin parts in the same folder.")
            self.recomp_build_btn.set_sensitive(False)
        elif r.missing_tools:
            command = recomp.install_command(r.missing_tools)
            self.recomp_status_row.set_subtitle(
                f"Building needs a few more packages. Run this in a terminal, then come back:\n{command}"
                if command else f"Building needs these first: {', '.join(r.missing_tools)}."
            )
            self.recomp_build_btn.set_sensitive(False)
        elif r.source_kind == recomp.SourceKind.GOG_OFFLINE_INSTALLER:
            self.recomp_status_row.set_subtitle("GOG offline installer detected. Click Build Linux Recomp to extract via innoextract and compile.")
            self.recomp_build_btn.set_label("Build Linux Recomp")
            self.recomp_build_btn.set_sensitive(True)
        elif r.has_supported_windows_exe:
            self.recomp_status_row.set_subtitle("Windows Psychonauts.exe verified. Click Build Linux Recomp to compile locally.")
            self.recomp_build_btn.set_label("Build Linux Recomp")
            self.recomp_build_btn.set_sensitive(True)
        else:
            self.recomp_status_row.set_subtitle("No supported Steam/GOG Psychonauts.exe found in the selected folder.")
            self.recomp_build_btn.set_sensitive(False)

    def _ask_start_fresh(self) -> None:
        dlg = Adw.AlertDialog(
            heading="Start Fresh?",
            body=(
                "This deletes the finished build, the downloaded source and the compiled files. It deletes the "
                "unpacked GOG files too if the game you chose can replace them. The next build takes longer. Your saves and your own copy of the game stay."
            ),
        )
        dlg.add_response("cancel", "Cancel")
        dlg.add_response("delete", "Delete Only")
        dlg.set_response_appearance("delete", Adw.ResponseAppearance.DESTRUCTIVE)
        if self._recomp_readiness.can_build:
            dlg.add_response("rebuild", "Delete and Rebuild")
            dlg.set_response_appearance("rebuild", Adw.ResponseAppearance.DESTRUCTIVE)
        dlg.set_default_response("cancel")
        dlg.set_close_response("cancel")
        dlg.connect("response", lambda _d, answer: self._build_recomp(fresh=answer) if answer != "cancel" else None)
        dlg.present(self)

    def _build_recomp(self, fresh: str = "") -> None:
        """Builds. With fresh, deletes what earlier builds made first, and with "delete" only does that."""
        src_text = self.cfg.get("recomp_source", "")
        if self._recomp_building or not (src_text or fresh == "delete"):
            return
        self._recomp_building = True
        job = self._recomp_job = recomp.BuildJob()
        self.recomp_cancel_btn.set_sensitive(not fresh)  # deleting can't be stopped partway
        log = self.recomp_log_view.get_buffer()
        log.set_text("")
        self.recomp_progress_bar.set_fraction(0.02)
        self.recomp_progress_bar.set_text("Starting Linux Recomp build… (2%)")
        self._refresh_recomp_ui()
        self._refresh_home_status()

        def update_progress(frac: float, stage: str) -> bool:
            pct = int(round(max(0.0, min(1.0, frac)) * 100))
            self.recomp_progress_bar.set_fraction(max(0.0, min(1.0, frac)))
            self.recomp_progress_bar.set_text(f"{stage} ({pct}%)")
            self.recomp_status_row.set_subtitle(stage)
            self.home_status_sub.set_label(f"{stage} ({pct}%)")
            return False

        def add_log(line: str) -> bool:
            log.insert(log.get_end_iter(), line)
            if log.get_line_count() > 2000:
                start = log.get_start_iter()
                cut = log.get_start_iter()
                cut.forward_lines(500)
                log.delete(start, cut)
            self.recomp_log_view.scroll_to_iter(log.get_end_iter(), 0.0, False, 0.0, 0.0)
            return False

        def worker() -> None:
            try:
                if fresh:
                    GLib.idle_add(update_progress, 0.0, "Deleting earlier build files...")
                    recomp.delete_earlier_work(Path(src_text) if src_text else None)
                    if fresh == "delete":
                        GLib.idle_add(done, True, "")
                        return
                    GLib.idle_add(self.recomp_cancel_btn.set_sensitive, True)
                ok, msg = recomp.build_recomp_local(
                    Path(src_text),
                    on_log=lambda line: GLib.idle_add(add_log, line),
                    job=job,
                    on_progress=lambda f, s: GLib.idle_add(update_progress, f, s),
                )
            except OSError as error:
                ok, msg = False, str(error)
            GLib.idle_add(done, ok, msg)

        def done(ok: bool, msg: str) -> bool:
            self._recomp_building = False
            self._refresh_recomp_ui()
            self._refresh_home_status()
            if ok:
                text = "Earlier build files deleted." if fresh == "delete" else "Linux Recomp build finished!"
            else:
                text = msg if job.cancelled else f"Build failed: {msg}"
            self.toast_overlay.add_toast(Adw.Toast.new(text))
            return False

        threading.Thread(target=worker, daemon=True).start()

    def _cancel_recomp_build(self) -> None:
        self.recomp_cancel_btn.set_sensitive(False)
        self.recomp_status_row.set_subtitle("Cancelling...")
        self._recomp_job.cancel()

    def _copy_recomp_command(self) -> None:
        self.get_clipboard().set(recomp.install_command(self._recomp_readiness.missing_tools) or "")
        self.toast_overlay.add_toast(Adw.Toast.new("Copied. Paste it into a terminal."))

    def _clear_recomp_cache(self) -> None:
        if self._recomp_building:
            return
        try:
            recomp.clear_build_cache()
            text = "Build cache cleared."
        except OSError as exc:
            text = f"Couldn't clear the build cache: {exc}"
        self.toast_overlay.add_toast(Adw.Toast.new(text))
        self._refresh_recomp_ui()

    def _show_tab(self, index: int) -> None:
        self.root_stack.set_visible_child_name("settings")
        row = self.tab_list.get_row_at_index(index)
        if row is not None:
            self.tab_list.select_row(row)
            row.grab_focus()

    def _on_stack_tab_changed(self, *_args) -> None:
        """Keeps the side tabs right when the tab was changed from the narrow window's bottom tabs."""
        name = self.view_stack.get_visible_child_name()
        index = 0
        while (row := self.tab_list.get_row_at_index(index)) is not None:
            if row.get_name() == name and not row.is_selected():
                self.tab_list.select_row(row)
            index += 1

    def _next_tab(self, step: int) -> None:
        row = self.tab_list.get_selected_row()
        count = self.view_stack.get_pages().get_n_items()
        if row is not None and count:
            self._show_tab((row.get_index() + step) % count)

    def _register_actions(self) -> None:
        keys = Gtk.ShortcutController(
            propagation_phase=Gtk.PropagationPhase.CAPTURE, scope=Gtk.ShortcutScope.MANAGED
        )
        for trigger, run in (
            ("<Control>1", lambda: self._show_tab(0)),
            ("<Control>2", lambda: self._show_tab(1)),
            ("<Control>3", lambda: self._show_tab(2)),
            ("<Control>4", lambda: self._show_tab(3)),
            ("<Control>5", lambda: self._show_tab(4)),
            ("<Control>6", lambda: self._show_tab(5)),
            ("<Control>7", lambda: self._show_tab(6)),
            ("<Control>8", lambda: self._show_tab(7)),
            ("<Control>Tab", lambda: self._next_tab(1)),
            ("<Control><Shift>ISO_Left_Tab", lambda: self._next_tab(-1)),
        ):
            action = Gtk.CallbackAction.new(lambda _w, _a, fn=run: (fn(), True)[1])
            keys.add_shortcut(Gtk.Shortcut.new(Gtk.ShortcutTrigger.parse_string(trigger), action))
        self.add_controller(keys)
        for name, cb in (
            ("check-updates", lambda *_: self._check_updates_async(manual=True)),
            ("open-config", lambda *_: self._open_folder(display_settings_path().parent)),
            # Where the multiplayer mod keeps them (src/adapter/linux_preload_adapter.cpp)
            ("open-mods", lambda *_: self._open_folder(Path.home() / ".local/share/brain-tumbler-multiplayer/mods")),
            ("open-logs", lambda *_: self._open_folder(Path.home() / ".local/share/brain-tumbler-multiplayer")),
            ("about", lambda *_: self._open_about()),
        ):
            act = Gio.SimpleAction.new(name, None)
            act.connect("activate", cb)
            self.add_action(act)
        tests = Gio.SimpleAction.new_stateful(
            "test-versions", None, GLib.Variant.new_boolean(wants_test_versions(self.cfg))
        )
        tests.connect("change-state", self._on_test_versions_changed)
        self.add_action(tests)

    def _refresh_binding_rows(self) -> None:
        kb_preset = self.controls.detect_keyboard_preset()
        self.kb_preset_row.set_selected(
            _KB_PRESET_KEYS.index(kb_preset) if kb_preset in _KB_PRESET_KEYS else 3
        )
        for act, row in self.kb_rows.items():
            tok = self.controls.keyboard_bindings.get(act, "")
            idx = next((i for i, t in enumerate(_KB_TOKENS) if t.lower() == tok.lower()), 0)
            row.set_selected(idx)

        gp_preset = self.controls.detect_gamepad_preset()
        self.gp_preset_row.set_selected(
            _GP_PRESET_KEYS.index(gp_preset) if gp_preset in _GP_PRESET_KEYS else 2
        )
        for act, row in self.gp_rows.items():
            tok = self.controls.gamepad_bindings.get(act, "")
            idx = next((i for i, t in enumerate(_GP_TOKENS) if t.lower() == tok.lower()), 0)
            row.set_selected(idx)

    def _populate_ui(self) -> None:
        self._loading = True
        try:
            s = self.settings
            preset_idx = len(PRESET_RESOLUTIONS)
            for idx, (w, h, _) in enumerate(PRESET_RESOLUTIONS):
                if s.screen_width == w and s.screen_height == h:
                    preset_idx = idx
                    break
            self.res_row.set_selected(preset_idx)
            self.width_row.set_value(s.screen_width)
            self.height_row.set_value(s.screen_height)
            is_custom = preset_idx == len(PRESET_RESOLUTIONS)
            self.width_row.set_visible(is_custom)
            self.height_row.set_visible(is_custom)

            self.fullscreen_row.set_active(s.fullscreen)
            self.vsync_row.set_active(s.vsync)
            self.gamma_scale.set_value(s.gamma_correction)
            self.gamma_label.set_label(f"{s.gamma_correction:.2f}")
            self.shadows_row.set_active(s.shadows)
            self.fsaa_row.set_active(s.fsaa)
            self.fsfx_row.set_active(s.fsfx)
            self.shading_row.set_active(s.advanced_shading)

            eg = self.enhanced_graphics
            lod_keys = [k for k, _ in LOD_MODES]
            self.lod_row.set_selected(lod_keys.index(eg.lod_mode) if eg.lod_mode in lod_keys else 0)
            self.dd_scale.set_value(eg.draw_distance_scale)
            self.dd_label.set_label(f"{eg.draw_distance_scale:.1f}x")
            fog_keys = [k for k, _ in FOG_MODES]
            self.fog_row.set_selected(fog_keys.index(eg.fog_mode) if eg.fog_mode in fog_keys else 0)
            af_keys = [k for k, _ in AF_LEVELS]
            self.af_row.set_selected(af_keys.index(eg.anisotropic_filtering) if eg.anisotropic_filtering in af_keys else 0)
            msaa_keys = [k for k, _ in MSAA_LEVELS]
            self.msaa_row.set_selected(msaa_keys.index(eg.msaa_samples) if eg.msaa_samples in msaa_keys else 0)
            sharp_keys = [k for k, _ in SHARPNESS_LEVELS]
            sharp_idx = min(range(len(sharp_keys)), key=lambda i: abs(sharp_keys[i] - eg.texture_lod_bias))
            self.sharpness_row.set_selected(sharp_idx)
            if eg.fov_override == 0:
                self.fov_scale.set_value(74)
                self.fov_label.set_label("Default")
            else:
                self.fov_scale.set_value(eg.fov_override)
                self.fov_label.set_label(f"{eg.fov_override}°")
            self.hud_scale.set_value(eg.hud_scale)
            self.hud_scale_label.set_label(f"{int(round(eg.hud_scale * 100))}%")
            self.hud_aspect_row.set_active(eg.hud_fix_aspect)
            blur_idx = BLUR_QUALITY_LEVELS.index(eg.blur_quality) if eg.blur_quality in BLUR_QUALITY_LEVELS else 0
            self.blur_scale.set_value(blur_idx)
            self.blur_label.set_label("Default" if eg.blur_quality == 1 else f"{eg.blur_quality}x")
            sres_idx = SHADOW_RESOLUTION_LEVELS.index(eg.shadow_resolution) if eg.shadow_resolution in SHADOW_RESOLUTION_LEVELS else 0
            self.shadow_res_row.set_selected(sres_idx)
            sdist_idx = min(
                range(len(SHADOW_DISTANCE_LEVELS)),
                key=lambda i: abs(SHADOW_DISTANCE_LEVELS[i] - eg.shadow_distance_scale),
            )
            self.shadow_dist_row.set_selected(sdist_idx)
            self.a2c_row.set_active(eg.alpha_to_coverage)
            self.trilinear_row.set_active(eg.trilinear_filtering)
            self.no_bloom_row.set_active(eg.disable_bloom)
            self.no_mblur_row.set_active(eg.disable_motion_blur)
            self.no_distort_row.set_active(eg.disable_screen_distortion)

            gdir = self.cfg.get("game_dir", "")
            self.game_dir_row.set_subtitle(_esc(gdir) if gdir else "Not found. Choose your Psychonauts folder.")
            self.play_btn.set_sensitive(is_valid_game_dir(gdir))

            driver_idx = {"auto": 0, "x11": 1, "wayland": 2}.get(self.cfg.get("video_driver", "auto"), 0)
            self.driver_row.set_selected(driver_idx)
            self.gamescope_row.set_active(bool(self.cfg.get("use_gamescope", True)) and self.has_gamescope)
            self.args_row.set_text(self.cfg.get("extra_args", ""))

            f = self.fixes
            c = self.controls
            self.cam_horiz_row.set_selected(0 if c.modern_cam_horiz else 1)
            self.cam_vert_row.set_selected(0 if c.modern_cam_vert else 1)
            self.fp_vert_row.set_selected(1 if c.invert_fp_vert else 0)
            self.auto_center_row.set_active(c.auto_center_camera)
            self.auto_level_row.set_active(c.auto_level_camera_pitch)
            self.sens_scale.set_value(c.mouse_sensitivity)
            self.sens_label.set_label(f"{c.mouse_sensitivity:.2f}")
            self.dz_scale.set_value(c.joystick_deadzone)
            self.dz_label.set_label(f"{c.joystick_deadzone:.2f}")
            self.rumble_row.set_active(c.enable_rumble)
            self.controller_spin_row.set_active(f.fix_controller_spin)
            prompt_keys = [k for k, _ in PROMPT_STYLES]
            self.controller_prompts_row.set_selected(
                prompt_keys.index(c.controller_prompts) if c.controller_prompts in prompt_keys else 0
            )
            self.controller_swap_abxy_row.set_active(c.controller_swap_abxy)

            self.openal_row.set_active(f.linux_use_system_openal and self.has_system_openal)
            self._refresh_profile_status_row()
            self._refresh_dynamic_subtitles()
            audio_idx = {"auto": 0, "pulse": 1, "alsa": 2}.get(f.linux_audio_driver, 0)
            self.audio_driver_row.set_selected(audio_idx)

            g = self.gameplay
            self.hostile_animals_row.set_active(not g.hostile_camp_animals)
            self.protect_animals_row.set_active(g.protect_animals)
            self.enemies_attack_row.set_active(g.enemies_attack)
            self.one_hit_ko_row.set_active(g.one_hit_ko)
            for name, row in self.percent_rows.items():
                row.set_selected([value for value, _ in PERCENT_CHOICES[name]].index(getattr(g, name)))
            self.regen_row.set_active(g.regenerate_health)
            self.lives_row.set_active(g.unlimited_lives)
            self.ammo_row.set_active(g.unlimited_ammo)
            self.powers_row.set_active(g.unlock_powers)
            self.items_row.set_active(g.unlock_items)
            for name, row in self.bug_fix_rows.items():
                row.set_active(getattr(f, name))
            self._refresh_bug_fixes()

            self._refresh_binding_rows()

            profiles = find_profile_inis(data_dir=display_settings_path().parent, game_dir=gdir or None)
            if profiles:
                noun = "profile" if len(profiles) == 1 else "profiles"
                self.profiles_row.set_subtitle(f"Synced automatically with {len(profiles)} saved {noun}.")
                self._profile_note = f"{len(profiles)} {noun} synced"
            else:
                self.profiles_row.set_subtitle("No saved profiles yet. Fixes will apply automatically after you create one in-game.")
                self._profile_note = "Auto-sync ready"

            self._update_status()
        finally:
            self._loading = False

    def _load_css(self) -> None:
        css_path = Path(__file__).with_name("style.css")
        if not css_path.is_file():
            return
        provider = Gtk.CssProvider()
        provider.load_from_path(str(css_path))
        display = Gdk.Display.get_default()
        if display:
            Gtk.StyleContext.add_provider_for_display(
                display, provider, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION
            )

    @staticmethod
    def _build_hero_icon() -> Gtk.Widget:
        local_svg = Path(__file__).resolve().parents[2] / "packaging" / f"{APP_ID}.svg"
        if local_svg.is_file():
            img = Gtk.Image.new_from_file(str(local_svg))
        else:
            img = Gtk.Image.new_from_icon_name(APP_ID)
        img.set_pixel_size(60)
        return img

    def _update_status(self) -> None:
        """The line at the bottom left: whether the game can start, and how."""
        for cls in ("success", "warning"):
            self.status_label.remove_css_class(cls)
        if not is_valid_game_dir(self.cfg.get("game_dir", "")):
            self.status_label.set_label("Game Folder Required")
            self.status_label.add_css_class("warning")
            self.status_detail.set_label("Choose your Psychonauts folder under Game.")
            return
        self.status_label.set_label("Ready to Play")
        self.status_label.add_css_class("success")
        s = self.settings
        parts = [f"{s.screen_width}×{s.screen_height}", "Fullscreen" if s.fullscreen else "Windowed"]
        if self.has_gamescope and bool(self.cfg.get("use_gamescope", True)):
            parts.append("Gamescope")
        if self.has_graphics_mod and self.enhanced_graphics.needs_native_hook():
            parts.append("Enhanced Graphics")
        if self.has_graphics_mod and build_tweak_list(self.gameplay, self.fixes):
            parts.append("Gameplay Changes")
        parts.append(self._profile_note)
        self.status_detail.set_label(" · ".join(parts))

    def _on_res_preset_changed(self, *_args) -> None:
        if self._loading:
            return
        idx = self.res_row.get_selected()
        is_custom = idx >= len(PRESET_RESOLUTIONS)
        self.width_row.set_visible(is_custom)
        self.height_row.set_visible(is_custom)
        if not is_custom:
            w, h, _ = PRESET_RESOLUTIONS[idx]
            self._loading = True
            self.width_row.set_value(w)
            self.height_row.set_value(h)
            self._loading = False
        self._save_from_ui()

    def _schedule_debounced_save(self, key: str, fn, delay_ms: int = 180) -> None:
        prev = self._debounced_saves.pop(key, None)
        if prev is not None:
            GLib.source_remove(prev)
        self._debounced_callbacks[key] = fn

        def _run() -> bool:
            self._debounced_saves.pop(key, None)
            cb = self._debounced_callbacks.pop(key, None)
            if not self._loading and callable(cb):
                cb()
            return False

        self._debounced_saves[key] = GLib.timeout_add(delay_ms, _run)

    def _on_close_request(self, *_args) -> bool:
        GLib.source_remove(self._online_timer)
        self._online_timer = 0  # an answer can still arrive
        pending = list(self._debounced_saves.items())
        self._debounced_saves.clear()
        callbacks = list(self._debounced_callbacks.values())
        self._debounced_callbacks.clear()
        for _key, source_id in pending:
            GLib.source_remove(source_id)
        for cb in callbacks:
            if callable(cb):
                try:
                    cb()
                except Exception:
                    pass
        return False

    def _on_gamma_changed(self, *_args) -> None:
        val = self.gamma_scale.get_value()
        self.gamma_label.set_label(f"{val:.2f}")
        if not self._loading:
            self._schedule_debounced_save("display", self._save_from_ui)

    def _on_draw_dist_changed(self, *_args) -> None:
        val = round(self.dd_scale.get_value() * 2.0) / 2.0
        self.dd_label.set_label(f"{val:.1f}x")
        if not self._loading:
            self._schedule_debounced_save("enhanced_graphics", self._save_enhanced_graphics)

    def _on_fov_changed(self, *_args) -> None:
        val = int(round(self.fov_scale.get_value()))
        self.fov_label.set_label("Default" if val <= 74 else f"{val}°")
        if not self._loading:
            self._schedule_debounced_save("enhanced_graphics", self._save_enhanced_graphics)

    def _on_hud_scale_changed(self, *_args) -> None:
        val = round(self.hud_scale.get_value() * 20.0) / 20.0
        self.hud_scale_label.set_label(f"{int(round(val * 100))}%")
        if not self._loading:
            self._schedule_debounced_save("enhanced_graphics", self._save_enhanced_graphics)

    def _on_blur_quality_changed(self, *_args) -> None:
        idx = max(0, min(len(BLUR_QUALITY_LEVELS) - 1, int(round(self.blur_scale.get_value()))))
        mult = BLUR_QUALITY_LEVELS[idx]
        self.blur_label.set_label("Default" if mult == 1 else f"{mult}x")
        if not self._loading:
            self._schedule_debounced_save("enhanced_graphics", self._save_enhanced_graphics)

    def _save_enhanced_graphics(self) -> None:
        if self._loading:
            return
        fov_raw = int(round(self.fov_scale.get_value()))
        blur_idx = max(0, min(len(BLUR_QUALITY_LEVELS) - 1, int(round(self.blur_scale.get_value()))))
        self.enhanced_graphics = EnhancedGraphicsSettings(
            lod_mode=LOD_MODES[self.lod_row.get_selected()][0],
            draw_distance_scale=round(self.dd_scale.get_value() * 2.0) / 2.0,
            fog_mode=FOG_MODES[self.fog_row.get_selected()][0],
            anisotropic_filtering=AF_LEVELS[self.af_row.get_selected()][0],
            msaa_samples=MSAA_LEVELS[self.msaa_row.get_selected()][0],
            texture_lod_bias=SHARPNESS_LEVELS[self.sharpness_row.get_selected()][0],
            fov_override=0 if fov_raw <= 74 else fov_raw,
            hud_scale=round(self.hud_scale.get_value() * 20.0) / 20.0,
            hud_fix_aspect=self.hud_aspect_row.get_active(),
            blur_quality=BLUR_QUALITY_LEVELS[blur_idx],
            shadow_resolution=SHADOW_RESOLUTION_LEVELS[self.shadow_res_row.get_selected()],
            shadow_distance_scale=SHADOW_DISTANCE_LEVELS[self.shadow_dist_row.get_selected()],
            alpha_to_coverage=self.a2c_row.get_active(),
            trilinear_filtering=self.trilinear_row.get_active(),
            disable_bloom=self.no_bloom_row.get_active(),
            disable_motion_blur=self.no_mblur_row.get_active(),
            disable_screen_distortion=self.no_distort_row.get_active(),
        )
        self.cfg["enhanced_graphics"] = self.enhanced_graphics.to_dict()
        save_launcher_config(self.cfg)
        self._refresh_dynamic_subtitles()
        self._update_status()

    def _refresh_bug_fixes(self) -> None:
        """Match the Fix Known Bugs switch to the fixes below it."""
        on = sum(row.get_active() for row in self.bug_fix_rows.values())
        total = len(self.bug_fix_rows)
        was_loading, self._loading = self._loading, True
        self.fix_bugs_row.set_active(on == total)
        self._loading = was_loading
        if 0 < on < total:
            self.fix_bugs_row.set_subtitle(f"{on} of {total} fixes are on.")
        else:
            self.fix_bugs_row.set_subtitle(f"Fixes {total} mistakes in the original game.")
        for row in self.bug_fix_rows.values():
            row.set_visible(on != total)

    def _set_all_bug_fixes(self) -> None:
        if self._loading:
            return
        active = self.fix_bugs_row.get_active()
        self._loading = True
        for row in self.bug_fix_rows.values():
            row.set_active(active)
        self._loading = False
        self._save_gameplay()

    def _save_gameplay(self) -> None:
        if self._loading:
            return
        self._refresh_bug_fixes()
        self.gameplay = GameplaySettings(
            hostile_camp_animals=not self.hostile_animals_row.get_active(),
            protect_animals=self.protect_animals_row.get_active(),
            enemies_attack=self.enemies_attack_row.get_active(),
            one_hit_ko=self.one_hit_ko_row.get_active(),
            regenerate_health=self.regen_row.get_active(),
            unlimited_lives=self.lives_row.get_active(),
            unlimited_ammo=self.ammo_row.get_active(),
            unlock_powers=self.powers_row.get_active(),
            unlock_items=self.items_row.get_active(),
            **{
                name: PERCENT_CHOICES[name][row.get_selected()][0]
                for name, row in self.percent_rows.items()
            },
        )
        for name, row in self.bug_fix_rows.items():
            setattr(self.fixes, name, row.get_active())
        self.cfg["gameplay"] = self.gameplay.to_dict()
        self.cfg["fixes"] = self.fixes.to_dict()
        save_launcher_config(self.cfg)
        self._update_status()

    @staticmethod
    def _set_subtitle_if_changed(row: Adw.PreferencesRow, text: str) -> None:
        if row.get_subtitle() != text:
            row.set_subtitle(text)

    def _refresh_dynamic_subtitles(self) -> None:
        self._set_subtitle_if_changed(
            self.lod_row,
            LOD_MODE_DESCRIPTIONS.get(self.enhanced_graphics.lod_mode, LOD_MODE_DESCRIPTIONS["default"]),
        )
        self._set_subtitle_if_changed(
            self.fog_row,
            FOG_MODE_DESCRIPTIONS.get(self.enhanced_graphics.fog_mode, FOG_MODE_DESCRIPTIONS["default"]),
        )
        self._set_subtitle_if_changed(self.cam_horiz_row, _CAM_HORIZ_DESCS[0 if self.controls.modern_cam_horiz else 1])
        self._set_subtitle_if_changed(self.cam_vert_row, _CAM_VERT_DESCS[0 if self.controls.modern_cam_vert else 1])
        self._set_subtitle_if_changed(self.fp_vert_row, _FP_VERT_DESCS[1 if self.controls.invert_fp_vert else 0])
        kb_idx = self.kb_preset_row.get_selected()
        if 0 <= kb_idx < len(_KB_PRESET_DESCS):
            self._set_subtitle_if_changed(self.kb_preset_row, _KB_PRESET_DESCS[kb_idx])
        gp_idx = self.gp_preset_row.get_selected()
        if 0 <= gp_idx < len(_GP_PRESET_DESCS):
            self._set_subtitle_if_changed(self.gp_preset_row, _GP_PRESET_DESCS[gp_idx])

    def _on_sens_changed(self, *_args) -> None:
        val = self.sens_scale.get_value()
        self.sens_label.set_label(f"{val:.2f}")
        if not self._loading:
            self._schedule_debounced_save("controls", self._save_controls_and_fixes)

    def _on_deadzone_changed(self, *_args) -> None:
        val = self.dz_scale.get_value()
        self.dz_label.set_label(f"{val:.2f}")
        if not self._loading:
            self._schedule_debounced_save("controls", self._save_controls_and_fixes)

    def _on_kb_preset_changed(self, *_args) -> None:
        if self._loading:
            return
        idx = self.kb_preset_row.get_selected()
        if idx < 0 or idx >= 3:
            return
        self.controls.apply_keyboard_preset(_KB_PRESET_KEYS[idx])
        self._loading = True
        try:
            self._refresh_binding_rows()
        finally:
            self._loading = False
        self._save_controls_and_fixes()

    def _on_gp_preset_changed(self, *_args) -> None:
        if self._loading:
            return
        idx = self.gp_preset_row.get_selected()
        if idx < 0 or idx >= 2:
            return
        self.controls.apply_gamepad_preset(_GP_PRESET_KEYS[idx])
        self._loading = True
        try:
            self._refresh_binding_rows()
        finally:
            self._loading = False
        self._save_controls_and_fixes()

    def _save_from_ui(self) -> None:
        if self._loading:
            return
        self.settings = DisplaySettings(
            screen_width=int(self.width_row.get_value()),
            screen_height=int(self.height_row.get_value()),
            fullscreen=self.fullscreen_row.get_active(),
            vsync=self.vsync_row.get_active(),
            fsaa=self.fsaa_row.get_active(),
            fsfx=self.fsfx_row.get_active(),
            advanced_shading=self.shading_row.get_active(),
            shadows=self.shadows_row.get_active(),
            gamma_correction=float(self.gamma_scale.get_value()),
        )
        save_display_settings(self.settings, game_dir=self.cfg.get("game_dir"))
        self._update_status()

    def _save_launcher_opts(self) -> None:
        if self._loading:
            return
        self.cfg["video_driver"] = ("auto", "x11", "wayland")[self.driver_row.get_selected()]
        self.cfg["use_gamescope"] = self.gamescope_row.get_active()
        self.cfg["extra_args"] = self.args_row.get_text()
        save_launcher_config(self.cfg)
        self._update_status()

    def _save_controls_and_fixes(self) -> None:
        if self._loading:
            return
        self.controls.modern_cam_horiz = self.cam_horiz_row.get_selected() == 0
        self.controls.modern_cam_vert = self.cam_vert_row.get_selected() == 0
        self.controls.invert_fp_vert = self.fp_vert_row.get_selected() == 1
        self.controls.auto_center_camera = self.auto_center_row.get_active()
        self.controls.auto_level_camera_pitch = self.auto_level_row.get_active()
        self.controls.mouse_sensitivity = round(float(self.sens_scale.get_value()), 2)
        self.controls.joystick_deadzone = round(float(self.dz_scale.get_value()), 2)
        self.controls.enable_rumble = self.rumble_row.get_active()
        prompt_keys = [k for k, _ in PROMPT_STYLES]
        p_idx = self.controller_prompts_row.get_selected()
        self.controls.controller_prompts = prompt_keys[p_idx] if 0 <= p_idx < len(prompt_keys) else "auto"
        self.controls.controller_swap_abxy = self.controller_swap_abxy_row.get_active()

        self.fixes.fix_controller_spin = self.controller_spin_row.get_active()
        self.fixes.linux_use_system_openal = self.openal_row.get_active()
        self.fixes.linux_audio_driver = ("auto", "pulse", "alsa")[
            self.audio_driver_row.get_selected()
        ]
        sync_fixes_from_controls(self.fixes, self.controls)

        self.cfg["fixes"] = self.fixes.to_dict()
        self.cfg["controls"] = self.controls.to_dict()
        save_launcher_config(self.cfg)
        self._refresh_dynamic_subtitles()

        gdir = self.cfg.get("game_dir") or None
        apply_profile_fixes(
            self.fixes,
            data_dir=display_settings_path().parent,
            game_dir=gdir,
            controls=self.controls,
        )
        if gdir and is_valid_game_dir(gdir):
            apply_controller_prompt_pack(gdir, self.controls.controller_prompts)
            if self.has_system_openal:
                apply_linux_openal_fix(gdir, self.fixes.linux_use_system_openal, has_system_openal=True)

    @staticmethod
    def _monitors() -> list[Gdk.Monitor]:
        display = Gdk.Display.get_default()
        return list(display.get_monitors()) if display else []

    @staticmethod
    def _monitor_pixels(monitor: Gdk.Monitor) -> tuple[int, int]:
        geom = monitor.get_geometry()
        # GTK before 4.14 only knows whole-number scales
        scale = monitor.get_scale() if hasattr(monitor, "get_scale") else monitor.get_scale_factor()
        return real_size(geom.width, geom.height, scale, read_screen_modes())

    def _detect_monitor_size(self) -> tuple[int, int] | None:
        monitors = self._monitors()
        return self._monitor_pixels(monitors[0]) if monitors else None

    def _on_realize(self, *_args) -> None:
        surface = self.get_surface()
        handler = 0

        def on_enter(_surface, monitor: Gdk.Monitor) -> None:
            surface.disconnect(handler)
            self._use_window_monitor(monitor)
            self._correct_old_resolution()

        handler = surface.connect("enter-monitor", on_enter)

    def _use_window_monitor(self, monitor: Gdk.Monitor) -> None:
        """With several screens, the right size is that of the one the launcher opened on."""
        previous = self.monitor_size
        self.monitor_size = self._monitor_pixels(monitor)
        current = (self.settings.screen_width, self.settings.screen_height)
        if self._picked_size and current == previous and current != self.monitor_size:
            self.settings.screen_width, self.settings.screen_height = self.monitor_size
            self._populate_ui()

    def _correct_old_resolution(self) -> None:
        """Replaces a size that an older version worked out wrong. Runs once, so a size picked later stays."""
        if self.cfg.get("resolution_checked"):
            return
        self.cfg["resolution_checked"] = True
        save_launcher_config(self.cfg)
        if self._picked_size:
            return
        saved = (self.settings.screen_width, self.settings.screen_height)
        monitors = self._monitors()
        was_wrong = any(
            is_old_wrong_size(saved, m.get_geometry().width, m.get_geometry().height, m.get_scale_factor())
            for m in monitors
        )
        if was_wrong and saved not in [self._monitor_pixels(m) for m in monitors]:
            width, height = self.monitor_size
            self.settings.screen_width, self.settings.screen_height = width, height
            save_display_settings(self.settings, game_dir=self.cfg.get("game_dir"))
            self._populate_ui()
            self.toast_overlay.add_toast(
                Adw.Toast.new(f"Resolution changed to {width} × {height} to match your screen")
            )
        save_launcher_config(self.cfg)

    def _choose_game_dir(self) -> None:
        dialog = Gtk.FileDialog(title="Choose Psychonauts Folder")

        def on_done(dlg, res) -> None:
            try:
                folder = dlg.select_folder_finish(res)
            except Exception:
                return
            if folder and folder.get_path():
                chosen = Path(folder.get_path())
                self.cfg["game_dir"] = str(chosen)
                save_launcher_config(self.cfg)
                self._populate_ui()
                if not is_valid_game_dir(chosen):
                    self.toast_overlay.add_toast(Adw.Toast.new("No Psychonauts executable found in that folder."))

        dialog.select_folder(self, None, on_done)

    def _confirm_reset(self, title: str, handler: Callable[[], None]) -> None:
        dlg = Adw.AlertDialog(
            heading=f"{title}?",
            body="This changes every setting in the launcher, including your key bindings. Your saves aren't touched.",
        )
        dlg.add_response("cancel", "Cancel")
        dlg.add_response("reset", "Reset")
        dlg.set_response_appearance("reset", Adw.ResponseAppearance.DESTRUCTIVE)
        dlg.set_default_response("cancel")
        dlg.set_close_response("cancel")
        dlg.connect("response", lambda _dlg, response: handler() if response == "reset" else None)
        dlg.present(self)

    def _restore_defaults(self) -> None:
        self.settings = DisplaySettings()
        if self.monitor_size:
            self.settings.screen_width, self.settings.screen_height = self.monitor_size
        self.fixes = ModernizationFixes()
        self.enhanced_graphics = EnhancedGraphicsSettings.recommended()
        self.gameplay = GameplaySettings()
        self.controls = ControlSettings()
        self.controls.apply_keyboard_preset("modern")
        self.controls.apply_gamepad_preset("modern")
        sync_fixes_from_controls(self.fixes, self.controls)
        self.cfg["video_driver"] = "auto"
        self.cfg["use_gamescope"] = True
        self.cfg["extra_args"] = ""
        self.cfg["multiplayer"] = False
        self.cfg["fixes"] = self.fixes.to_dict()
        self.cfg["controls"] = self.controls.to_dict()
        self.cfg["enhanced_graphics"] = self.enhanced_graphics.to_dict()
        self.cfg["gameplay"] = self.gameplay.to_dict()
        save_launcher_config(self.cfg)
        save_display_settings(self.settings, game_dir=self.cfg.get("game_dir"))
        gdir = self.cfg.get("game_dir") or None
        apply_profile_fixes(
            self.fixes,
            data_dir=display_settings_path().parent,
            game_dir=gdir,
            controls=self.controls,
        )
        if gdir and is_valid_game_dir(gdir):
            apply_controller_prompt_pack(gdir, self.controls.controller_prompts)
            if self.has_system_openal:
                apply_linux_openal_fix(gdir, self.fixes.linux_use_system_openal, has_system_openal=True)
        self._populate_ui()
        self.toast_overlay.add_toast(Adw.Toast.new("Reset all settings to recommended"))

    def _restore_game_defaults(self) -> None:
        self.settings = DisplaySettings()
        self.enhanced_graphics = EnhancedGraphicsSettings()
        self.gameplay = GameplaySettings()
        self.fixes = ModernizationFixes(
            uninvert_camera=False,
            disable_smart_camera=False,
            fix_controller_spin=False,
            linux_use_system_openal=False,
            linux_audio_driver="auto",
            fix_raz_lines=False,
            fix_boyd_items=False,
            fix_fred_props=False,
            fix_cleaver_fire=False,
        )
        self.controls = ControlSettings(
            modern_cam_horiz=False,
            modern_cam_vert=False,
            invert_fp_vert=False,
            auto_center_camera=True,
            auto_level_camera_pitch=True,
            enable_rumble=True,
            mouse_sensitivity=0.50,
            joystick_deadzone=0.15,
            controller_prompts="original",
        )
        self.controls.apply_keyboard_preset("classic")
        self.controls.apply_gamepad_preset("classic")
        sync_fixes_from_controls(self.fixes, self.controls)
        self.cfg["video_driver"] = "auto"
        self.cfg["use_gamescope"] = False
        self.cfg["extra_args"] = ""
        self.cfg["multiplayer"] = False
        self.cfg["fixes"] = self.fixes.to_dict()
        self.cfg["controls"] = self.controls.to_dict()
        self.cfg["enhanced_graphics"] = self.enhanced_graphics.to_dict()
        self.cfg["gameplay"] = self.gameplay.to_dict()
        save_launcher_config(self.cfg)
        save_display_settings(self.settings, game_dir=self.cfg.get("game_dir"))
        gdir = self.cfg.get("game_dir") or None
        apply_profile_fixes(
            self.fixes,
            data_dir=display_settings_path().parent,
            game_dir=gdir,
            controls=self.controls,
        )
        if gdir and is_valid_game_dir(gdir):
            apply_controller_prompt_pack(gdir, self.controls.controller_prompts)
            if self.has_system_openal:
                apply_linux_openal_fix(gdir, False, has_system_openal=True)
        self._populate_ui()
        self.toast_overlay.add_toast(Adw.Toast.new("Reset all settings to game defaults"))

    def _set_enhanced_graphics(self, values: EnhancedGraphicsSettings) -> None:
        self.enhanced_graphics = values
        self.cfg["enhanced_graphics"] = self.enhanced_graphics.to_dict()
        save_launcher_config(self.cfg)
        self._populate_ui()
        self.toast_overlay.add_toast(Adw.Toast.new("Enhanced Graphics reset"))

    def _open_folder(self, folder: Path) -> None:
        folder.mkdir(parents=True, exist_ok=True)
        Gtk.FileLauncher.new(Gio.File.new_for_path(str(folder))).launch(self, None, None, None)

    def _play_cut_level(self, name: str) -> None:
        if not self.home_cards.get_sensitive():
            self.toast_overlay.add_toast(Adw.Toast.new("Close Psychonauts first."))
            return
        self._start_from_home(False, lambda: self._on_play(name))

    def _on_play(self, cut_level: str = ""):
        """Starts single player, in a leftover level if there's one. Returns its process, or None if it didn't start."""
        self._save_from_ui()
        self._save_launcher_opts()
        self._save_controls_and_fixes()
        self._save_enhanced_graphics()
        self._save_gameplay()
        # The converted levels are in the original game's folder, so it plays them
        if not cut_level and recomp.EngineMode.parse(self.cfg.get("engine_mode")) == recomp.EngineMode.RECOMP:
            src = self.cfg.get("recomp_source", "")
            if not src:
                self.toast_overlay.add_toast(Adw.Toast.new("Choose a Windows Psychonauts folder or GOG offline installer first."))
                return
            try:
                import shlex

                s = self.settings
                b = lambda v: "true" if v else "false"
                ini_text = "\n".join([
                    "[DisplaySettings]",
                    f"ScreenWidth={s.screen_width}",
                    f"ScreenHeight={s.screen_height}",
                    f"FullScreen={b(s.fullscreen)}",
                    f"VSync={b(s.vsync)}",
                    f"FSAA={b(s.fsaa)}",
                    f"FSFX={b(s.fsfx)}",
                    f"AdvancedShading={b(s.advanced_shading)}",
                    f"Shadows={b(s.shadows)}",
                    f"GammaCorrection={s.gamma_correction:.6f}",
                    "",
                ])
                recomp_saves = recomp.recomp_save_dir()
                apply_profile_fixes(
                    self.fixes,
                    data_dir=recomp_saves,
                    game_dir=None,
                    controls=self.controls,
                )
                env_overrides = build_graphics_env_vars(self.enhanced_graphics)
                if not self.controls.auto_level_camera_pitch:
                    env_overrides["PSY_CAM_NO_AUTO_LEVEL"] = "1"
                tweaks = build_tweak_list(self.gameplay, self.fixes)
                if tweaks:
                    env_overrides["PSY_TWEAKS"] = tweaks
                env_overrides["PSY_RECOMP_FULLSCREEN"] = "1" if s.fullscreen else "0"
                env_overrides["PSY_RECOMP_VSYNC"] = "1" if s.vsync else "0"
                env_overrides["PSY_RECOMP_GAMMA"] = f"{s.gamma_correction:.4f}"
                raw_args = (self.cfg.get("extra_args") or "").strip()
                extra_list = shlex.split(raw_args) if raw_args else []
                proc = recomp.launch_recomp(
                    Path(src),
                    display_settings_ini=ini_text,
                    env_overrides=env_overrides,
                    extra_args=extra_list,
                )
                self.toast_overlay.add_toast(Adw.Toast.new("Launching Linux Recomp (Vulkan)…"))
                return proc
            except Exception as exc:
                self.toast_overlay.add_toast(Adw.Toast.new(f"Could not launch: {exc}"))
            return
        gdir = self.cfg.get("game_dir", "")
        if not is_valid_game_dir(gdir):
            self.toast_overlay.add_toast(Adw.Toast.new("Choose your Psychonauts install folder first."))
            return
        if not self._flatpak_is_complete():
            return
        try:
            proc = launch_psychonauts(
                Path(gdir),
                settings=self.settings,
                video_driver=self.cfg.get("video_driver", "auto"),
                use_gamescope=bool(self.cfg.get("use_gamescope", True)),
                output_size=None,
                extra_args=self.cfg.get("extra_args", ""),
                fixes=self.fixes,
                controls=self.controls,
                enhanced_graphics=self.enhanced_graphics,
                gameplay=self.gameplay,
                cut_level=cut_level,
            )
            self._start_profile_watcher(proc)
            self.toast_overlay.add_toast(Adw.Toast.new("Launching Psychonauts…"))
            return proc
        except Exception as exc:
            self.toast_overlay.add_toast(Adw.Toast.new(f"Could not launch: {exc}"))

    # ------------------------------------------------------------------
    # Multiplayer
    # ------------------------------------------------------------------
    def _save_hosting(self) -> bool:
        try:
            hosting.save(self.hosting_page.setup)
            return True
        except OSError as exc:
            self.toast_overlay.add_toast(Adw.Toast.new(f"The hosting setup wasn't saved: {exc.strerror}"))
            return False

    def _reload_hosting(self) -> None:
        """Shows what was changed in the game's own Host menu since."""
        if "hosting" not in self._debounced_saves:
            self.hosting_page.show(hosting.load())

    def _play_multiplayer(self, game_dir: str, host: bool = False):
        program = multiplayer.find_multiplayer()
        if program is None:
            self.toast_overlay.add_toast(
                Adw.Toast.new("The multiplayer files are missing. Install Brain Tumbler again to put them back.")
            )
            return
        try:
            if host:
                if not self._save_hosting():
                    return
                proc = multiplayer.launch(program, game_dir, hosting.hosting_path(), self.hosting_page.password)
            else:
                proc = multiplayer.launch(program, game_dir)
            self._start_profile_watcher(proc)
            self.toast_overlay.add_toast(Adw.Toast.new("Opening your room…" if host else "Opening the multiplayer menu…"))
            return proc
        except OSError as exc:
            self.toast_overlay.add_toast(Adw.Toast.new(f"Multiplayer didn't start: {exc}"))

    def _refresh_profile_status_row(self) -> None:
        gdir = self.cfg.get("game_dir") or None
        names = list_profile_names(data_dir=display_settings_path().parent, game_dir=gdir)
        if not names:
            self.profiles_status_row.set_title("No save profiles found yet")
            self.profiles_status_row.set_subtitle(
                "Create a profile in-game and the launcher will auto-sync your controls to it."
            )
        else:
            plural = "" if len(names) == 1 else "s"
            self.profiles_status_row.set_title(f"Auto-synced to {len(names)} profile{plural}")
            self.profiles_status_row.set_subtitle(_esc(", ".join(names)))

    def _sync_profiles_now(self, *, show_toast: bool = False) -> None:
        gdir = self.cfg.get("game_dir") or None
        modified, total = apply_profile_fixes(
            self.fixes,
            data_dir=display_settings_path().parent,
            game_dir=gdir,
            controls=self.controls,
        )
        self._refresh_profile_status_row()
        self._update_status()
        if show_toast:
            if total == 0:
                self.toast_overlay.add_toast(
                    Adw.Toast.new("No save profiles found yet. Launch Psychonauts and create a profile first.")
                )
            elif modified > 0:
                plural = "" if total == 1 else "s"
                self.toast_overlay.add_toast(
                    Adw.Toast.new(f"Synced controls to {modified} of {total} profile{plural}.")
                )
            else:
                plural = "" if total == 1 else "s"
                self.toast_overlay.add_toast(
                    Adw.Toast.new(f"All {total} profile{plural} are already up to date.")
                )

    def _on_window_active_changed(self, *_args) -> None:
        if self.is_active() and not self._loading:
            self._sync_profiles_now(show_toast=False)
            self._reload_hosting()
            if self.root_stack.get_visible_child_name() == "home":
                self._refresh_online_players()
            if self._recomp_readiness.missing_tools and not self._recomp_building:
                self._refresh_recomp_ui()  # they may have just been installed
                self._refresh_home_status()

    def _start_profile_watcher(self, proc) -> None:
        self._watched_game_proc = proc
        if self._profile_watch_source is not None:
            GLib.source_remove(self._profile_watch_source)
            self._profile_watch_source = None

        def _tick() -> bool:
            alive = self._watched_game_proc is not None and self._watched_game_proc.poll() is None
            gdir = self.cfg.get("game_dir") or None
            modified, total = apply_profile_fixes(
                self.fixes,
                data_dir=display_settings_path().parent,
                game_dir=gdir,
                controls=self.controls,
            )
            self._refresh_profile_status_row()
            self._update_status()
            if modified > 0:
                self.toast_overlay.add_toast(
                    Adw.Toast.new(f"Auto-synced new profile controls ({total} total).")
                )
            if not alive:
                self._profile_watch_source = None
                self._watched_game_proc = None
                return False
            return True

        self._profile_watch_source = GLib.timeout_add_seconds(3, _tick)

    def _on_test_versions_changed(self, action: Gio.SimpleAction, value: GLib.Variant) -> None:
        if self._updating:
            return
        if is_flatpak():
            if value.get_boolean():
                self._show_install_page(
                    "Install the Test Version",
                    "Test versions are installed next to this one, with the same settings and saves, and get their own "
                    f"updates. Install it from this page, then open {APP_NAME} again. To go back, remove it in your app store.",
                )
            else:
                self._show_install_page(
                    "Go Back to the Official Version",
                    "Remove this test version in your app store. If the official version isn't installed, "
                    "get it from this page. Your settings and saves stay.",
                )
            return
        action.set_state(value)
        self.cfg["test_versions"] = value.get_boolean()
        save_launcher_config(self.cfg)
        self._pending_update = None
        self._hide_update()
        self._check_updates_async(manual=True)

    def _check_updates_async(self, *, manual: bool) -> None:
        if self._updating or self._restart_ready:
            return
        tests = wants_test_versions(self.cfg)

        def worker() -> None:
            try:
                upd = check_for_update(include_prereleases=tests)
            except Exception as exc:
                if manual:
                    GLib.idle_add(self._on_update_check_failed, str(exc), tests)
                return
            GLib.idle_add(self._on_update_check_result, upd, manual, tests)

        threading.Thread(target=worker, daemon=True).start()

    def _update_check_is_stale(self, tests: bool) -> bool:
        """An answer from before Get Test Versions was switched, or before an update started, is out of date."""
        return self._updating or self._restart_ready or tests != wants_test_versions(self.cfg)

    def _on_update_check_failed(self, err: str, tests: bool) -> bool:
        if not self._update_check_is_stale(tests):
            self.toast_overlay.add_toast(Adw.Toast.new(f"Update check failed: {err}"))
        return False

    def _on_update_check_result(self, upd: ReleaseUpdate | None, manual: bool, tests: bool) -> bool:
        if self._update_check_is_stale(tests):
            return False
        self._pending_update = upd
        if upd is None:
            self._hide_update()
            if manual:
                self.toast_overlay.add_toast(Adw.Toast.new(f"{APP_NAME} {VERSION} is up to date."))
            return False
        self._show_update(describe_update(upd), "Update Now" if can_self_install(upd) else "View Release")
        return False

    def _show_update(self, message: str, button: str | None = None) -> bool:
        """Shows the same notice on the front page and in Settings."""
        self.update_banner.set_title(message)
        self.home_update_label.set_label(message)
        if button:
            self.update_banner.set_button_label(button)
            self.home_update_btn.set_label(button)
        self.home_update_btn.set_sensitive(not self._updating)
        self.home_whats_new.set_visible(self._pending_update is not None and can_self_install(self._pending_update))
        self.update_banner.set_revealed(True)
        self.home_update.set_visible(True)
        return False

    def _hide_update(self) -> None:
        self.update_banner.set_revealed(False)
        self.home_update.set_visible(False)

    def _open_release_page(self) -> None:
        if self._pending_update:
            Gtk.UriLauncher.new(self._pending_update.html_url).launch(self, None, None, None)

    def _on_update_clicked(self) -> None:
        if self._restart_ready:
            self._restart_updated()
            return
        upd = self._pending_update
        if not upd or self._updating:
            return
        if not can_self_install(upd):
            self._open_release_page()
            return

        self._updating = True
        self._show_update(f"Installing {APP_NAME} {upd.tag}…", "Updating…")

        def worker() -> None:
            try:
                install_update(upd, on_progress=lambda msg: GLib.idle_add(self._show_update, msg))
            except flatpak.NoUpdate:
                GLib.idle_add(self._on_update_missing, upd.tag)
                return
            except Exception as exc:
                GLib.idle_add(self._on_update_failed, str(exc))
                return
            GLib.idle_add(self._on_update_installed, upd.tag)

        threading.Thread(target=worker, daemon=True).start()

    def _on_update_failed(self, err: str) -> bool:
        self._updating = False
        self._show_update(f"Update failed: {err}", "Retry")
        return False

    def _show_command(self, heading: str, body: str, command: str) -> None:
        """Shows a command that has to run outside the sandbox, with a button that copies it."""
        dlg = Adw.AlertDialog(heading=heading, body=f"{body}\n\n{command}")
        dlg.add_response("close", "Close")
        dlg.add_response("copy", "Copy Command")
        dlg.set_response_appearance("copy", Adw.ResponseAppearance.SUGGESTED)
        dlg.set_default_response("copy")

        def on_response(_dialog, response: str) -> None:
            if response == "copy":
                display = Gdk.Display.get_default()
                if display is not None:
                    display.get_clipboard().set(command)
                self.toast_overlay.add_toast(Adw.Toast.new("Copied. Paste it in Terminal."))

        dlg.connect("response", on_response)
        dlg.present(self)

    def _flatpak_is_complete(self) -> bool:
        """The original game is 32-bit, and a Flatpak that isn't from Flathub doesn't bring what it needs."""
        missing = flatpak.missing_parts()
        if missing:
            self._show_command(
                "One More Thing to Install",
                "Psychonauts is a 32-bit game, and the files it needs from Flathub aren't installed. "
                f"Run this in Terminal once, then open {APP_NAME} again.",
                flatpak.install_command(missing),
            )
        return not missing

    def _on_update_installed(self, tag: str) -> bool:
        """The new version is installed next to the running one, so a game that's open can be finished first."""
        self._updating = False
        self._restart_ready = True
        self._show_update(f"{APP_NAME} {tag} is installed. Restart to use it", "Restart Now")
        return False

    def _restart_updated(self) -> None:
        try:
            flatpak.restart(["brain-tumbler"])
        except GLib.Error:
            self.toast_overlay.add_toast(Adw.Toast.new(f"Close {APP_NAME} and open it again."))
            return
        self.get_application().quit()

    def _on_update_missing(self, tag: str) -> bool:
        self._updating = False
        self._show_update(f"{APP_NAME} {tag} is available", "Update Now")
        self._show_install_page(
            "The Update Isn't There Yet",
            f"A new version takes a few minutes to arrive, so try again soon. If you installed {APP_NAME} from a file "
            "and it still doesn't update, install it again from this page. Your settings and saves stay.",
        )
        return False

    def _show_install_page(self, heading: str, body: str) -> None:
        dlg = Adw.AlertDialog(heading=heading, body=body)
        dlg.add_response("close", "Close")
        dlg.add_response("open", "Open Page")
        dlg.set_response_appearance("open", Adw.ResponseAppearance.SUGGESTED)
        dlg.connect("response", lambda _dialog, response: response == "open"
                    and Gtk.UriLauncher.new(flatpak.INSTALL_PAGE).launch(self, None, None, None))
        dlg.present(self)

    def _open_about(self) -> None:
        about = Adw.AboutDialog(
            application_name=APP_NAME,
            application_icon=APP_ID,
            version=VERSION,
            developer_name="Corey Willis",
            comments="Pre-launch graphics, display, camera, and control configurator for Psychonauts.",
            license_type=Gtk.License.MIT_X11,
            website="https://github.com/coreydwillis/brain-tumbler",
            issue_url="https://github.com/coreydwillis/brain-tumbler/issues",
        )
        about.present(self)
