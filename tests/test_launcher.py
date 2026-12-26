"""Tests of launcher.py and fetch.py that need no ROM and no network: python3 tests/test_launcher.py"""
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import fetch  # noqa: E402
import launcher  # noqa: E402


def make_rom(code: bytes = b"IREO", names: tuple = (b"a", b"0", b"top.bin"), end: int = None) -> bytes:
    """A ROM of two files: names[0]/names[1] holding b"inner", and names[2] holding b"outer!"."""
    root = (bytes([len(names[2])]) + names[2] + bytes([0x80 | len(names[0])]) + names[0] + struct.pack("<H", 0xF001) +
            b"\0")
    inner = bytes([len(names[1])]) + names[1] + b"\0"
    table = struct.pack("<IHH", 16, 0, 2) + struct.pack("<IHH", 16 + len(root), 1, 0xF000) + root + inner
    places_at = 0x200 + len(table)
    data_at = places_at + 16
    header = bytearray(0x200)
    header[0xC:0x10] = code
    struct.pack_into("<4I", header, 0x40, 0x200, len(table), places_at, 16)
    places = struct.pack("<4I", data_at, data_at + 6, data_at + 6, end or data_at + 11)
    return bytes(header) + table + places + b"outer!inner"


class Rom(unittest.TestCase):
    def setUp(self):
        self.directory = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.directory)

    def extract(self, data: bytes) -> Path:
        rom = self.directory / "game.nds"
        rom.write_bytes(data)
        output = self.directory / "files"
        launcher.extract(rom, output)
        return output

    def test_files_come_out(self):
        output = self.extract(make_rom())
        self.assertEqual((output / "a" / "0").read_bytes(), b"inner")
        self.assertEqual((output / "top.bin").read_bytes(), b"outer!")

    def test_other_games_are_refused_by_name(self):
        for code, words in {b"IRDO": "White 2", b"IRBO": "first Black", b"CPUE": "CPUE"}.items():
            with self.assertRaisesRegex(launcher.LauncherError, words):
                self.extract(make_rom(code))

    def test_what_is_no_rom_is_refused(self):
        for data in (b"", b"PK\3\4" + bytes(1000), make_rom()[:0x210]):
            with self.assertRaises(launcher.LauncherError):
                self.extract(data)

    def test_damage_leaves_the_last_install_alone(self):
        output = self.extract(make_rom())
        for damaged in (make_rom(end=1 << 30), make_rom(names=(b"..", b"0", b"top.bin")),
                        make_rom(names=(b"a", b"x/../y", b"top.bin"))):
            with self.assertRaisesRegex(launcher.LauncherError, "damaged"):
                self.extract(damaged)
        self.assertEqual((output / "a" / "0").read_bytes(), b"inner")


class Edits(unittest.TestCase):
    def test_commands(self):
        text = b"1\n2\n3\n4\n5\n"
        self.assertEqual(launcher.apply_ed(text, b"5a\nend\n.\n3,4d\n2c\ntwo\n\n2b\n.\n0a\ntop\n.\nw\nq\n"),
                         b"top\n1\ntwo\n\n2b\n5\nend\n")

    def test_windows_line_ends_in_the_script(self):
        self.assertEqual(launcher.apply_ed(b"1\n2\n", b"1a\r\nx\r\n.\r\nw\r\nq\r\n"), b"1\nx\n2\n")

    def test_unknown_commands_and_lines_are_refused(self):
        for script in (b"1,2s/a/b/\n", b"9d\n"):
            with self.assertRaises(ValueError):
                launcher.apply_ed(b"1\n2\n", script)


