"""The Cut Content tab: convert leftover levels from the player's own disc image, and play them."""
from __future__ import annotations

import threading
from collections.abc import Callable
from pathlib import Path
from typing import Any

import gi

gi.require_version("Gtk", "4.0")
gi.require_version("Adw", "1")
from gi.repository import Adw, Gio, GLib, Gtk  # noqa: E402

from ..core import cut_content  # noqa: E402
from .rows import make_combo_row  # noqa: E402

DISC_HELP = "An .iso file of your own US copy. It's only read, never changed."


class CutContentPage(Adw.PreferencesPage):
    def __init__(self, *, game_dir: Callable[[], str], game_running: Callable[[], bool],
                 play: Callable[[str], None], notify: Callable[[str], None]) -> None:
        super().__init__()
        self._game_dir = game_dir
        self._game_running = game_running
        self.changing_files = False
        self._play = play
        self._notify = notify
        self._levels: list[cut_content.CutLevel] = []
        self._busy = False

        group = Adw.PreferencesGroup(
            title="Levels From the PS2 Disc",
            description="The PS2 disc still has 11 test levels and early maps that the PC game doesn't. They're unfinished. "
                        "Nothing is saved while you play one, so your story stays as it is.",
        )
        self.disc_row, self.choose_button = self._button_row("PS2 Disc Image", DISC_HELP, "Choose…", self._choose)
        self.level_row = make_combo_row("Level", [], "")
        self.level_row.connect("notify::selected", lambda *_: self._show_about())
        self.play_row, self.play_button = self._button_row(
            "Play Level", "Starts single player in this level, with your gameplay options.", "Play Level", self._play_picked)
        self.play_button.add_css_class("suggested-action")
        self.remove_row, self.remove_button = self._button_row(
            "Remove Levels", "Takes the converted levels out of the game folder.", "Remove", self._remove)
        for row in (self.disc_row, self.level_row, self.play_row, self.remove_row):
            group.add(row)
        self.add(group)
        self._show([])

    @staticmethod
    def _button_row(title: str, subtitle: str, label: str, run: Callable[[], None]) -> tuple[Adw.ActionRow, Gtk.Button]:
        row = Adw.ActionRow(title=title, subtitle=subtitle, subtitle_lines=0)
        button = Gtk.Button(label=label, valign=Gtk.Align.CENTER)
        button.connect("clicked", lambda *_: run())
        row.add_suffix(button)
        return row, button

    def reload(self) -> None:
        """Shows the levels that are in the game folder now."""
        if not self._busy:
            self._work(lambda: None, quiet=True)

    def _show(self, levels: list[cut_content.CutLevel]) -> None:
        if levels != self._levels or not levels:
            self._levels = levels
            self.level_row.set_model(Gtk.StringList.new([level.title for level in levels]))
        for row in (self.level_row, self.play_row, self.remove_row):
            row.set_visible(bool(levels))
        self._show_about()

    def _picked(self) -> cut_content.CutLevel | None:
        index = self.level_row.get_selected()
        return self._levels[index] if index < len(self._levels) else None

    def _show_about(self) -> None:
        level = self._picked()
        self.level_row.set_subtitle(GLib.markup_escape_text(level.about) if level else "")

    def _play_picked(self) -> None:
        level = self._picked()
        if level:
            self._play(level.name)

    def _choose(self) -> None:
        images = Gtk.FileFilter(name="Disc images (.iso)")
        images.add_suffix("iso")
        filters = Gio.ListStore.new(Gtk.FileFilter)
        filters.append(images)

        def opened(dialog: Gtk.FileDialog, result: Gio.AsyncResult) -> None:
            try:
                file = dialog.open_finish(result)
            except GLib.Error:
                return  # closed without choosing
            if file.get_path():
                self.convert(Path(file.get_path()))

        Gtk.FileDialog(title="Choose Your PS2 Disc Image", filters=filters).open(self.get_root(), None, opened)

    def convert(self, image: Path) -> None:
        def show(text: str) -> bool:
            self.disc_row.set_subtitle(GLib.markup_escape_text(text))
            return False

        game = self._game_dir()
        self.disc_row.set_subtitle("Reading the disc image…")
        self._work(lambda: cut_content.add(image, game, lambda text: GLib.idle_add(show, text)), done="The levels are ready to play.")

    def _remove(self) -> None:
        game = self._game_dir()
        self._work(lambda: cut_content.remove(game), done="The levels are out of the game folder.")

    def _work(self, task: Callable[[], None], done: str = "", quiet: bool = False) -> None:
        """Runs a task beside the window, then shows the levels that are there."""
        game = self._game_dir()
        if self._busy:
            return
        if not quiet and (self._game_running() or cut_content.game_running()):
            self.disc_row.set_subtitle(DISC_HELP)
            self._notify("Close Psychonauts first.")
            return
        self.changing_files = not quiet
        self._busy = True
        for button in (self.choose_button, self.play_button, self.remove_button):
            button.set_sensitive(False)

        def finish(levels: list[Any], error: str) -> bool:
            self.changing_files = False
            self._busy = False
            for button in (self.choose_button, self.play_button, self.remove_button):
                button.set_sensitive(True)
            self.disc_row.set_subtitle(DISC_HELP)
            self._show(levels)
            if error and not quiet:
                dialog = Adw.AlertDialog(heading="Cut Content", body=error)
                dialog.add_response("ok", "OK")
                dialog.present(self)
            elif done:
                self._notify(done)
            return False

        def worker() -> None:
            levels: list[cut_content.CutLevel] = []
            error = ""
            try:
                task()
            except cut_content.CutContentError as exc:
                error = str(exc)
            try:
                levels = cut_content.levels(game)
            except cut_content.CutContentError as exc:
                error = error or str(exc)
            GLib.idle_add(finish, levels, error)

        threading.Thread(target=worker, daemon=True).start()
