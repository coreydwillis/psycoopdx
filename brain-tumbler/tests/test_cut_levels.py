"""The converter for leftover levels, with a made-up disc image and game. No game files are involved.

Set CUT_LEVELS to test a built program. Otherwise this compiles one, on Linux and macOS.
"""
from __future__ import annotations

import os
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from brain_tumbler.core import cut_content

ROOT = Path(__file__).resolve().parents[1]
SECTOR = 2048
LEVELS = {  # as in cut-levels.cpp: where it is on the disc, and the PC level it borrows from
    "ACTIONLAND": ("levels/actionland", "ASUP"), "ACTIONLAND_NIGHT": ("levels/actionland_night", "ASUP"),
    "CMBT": ("levels/cmbt", "CABU"), "ASLC": ("levels/aslc", "CABU"), "LOAR": ("levels/loar", "LOMA"),
    "NILA": ("levels/ni_nightmares/nila", "NIMP"), "DEDM": ("levels/dedm", "CABU"), "DETE": ("levels/dete", "CABU"),
    "TEST_CUBEGRAVITY": ("levels/test_cubegravity", "CABU"), "TEST_BEVELEDCUBE": ("levels/test_beveledcube", "CABU"),
    "MMTEST": ("levels/mmtest", "CABU"),
}
SCRIPTS = {"ASUP": ["global.props.ScriptSpawner", "as.ASUP"], "ASCO": ["gen_proploader"], "BBA2": ["gen_GravityVolume"],
           "CABU": ["ca.CABU"], "common": ["dummy", "GEN_dartstart"]}


def u32(*values: int) -> bytes:
    return struct.pack(f"<{len(values)}I", *values)


def text(value: str) -> bytes:
    return u32(len(value) + 1) + value.encode() + b"\0"


def name_hash(path: str) -> int:
    h = 0
    for c in path.encode():
        h = (h + c) & 0xFFFFFFFF
        h = (h + (h << 10)) & 0xFFFFFFFF
        h ^= h >> 6
    h = (h + (h << 3)) & 0xFFFFFFFF
    h ^= h >> 11
    return (h + (h << 15)) & 0xFFFFFFFF


def unpack(slot: int, width: int, rows: list[tuple[float, ...]]) -> bytes:
    """A graphics packet that fills one slot with floats."""
    op = 0x60 | (width - 1) << 2
    return u32(op << 24 | len(rows) << 16 | slot) + b"".join(struct.pack(f"<{width}f", *row) for row in rows)


def part() -> bytes:
    """One triangle with a texture. Its points are 10 apart, and its normals point up."""
    packets = (unpack(0, 4, [(0, 0, 0, 0)])
               + unpack(2, 3, [(100, 100, 100), (110, 100, 100), (100, 100, 110)])
               + unpack(3, 3, [(65537, 65538, 65537)] * 3)
               + unpack(4, 4, [(32769, 32768, 32768, 32769)] * 3)
               + unpack(5, 2, [(2056, 2056), (2058, 2056), (2056, 2057)]))
    return (bytes(24) + u32(0, 0x40) + bytes(5) + b"\0" + bytes(16) + u32(1) + bytes(4) + bytes(4)
            + u32(0xFFFFFFFF) + bytes(12) + bytes(16)
            + bytes(12) + u32(1, 0) + bytes(16) + struct.pack("<f", 100) + u32(len(packets)) + packets)


def model(texture: str, objects: list[tuple[str, str]]) -> bytes:
    mesh = text("mesh") + bytes(60) + u32(0) + u32(0) + u32(0) + u32(0) + u32(1) + part() + u32(0) + u32(0) + u32(0)
    scene = b"".join(text("object") + text(kind) + (u32(1) + text(settings) if settings else u32(0)) + bytes(48)
                     for kind, settings in objects)
    domain = (text("domain") + bytes(24) + b"HSEM" + u32(1) + mesh + b"TADE" + u32(0)
              + b"PRCS" + u32(len(objects)) + scene + b"FRTR" + u32(0) + u32(0))
    return b"CYSP" + u32(0x13F, 0, 1) + text(texture) + bytes(2) + domain


def texture() -> bytes:
    palette = b"".join(bytes((i, 0, 0, 128)) for i in range(256))
    return b"PS2\x13" + u32(4, 2, 24) + bytes(range(8)) + palette