class Port(unittest.TestCase):
    """A small port laid over a small decompilation, then changed and laid again."""

    def setUp(self):
        root = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, root)
        self.app = root / "app"
        self.write(self.app / "made/build.json", json.dumps({
            "zig": "0", "native_include": ["gfl", "one.h"], "groups": [],
            "decompilation": {"url": "u", "commit": "1"}, "libntr": {"url": "l", "commit": "2"}}))
        self.write(self.app / "made/include/shim.h", "shim\n")
        self.write(self.app / "pc/main.c", "main\n")
        self.write(self.app / "pc/sub/x.h", "x\n")
        self.write(self.app / "patches/src/a.c.ed", "1a\nnew\n.\nw\nq\n")
        self.write(self.app / "made/libntr/snd.c.ed", "1d\n")
        places = {"HOME": root, "SOURCE": root / "source", "ORIGINALS": root / "originals", "LIBNTR": root / "libntr",
                  "APP": self.app}
        self.fetched = []
        for target, name, value in [(launcher, *item) for item in places.items()] + [
                (launcher.fetch, "checkout", self.checkout)]:
            patch = mock.patch.object(target, name, value)
            patch.start()
            self.addCleanup(patch.stop)

    def checkout(self, url, commit, wanted, folder, log):
        self.fetched.append(url)
        for name, text in {"src/a.c": "1\n2\n", "src/b.c": "b\n", "include/gfl/g.h": "g\n",
                           "include/one.h": "one\n"}.items() if url == "u" else [("snd.c", "s\nt\n")]:
            self.write(folder / name, text)

    @staticmethod
    def write(path: Path, text: str):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, newline="\n")

    def lay(self) -> dict:
        launcher.fetch_sources(lambda line: None)
        launcher.lay_port()
        return {name: data.decode() for name, data in launcher.files_under(launcher.SOURCE).items()
                if name != ".fetched"}

    def test_lay_and_update(self):
        theirs = {"include/gfl/g.h": "g\n", "include/one.h": "one\n"}
        self.assertEqual(self.lay(), {**theirs, "src/a.c": "1\nnew\n2\n", "src/b.c": "b\n", "pc/main.c": "main\n",
                                      "pc/sub/x.h": "x\n"})
        self.assertEqual((launcher.LIBNTR / "snd.c").read_text(), "t\n")
        self.assertEqual((launcher.HOME / "native-include/gfl/g.h").read_text(), "g\n")
        self.assertEqual((launcher.HOME / "native-include/one.h").read_text(), "one\n")
        self.assertEqual((launcher.HOME / "include/shim.h").read_text(), "shim\n")
        version = launcher.app_version()

        # The port drops a file and an edit, and edits another file
        (self.app / "pc/sub/x.h").unlink()
        shutil.rmtree(self.app / "patches")
        self.write(self.app / "patches/src/b.c.ed", "1c\nB\n.\nw\nq\n")
        self.assertNotEqual(launcher.app_version(), version)
        self.assertEqual(self.lay(), {**theirs, "src/a.c": "1\n2\n", "src/b.c": "B\n", "pc/main.c": "main\n"})
        self.assertEqual(self.fetched, ["u", "l"])

    def test_laying_again_writes_nothing(self):
        def times() -> dict:
            return {path: path.stat().st_mtime_ns for path in launcher.HOME.rglob("*") if path.is_file()}

        self.lay()
        before = times()
        for _ in range(3):
            self.lay()
            self.assertEqual(times(), before)

    def test_an_edit_that_does_not_fit_is_refused(self):
        self.write(self.app / "patches/src/a.c.ed", "9d\n")
        with self.assertRaisesRegex(launcher.LauncherError, "src/a.c"):
            self.lay()

    def test_what_has_to_be_compiled(self):
        source, header = launcher.HOME / "a b.c", launcher.HOME / "a.h"
        output = launcher.HOME / "a.o"
        self.write(source, "")
        self.write(header, "")
        self.write(output, "")
        self.assertFalse(launcher.up_to_date(output, "cc", {}))
        self.write(output.with_suffix(".cmd"), "cc")
        spaced = str(source).replace(" ", "\\ ")
        # The compiler's header is in the folder of an earlier version, which is gone
        self.write(output.with_suffix(".d"),
                   f"{output}: {spaced} \\\n  {header} \\\n  /Volumes/older/app/zig/lib/include/gone.h\n")
        now = output.stat().st_mtime_ns
        for path in source, header:
            os.utime(path, ns=(now - 10**9, now - 10**9))
        self.assertTrue(launcher.up_to_date(output, "cc", {}))
        self.assertFalse(launcher.up_to_date(output, "cc -O3", {}))
        for path in source, header:
            os.utime(path, ns=(now + 10**9, now + 10**9))
            self.assertFalse(launcher.up_to_date(output, "cc", {}))
            os.utime(path, ns=(now - 10**9, now - 10**9))
        header.unlink()
        self.assertFalse(launcher.up_to_date(output, "cc", {}))


