"""Hosting setups: every setting for hosting a multiplayer game, in one JSON file.

The game's Host menu keeps the last one in hosting.json, and the launcher's Hosting tab reads and writes the
same file. Exported ones use the same format (docs/hosting-setups.md). hosting-options.json lists the modes, worlds and rules.
It's made from the game's own rules, so the launcher has no list of its own.
"""
from __future__ import annotations

import json
import os
from pathlib import Path
from typing import Any

FORMAT = "brain-tumbler-hosting"
VERSION = 1
MAX_FILE = 64 * 1024
OPTIONS: dict[str, list[dict[str, Any]]] = json.loads(
    Path(__file__).with_name("hosting-options.json").read_text(encoding="utf-8")
)
RULES = {rule["key"]: rule for rule in OPTIONS["rules"]}
WHO_CAN_JOIN = (("anyone", "Anyone Online"), ("friends", "Friends I Invite"), ("network", "My Network Only"))


class HostingError(ValueError):
    """Why a file can't be used."""


def hosting_path() -> Path:
    """The setup the game and the launcher share (src/core/menu_settings.h)."""
    xdg = os.environ.get("XDG_CONFIG_HOME", "")
    return (Path(xdg) if xdg else Path.home() / ".config") / "brain-tumbler-multiplayer" / "hosting.json"


def normal(rule: dict[str, Any], mode: str) -> Any:
    return rule.get("normal_in_freeroam", rule["normal"]) if mode == "freeroam" else rule["normal"]


def normal_rules(mode: str) -> dict[str, Any]:
    return {key: normal(rule, mode) for key, rule in RULES.items()}


def defaults() -> dict[str, Any]:
    return {
        "game_mode": "freeroam",
        "start_level": "CAMA",
        "story_cutscenes": True,
        "room_name": "",
        "who_can_join": "anyone",
        "room_code": "",
        "invites_include_password": False,
        "port": 27777,
        "rules": normal_rules("freeroam"),
    }


def applies(rule: dict[str, Any], mode: str) -> bool:
    return mode in rule.get("modes", (mode,))


def picks_world(setup: dict[str, Any]) -> bool:
    """The story starts at camp unless all areas are unlocked, and Boss Rush picks its own."""
    if setup["game_mode"] == "coop":
        return bool(setup["rules"]["free_roam_override"])
    return setup["game_mode"] != "boss_rush"


def set_mode(setup: dict[str, Any], mode: str) -> None:
    """Changes the mode. Rules nobody touched move to what's normal in the new one."""
    old = setup["game_mode"]
    for key, rule in RULES.items():
        if setup["rules"][key] == normal(rule, old):
            setup["rules"][key] = normal(rule, mode)
    setup["game_mode"] = mode


def _is_number(value: Any) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def valid_rule(rule: dict[str, Any], value: Any) -> bool:
    if rule["type"] == "switch":
        return isinstance(value, bool)
    if rule["type"] == "text":
        return isinstance(value, str) and any(value == choice for choice, _ in rule["choices"])
    return _is_number(value) and rule["min"] <= value <= rule["max"] and not (rule.get("whole") and value != int(value))


def valid_room_code(value: Any) -> bool:
    """Empty makes a new one each time."""
    if value == "":
        return True
    return isinstance(value, str) and 4 <= len(value) <= 32 and all(c.isascii() and (c.isalnum() or c in "-_") for c in value)


def _valid_mode(value: Any) -> bool:
    if not isinstance(value, str):
        return False
    if value.startswith("mod_"):  # from a Lua mod, which only the game knows about
        return len(value) <= 48 and all(c in "abcdefghijklmnopqrstuvwxyz0123456789_-" for c in value)
    return any(value == mode["id"] for mode in OPTIONS["modes"])