def disc(files: dict[str, bytes], serial: str = "SLUS_211.20") -> bytes:
    """An ISO image whose RESOURCE.PAK holds the files under the hashes of their names."""
    start = 12 + 12 * len(files)
    table, data = b"", b""
    for name, content in files.items():
        table += u32(name_hash("workps2/" + name), (start + len(data)) // 4, len(content))
        data += content + bytes(-len(content) % 4)
    pak = u32(0xFEFE0003, len(files), 0) + table + data
    folder = b""
    for name, sector, size in ((serial + ";1", 19, 4), ("RESOURCE.PAK;1", 20, len(pak))):
        record = bytearray(33 + len(name) + (len(name) + 1) % 2)
        record[0], record[32] = len(record), len(name)
        record[2:6], record[10:14] = u32(sector), u32(size)
        record[33:33 + len(name)] = name.encode()
        folder += record
    volume = bytearray(SECTOR)
    volume[1:6] = b"CD001"
    volume[158:162], volume[166:170] = u32(18), u32(SECTOR)
    return (bytes(16 * SECTOR) + volume + bytes(SECTOR) + folder.ljust(SECTOR, b"\0") + b"ELF!".ljust(SECTOR, b"\0") + pak)


def pack(scripts: list[str]) -> bytes:
    """A PC level pack with only scripts and an empty scene."""
    entries = b"".join(struct.pack("<H", len(s) + 1) + s.encode() + b"\0" + u32(4) + b"code" for s in scripts)
    return (b"PPAK" + bytes(4) + struct.pack("<H", 0) + b"MPAK" + struct.pack("<H", 0) + u32(0x0001FCFC)
            + struct.pack("<H", len(scripts)) + entries + struct.pack("<H", 0) + b"SCENE")


class TestLaunchGuards(unittest.TestCase):
    def test_external_game(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            proc = Path(folder)
            (proc / "12").mkdir()
            comm = proc / "12" / "comm"
            comm.write_bytes(b"Steam\n")
            self.assertFalse(cut_content.game_running(proc))
            for name in (b"Psychonauts\n", b"Psychonauts.exe\n"):
                comm.write_bytes(name)
                self.assertTrue(cut_content.game_running(proc))

    def test_missing_windows_proxy_stops_launch(self) -> None:
        from brain_tumbler.core import settings
        with tempfile.TemporaryDirectory() as folder, patch.object(settings, "current_os", return_value="windows"), \
                patch.object(settings, "load_launcher_config", return_value={}), patch.object(settings, "apply_profile_fixes"), \
                patch.object(settings, "sync_windows_d3d9_proxy", return_value=False) as proxy, patch("subprocess.Popen") as start:
            game = Path(folder)
            (game / "Psychonauts.exe").touch()
            with self.assertRaisesRegex(RuntimeError, "graphics library"):
                settings.launch_psychonauts(game, cut_level="loar")
            start.assert_not_called()
            self.assertNotIn("cut_level_", proxy.call_args.args[2])


class TestCutLevels(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.folder.cleanup)
        built = os.environ.get("CUT_LEVELS")
        if built:
            cls.tool = Path(built).resolve()
            return
        if os.name == "nt":
            raise unittest.SkipTest("Set CUT_LEVELS to the program that build.ps1 makes")
        compiler = shutil.which("c++") or shutil.which("g++") or shutil.which("clang++")
        if not compiler:
            raise unittest.SkipTest("There's no C++ compiler. Set CUT_LEVELS to the built program")
        cls.tool = Path(cls.folder.name) / "cut-levels"
        subprocess.run([compiler, "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                        "-fno-sanitize-recover", "-o", str(cls.tool), str(ROOT / "native/levels/cut-levels.cpp")], check=True)

    def setUp(self) -> None:
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.folder = Path(temporary.name)
        self.game = self.folder / "Jeu Café"
        self.packs = self.game / "WorkResource" / "PCLevelPackFiles"
        self.packs.mkdir(parents=True)
        for name in ("ASUP", "CABU", "LOMA", "NIMP", "ASCO", "BBA2", "common"):
            (self.packs / f"{name}.ppf").write_bytes(pack(SCRIPTS.get(name, [])))
            (self.packs / f"{name}.apf").write_bytes(f"sounds of {name}".encode())
        objects = [("GEN_dartstart", ""), ("gone", "self.mesh = 'Props/box.plb'"), ("gen_telepad", "")]
        self.files = {f"{path}.pl2": model("C:\\WorkResource\\textures\\wall.tga", objects) for path, _ in LEVELS.values()}
        self.files |= {"textures/wall.ps2": texture(), "props/box.pl2": model("textures/box.tga", []), "textures/box.ps2": texture()}
        self.image = self.folder / "disc é.iso"
        self.image.write_bytes(disc(self.files))
        self.before = self.contents()
        tool = patch.object(cut_content, "find_tool", return_value=self.tool)
        tool.start()
        self.addCleanup(tool.stop)

    def contents(self) -> dict[str, bytes]:
        return {f.name: f.read_bytes() for f in self.packs.iterdir()}

    def fails(self, wanted: str, image: Path | None = None) -> None:
        with self.assertRaisesRegex(cut_content.CutContentError, wanted):
            cut_content.add(image or self.image, self.game, lambda text: None)
        self.assertEqual(self.contents(), self.before)

    def test_converts_and_removes(self) -> None:
        self.assertEqual(cut_content.levels(self.game), [])
        steps: list[str] = []
        for _ in range(2):  # the second time replaces them
            cut_content.add(self.image, self.game, steps.append)
        self.assertEqual(steps[0], "Converting 1 of 11: ActionLand")
        self.assertEqual(len(steps), 22)
        levels = cut_content.levels(self.game)
        self.assertEqual({level.name for level in levels}, {name.lower() for name in LEVELS})
        arena = next(level for level in levels if level.name == "loar")
        self.assertIn("may crash", arena.about.lower())
        after = self.contents()
        for name, (_, base) in LEVELS.items():
            self.assertEqual(after[f"{name}.apf"], self.before[f"{base}.apf"])
        for name, data in self.before.items():
            self.assertEqual(after[name], data)
        cut_content.remove(self.game)
        self.assertEqual(self.contents(), self.before)
        cut_content.remove(self.game)  # nothing left to do

    def test_pack(self) -> None:
        cut_content.add(self.image, self.game, lambda text: None)
        data = (self.packs / "ACTIONLAND.ppf").read_bytes()
        self.assertEqual(data[:4], b"PPAK")
        for name in (b"textures\\wall.dds\0", b"textures\\box.dds\0", b"props\\box.plb\0", b"global.props.ScriptSpawner\0",
                     b"ac.ACTIONLAND\0", b"gen_telepad\0", b"function ACTIONLAND(Ob)"):
            self.assertIn(name, data)
        self.assertNotIn(b"as.ASUP\0", data)
        scene = data[data.rindex(b"CYSP"):]
        self.assertIn(text("GEN_dartstart"), scene)
        self.assertIn(text("dummy"), scene)
        self.assertNotIn(text("gone"), scene)
        # The triangle: 3 points around (0, 0, 0), normals up, colours, one set of texture coordinates, and the order
        up = u32(1023 << 11)
        points = b"".join(struct.pack("<3f", *p) + up for p in ((0, 0, 0), (10, 0, 0), (0, 0, 10)))
        colours = u32(1) + bytes((0, 0, 255, 255)) * 3
        coordinates = u32(1) + struct.pack("<f6h", 2, 0, 0, 32767, 0, 0, 16384)
        self.assertIn(u32(3) + points + colours + coordinates + u32(0, 1, 0) + struct.pack("<3H", 0, 1, 2), scene)
        # The texture: 4 x 2 with 3 sizes, blue first
        self.assertIn(u32(4, 2, 3, 0, 0, 0, 0) + bytes((0, 0, 0, 255, 0, 0, 1, 255, 0, 0, 2, 255)), data)

    def test_keeps_other_files(self) -> None:
        (self.packs / "cmbt.PPF").write_bytes(b"someone's mod")
        self.before = self.contents()
        self.fails("already in the game folder")

    def test_list_cannot_remove_game_files(self) -> None:
        listed = "CABU.ppf\n../../save\ncommon.apf\n"
        (self.packs / "brain-tumbler-cut-content.txt").write_text(listed)
        cut_content.remove(self.game)
        self.assertEqual(self.contents(), self.before)

    def test_manifest_name_alone_cannot_claim_a_mod(self) -> None:
        mod = self.packs / "ACTIONLAND.ppf"
        mod.write_bytes(b"another mod")
        (self.packs / "brain-tumbler-cut-content.txt").write_text("Brain Tumbler cut content v1\nACTIONLAND.ppf\n")
        self.before = self.contents()
        self.fails("already in the game folder")
        cut_content.remove(self.game)
        self.assertEqual(mod.read_bytes(), b"another mod")

    def test_replaced_pack_survives_refresh_and_removal(self) -> None:
        cut_content.add(self.image, self.game, lambda text: None)
        mod = self.packs / "ACTIONLAND.apf"
        mod.write_bytes(b"changed sounds")
        self.before = self.contents()
        self.assertNotIn("actionland", [level.name for level in cut_content.levels(self.game)])
        self.fails("already in the game folder")
        cut_content.remove(self.game)
        self.assertEqual(mod.read_bytes(), b"changed sounds")
        self.assertFalse((self.packs / "ACTIONLAND.ppf").exists())

    def test_bad_discs(self) -> None:
        bad = self.folder / "bad.iso"
        self.fails("can't be opened", self.folder / "missing.iso")
        for content, wanted in ((b"", "isn't a disc image"), (bytes(40 * SECTOR), "isn't a disc image"),
                                (disc(self.files, "SLES_538.31"), "isn't a supported disc"),
                                (self.image.read_bytes()[:-9000], "")):
            bad.write_bytes(content)
            self.fails(wanted, bad)
        broken = dict(self.files)
        level = broken["levels/mmtest.pl2"]
        for damaged in (level[:-40], level[:200], b"", level.replace(b"HSEM", b"HSEX"), level[:12] + u32(0xFFFFFFFF) + level[16:]):
            broken["levels/mmtest.pl2"] = damaged
            bad.write_bytes(disc(broken))
            self.fails("Collision Test couldn't be converted", bad)

    def test_damaged_bytes(self) -> None:
        """Whatever is wrong with a level, the program says so or converts it. It never crashes."""
        good = self.files["levels/actionland.pl2"]
        bad = self.folder / "bad.iso"
        for at in range(0, len(good), 23):
            for value in (0xFF, 0x7F):
                level = bytearray(good)
                level[at] = value
                bad.write_bytes(disc(self.files | {"levels/actionland.pl2": bytes(level)}))
                with self.subTest(at=at, value=value):
                    done = subprocess.run([str(self.tool), "add", str(bad), str(self.game)], capture_output=True, timeout=60)
                    self.assertIn(done.returncode, (0, 1), done.stderr)

    def test_failed_repeat_keeps_levels(self) -> None:
        cut_content.add(self.image, self.game, lambda text: None)
        self.before = self.contents()
        bad = self.folder / "bad.iso"
        bad.write_bytes(disc(self.files | {"levels/mmtest.pl2": b""}))
        self.fails("Collision Test couldn't be converted", bad)
        self.assertEqual(len(cut_content.levels(self.game)), 11)

    def test_mac_folders(self) -> None:
        for place in ("Contents/Resources", "Contents"):
            moved = self.folder / place / "WorkResource"
            moved.parent.mkdir(parents=True, exist_ok=True)
            shutil.copytree(self.packs.parent, moved)
            cut_content.add(self.image, self.folder, lambda text: None)
            self.assertTrue((moved / "PCLevelPackFiles" / "ACTIONLAND.ppf").exists(), place)

    def test_start_fixture_and_interrupted_refresh(self) -> None:
        manifest = self.packs / "brain-tumbler-cut-content.txt"
        fixture = (ROOT / "tests/native/cut-content.txt").read_text().encode()
        manifest.write_bytes(fixture)
        for name in ("ACTIONLAND.ppf", "ACTIONLAND.apf"):
            (self.packs / name).write_bytes(b"x")
        self.assertEqual([level.name for level in cut_content.levels(self.game)], ["actionland"])
        cut_content.add(self.image, self.game, lambda text: None)
        # During publication the manifest contains both generations. Simulate a stop
        # after one pack was replaced but the other still contains its original bytes.
        manifest.write_bytes(manifest.read_bytes() + fixture.split(b"\n", 1)[1])
        (self.packs / "ACTIONLAND.apf").write_bytes(b"x")
        self.assertEqual(len(cut_content.levels(self.game)), 11)
        cut_content.remove(self.game)
        self.assertEqual(self.contents(), self.before)

    def test_no_game(self) -> None:
        with self.assertRaisesRegex(cut_content.CutContentError, "level files weren't found"):
            cut_content.levels(self.folder)


if __name__ == "__main__":
    unittest.main()