class Fetch(unittest.TestCase):
    """fetch.py against a real pack, which git makes from a small repository."""

    def setUp(self):
        self.folder = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.folder)
        repository = self.folder / "repository"
        # Two files alike enough that git sends one as a difference from the other
        lines = [f"line {number} {number * 7919}\n" for number in range(3000)]
        self.files = {"a.txt": "".join(lines), "dir/b.txt": "".join(lines[:1500] + ["other\n"] + lines[1500:]),
                      "dir/skip.bin": "no\n"}
        for name, text in self.files.items():
            Port.write(repository / name, text)

        def git(*words, **options):
            command = ["git", "-C", repository, "-c", "user.name=t", "-c", "user.email=t@example.com", *words]
            return subprocess.run(command, check=True, capture_output=True, **options).stdout

        git("init", "-q")
        git("add", ".")
        git("commit", "-qm", "x")
        self.commit = git("rev-parse", "HEAD").decode().strip()
        names = [line.split()[0] for line in git("rev-list", "--objects", "--all").decode().splitlines()]
        self.packs = {option: git("pack-objects", "--stdout", "-q", *option, input="\n".join(names).encode())
                      for option in ((), ("--delta-base-offset",))}

    def test_only_the_wanted_files_come(self):
        for option, pack in self.packs.items():
            objects = fetch.unpack(pack)
            with mock.patch.object(fetch, "request", lambda url, wants, log: objects):
                fetch.checkout("", self.commit, lambda name: name.endswith(".txt"), self.folder / "out", print)
            found = {path.relative_to(self.folder / "out").as_posix(): path.read_text()
                     for path in (self.folder / "out").rglob("*") if path.is_file()}
            self.assertEqual(found, {name: self.files[name] for name in ("a.txt", "dir/b.txt")}, option)

    def test_a_damaged_pack_is_refused(self):
        pack = self.packs[()]
        for damaged in (b"", pack[:-30], pack[:200] + bytes([pack[200] ^ 1]) + pack[201:]):
            with self.assertRaises(OSError):
                fetch.unpack(damaged)

    def test_a_missing_file_is_refused(self):
        objects = {name: entry for name, entry in fetch.unpack(self.packs[()]).items() if entry[0] != b"blob"}
        answers = [objects, {}]
        with mock.patch.object(fetch, "request", lambda url, wants, log: answers.pop(0)):
            with self.assertRaisesRegex(OSError, "did not send"):
                fetch.checkout("", self.commit, lambda name: True, self.folder / "out", print)


class CrashNames(unittest.TestCase):
    def test_a_place_gets_its_function(self):
        with tempfile.TemporaryDirectory() as folder:
            log, program = Path(folder) / "log.txt", Path(folder) / "game"
            log.write_text("x pokebw2-pc(+0x1f) [0x5]\npokebw2-pc(+0x20) [0x6]\nlibc.so(+0x20)\n")
            program.write_bytes(b"")
            with mock.patch.multiple(launcher, SYSTEM="linux", GAME_LOG=log, EXECUTABLE=program,
                                     functions=lambda _: [(0x10, "First"), (0x20, "Second")]):
                launcher.name_places()
            self.assertEqual(log.read_text(), "x pokebw2-pc(+0x1f) First [0x5]\npokebw2-pc(+0x20) Second [0x6]\n"
                                              "libc.so(+0x20)\n")


if __name__ == "__main__":
    unittest.main()
