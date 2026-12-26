#!/usr/bin/env python3
"""Starts the installed Linux app, presses its main buttons, and checks what a stand-in game was given.

Usage: test_start_linux.py <folder that holds brain-tumbler and brain-tumbler-multiplayer>
Needs a display (xvfb-run) and a 32-bit compiler. It uses its own home folder.
"""
from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

SHARE = Path(sys.argv[1]).resolve()
SOURCE = Path(__file__).resolve().parents[1] / "tests" / "native" / "fake_game.c"

# Runs in its own process for each press, like a player opening the app
PRESS = """
import sys
sys.path.insert(0, sys.argv[1])
import gi
gi.require_version("Gtk", "4.0")
from gi.repository import GLib, Gtk
from brain_tumbler.__main__ import main

def find(widget, wanted):
    if widget.has_css_class(wanted) or isinstance(widget, Gtk.Button) and widget.get_label() == wanted:
        return widget
    child = widget.get_first_child()
    while child:
        found = find(child, wanted)
        if found:
            return found
        child = child.get_next_sibling()

steps = sys.argv[3:]

def press():
    window = next(iter(Gtk.Window.list_toplevels()), None)
    if window and steps[0].startswith("tab "):
        window._show_settings(int(steps.pop(0)[4:]))
        return True
    button = window and find(window, steps[0])
    if not button or not button.get_mapped() or not button.is_sensitive():
        return True
    button.emit("clicked")
    steps.pop(0)
    if steps:
        return True
    GLib.timeout_add(1500, window.close)
    return False

GLib.timeout_add(500, press)
GLib.timeout_add_seconds(30, lambda: sys.exit(1))
sys.exit(main(["--game-dir", sys.argv[2]]))
"""


def play(game: Path, env: dict[str, str], *buttons: str) -> list[str]:
    button = buttons[-1]
    report = game / "fake-game.txt"
    report.unlink(missing_ok=True)
    app = subprocess.run([sys.executable, "-c", PRESS, str(SHARE / "brain-tumbler"), str(game), *buttons],
                         env=env, stderr=subprocess.PIPE, text=True, timeout=60)
    # An error while drawing doesn't stop the app, but leaves a part of the window empty
    if app.returncode or "Traceback" in app.stderr or "TypeError" in app.stderr:
        raise SystemExit(f"{button}: the app reported an error\n{app.stderr[-4000:]}")
    for _ in range(40):
        if report.is_file():
            return report.read_text(encoding="utf-8").splitlines()
        time.sleep(0.5)
    logs = "\n".join(p.read_text(errors="replace") for p in Path(env["HOME"]).rglob("*.log"))
    raise SystemExit(f"{button}: the game didn't start, or stopped early\n{logs}")


def check(ok: bool, what: str, lines: list[str]) -> None:
    if not ok:
        print("\n".join(lines))
        raise SystemExit(f"FAILED: {what}")
    print(f"ok: {what}")


def main() -> None:
    with tempfile.TemporaryDirectory() as folder:
        home, game = Path(folder) / "home", Path(folder) / "My Games" / "Psychonauts"
        home.mkdir()
        game.mkdir(parents=True)
        subprocess.run(["gcc", "-m32", "-o", str(game / "Psychonauts"), str(SOURCE)], check=True)
        env = {k: v for k, v in os.environ.items() if not k.startswith(("XDG_", "PSY", "BRAIN_TUMBLER_"))}
        env.update(HOME=str(home), GDK_BACKEND="x11", GTK_A11Y="none", XDG_RUNTIME_DIR=str(home))

        lines = play(game, env, "bt-card-single")
        libraries = [line for line in lines if line.startswith("library ")]
        check(any("libpsygraphics.so" in line for line in libraries), "Single Player loads the graphics library", lines)
        check(not any("libbraintumbler.so" in line for line in libraries), "Single Player leaves multiplayer out", lines)
        check(any(line.startswith("setting PSY_TWEAKS=") and "fix" in line for line in lines),
              "Single Player has the bug fixes on", lines)

        check("save written" in lines, "Single Player can save", lines)

        # A leftover level, with empty files in place of converted ones
        packs = game / "WorkResource" / "PCLevelPackFiles"
        packs.mkdir(parents=True)
        for name in ("common.ppf", "ACTIONLAND.ppf", "ACTIONLAND.apf"):
            (packs / name).write_bytes(b"x")
        (packs / "brain-tumbler-cut-content.txt").write_bytes(SOURCE.with_name("cut-content.txt").read_text().encode())
        lines = play(game, env, "tab 7", "Play Level")
        check(any(line.startswith("setting PSY_TWEAKS=cut_level_actionland,") for line in lines), "Play Level starts the level", lines)
        check("save kept out" in lines, "A leftover level can't save", lines)

        lines = play(game, env, "bt-card-multi")
        libraries = [line for line in lines if line.startswith("library ")]
        check(any("libbraintumbler.so" in line for line in libraries), "Multiplayer loads the mod", lines)
        check(any("libpsygraphics.so" in line for line in libraries), "Multiplayer loads the graphics library", lines)
        check("setting BRAIN_TUMBLER_FIX_KNOWN_BUGS=1" in lines, "Multiplayer has the bug fixes on", lines)
        check(not any(line.startswith("setting PSY_TWEAKS=") for line in lines),
              "Multiplayer leaves the rules to the host", lines)
        check((game / "brain-tumbler.ini").is_file(), "Multiplayer writes its settings", lines)
        check(not any(line.startswith("setting BRAIN_TUMBLER_HOST_FILE=") for line in lines),
              "Multiplayer opens the menu without hosting", lines)

        lines = play(game, env, "Host a Game", "Start Hosting")
        check(any("libbraintumbler.so" in line for line in lines), "Start Hosting loads the mod", lines)
        setups = [Path(line.split("=", 1)[1]) for line in lines if line.startswith("setting BRAIN_TUMBLER_HOST_FILE=")]
        check(len(setups) == 1 and json.loads(setups[0].read_text(encoding="utf-8"))["format"] == "brain-tumbler-hosting",
              "Start Hosting gives the game its setup", lines)

        lines = play(game, env, "bt-card-single")
        check(not any("libbraintumbler.so" in line for line in lines), "Single Player works after Multiplayer", lines)
        check(not any("cut_level" in line for line in lines), "Single Player goes back to the story", lines)
        configs = list(home.rglob("config.json"))
        check(bool(configs) and all(json.loads(p.read_text(encoding="utf-8")) for p in configs),
              "The settings are saved", [str(p) for p in configs])


if __name__ == "__main__":
    main()