_FIELDS = {
    "game_mode": _valid_mode,
    "start_level": lambda v: any(v == world["id"] for world in OPTIONS["worlds"]),
    "story_cutscenes": lambda v: isinstance(v, bool),
    "room_name": lambda v: isinstance(v, str) and len(v.encode("utf-8", "replace")) <= 48 and v.isprintable()
    and not any(c in v for c in "=#;[]"),  # the game keeps names in an ini file
    "who_can_join": lambda v: any(v == who for who, _ in WHO_CAN_JOIN),
    "room_code": valid_room_code,
    "password": lambda v: isinstance(v, str) and len(v.encode("utf-8", "replace")) <= 64 and v.isprintable(),
    "invites_include_password": lambda v: isinstance(v, bool),
    "port": lambda v: _is_number(v) and 1024 <= v <= 65535 and v == int(v),
}


def valid_field(key: str, value: Any) -> bool:
    return key in _FIELDS and bool(_FIELDS[key](value))


def parse(text: str, current: dict[str, Any] | None = None) -> tuple[dict[str, Any], list[str]]:
    """The setup in `text`, and the settings that were left out because they aren't real or can't have that value.

    A rule the file doesn't have is normal, and anything else it doesn't have stays as in `current`.
    The setup has a "password" only when the file does. Raises HostingError when none of it can be used.
    """
    try:
        data = json.loads(text, parse_constant=lambda _: None)
    except (ValueError, RecursionError):
        raise HostingError("The file isn't JSON.") from None
    if not isinstance(data, dict) or data.get("format") != FORMAT:
        raise HostingError("The file isn't a hosting setup.")
    version = data.get("version")
    if not _is_number(version) or version < 1:
        raise HostingError("The hosting setup has no version.")
    if version > VERSION:
        raise HostingError("The hosting setup is from a newer version. Update Brain Tumbler to use it.")

    setup = dict(current or defaults())
    skipped = []
    for key, value in data.items():
        if key in ("format", "version", "rules"):
            continue
        if valid_field(key, value):
            setup[key] = int(value) if key == "port" else value
        else:
            skipped.append(key)
    setup["rules"] = normal_rules(setup["game_mode"])
    rules = data.get("rules", {})
    if not isinstance(rules, dict):
        skipped.append("rules")
        rules = {}
    for key, value in rules.items():
        if key in RULES and valid_rule(RULES[key], value):
            setup["rules"][key] = int(value) if RULES[key].get("whole") else value
        else:
            skipped.append(key)
    return setup, ["".join(c if c.isprintable() else "?" for c in key)[:48] for key in skipped]


def read(path: Path, current: dict[str, Any] | None = None) -> tuple[dict[str, Any], list[str]]:
    try:
        with open(path, "rb") as file:
            raw = file.read(MAX_FILE + 1)
    except OSError as exc:
        raise HostingError(f"Couldn't open the file: {exc.strerror}") from None
    if len(raw) > MAX_FILE:
        raise HostingError("The file is too big to be a hosting setup.")
    try:
        return parse(raw.decode("utf-8-sig"), current)
    except UnicodeDecodeError:
        raise HostingError("The file isn't JSON.") from None


def _fields(setup: dict[str, Any], with_room_code: bool = True) -> dict[str, Any]:
    out: dict[str, Any] = {"format": FORMAT, "version": VERSION}
    for key in defaults():
        if key != "rules" and (key != "room_code" or with_room_code):
            out[key] = setup[key]
    out["rules"] = {key: setup["rules"][key] for key in RULES}
    return out


def to_text(fields: dict[str, Any]) -> str:
    return json.dumps(fields, indent=2, ensure_ascii=False) + "\n"


def export_text(setup: dict[str, Any], password: str = "", *, with_room_code: bool = True) -> str:
    """For a file the player chose. It has the password only when they asked for that."""
    fields = _fields(setup, with_room_code)
    if password:
        fields["password"] = password
    return to_text(fields)


def load() -> dict[str, Any]:
    """The setup used last, in the game or here."""
    try:
        setup, _ = read(hosting_path())
    except HostingError:
        return defaults()
    setup.pop("password", None)
    return setup


def save(setup: dict[str, Any]) -> None:
    """Never with the password, which isn't kept anywhere."""
    path = hosting_path()
    path.parent.mkdir(parents=True, exist_ok=True)
    temp = path.with_name(path.name + ".tmp")
    temp.write_text(to_text(_fields(setup)), encoding="utf-8")
    temp.replace(path)
