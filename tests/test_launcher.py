"""Tests of launcher.py that need no ROM and no network: python3 tests/test_launcher.py"""
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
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
        self.env = launcher.environment()
        self.here = root / "port"
        upstream = root / "upstream"
        for name, text in {"src/a.c": "1\n2\n", "src/b.c": "b\n", "pc/old.c": "theirs\n",
                           "pc/same.h": "same\n", "res/field/big.bin": "x\n"}.items():
            self.write(upstream / name, text)
        for command in (["init", "-q"], ["add", "."],
                        ["-c", "user.name=t", "-c", "user.email=t@example.com", "commit", "-qm", "x"]):
            subprocess.run(["git", "-C", upstream, *command], check=True)
        commit = subprocess.run(["git", "-C", upstream, "rev-parse", "HEAD"], check=True, capture_output=True,
                                text=True).stdout.strip()
        self.write(self.here / "setup.sh", f"COMMIT={commit}\n")
        self.write(self.here / "pc/main.c", "main\n")
        self.write(self.here / "pc/same.h", "same\n")
        self.write(self.here / "pc/sub/x.h", "x\n")
        self.patches({"src/a.c": "1a\nnew\n.\nw\nq\n"})
        for name, value in {"HERE": self.here, "SOURCE": root / "source", "UPSTREAM": upstream.as_uri()}.items():
            patch = mock.patch.object(launcher, name, value)
            patch.start()
            self.addCleanup(patch.stop)

    @staticmethod
    def write(path: Path, text: str):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, newline="\n")

    def patches(self, scripts: dict):
        shutil.rmtree(self.here / "patches", ignore_errors=True)
        self.write(self.here / "patches/FILES", "".join(name + "\n" for name in scripts))
        for name, script in scripts.items():
            self.write(self.here / "patches" / (name + ".ed"), script)

    def lay(self) -> dict:
        launcher.fetch_source(self.env, lambda line: None)
        launcher.lay_port(self.env)
        return {path.relative_to(launcher.SOURCE).as_posix(): path.read_text() for path in launcher.SOURCE.rglob("*")
                if path.is_file() and ".git" not in path.parts}

    def test_lay_and_update(self):
        self.assertEqual(self.lay(), {"src/a.c": "1\nnew\n2\n", "src/b.c": "b\n", "pc/main.c": "main\n",
                                      "pc/same.h": "same\n", "pc/sub/x.h": "x\n"})
        version = launcher.port_version()

        # The port drops a file and an edit, and edits another file
        (self.here / "pc/sub/x.h").unlink()
        self.patches({"src/b.c": "1c\nB\n.\nw\nq\n"})
        self.assertNotEqual(launcher.port_version(), version)
        self.assertEqual(self.lay(), {"src/a.c": "1\n2\n", "src/b.c": "B\n", "pc/main.c": "main\n",
                                      "pc/same.h": "same\n"})

    def test_laying_again_writes_nothing(self):
        def times() -> dict:
            return {path: path.stat().st_mtime_ns for path in launcher.SOURCE.rglob("*")
                    if path.is_file() and ".git" not in path.parts}

        self.lay()
        before = times()
        for _ in range(3):
            self.lay()
            self.assertEqual(times(), before)


class Tools(unittest.TestCase):
    def commands(self, platform: str, *present: str) -> list:
        with mock.patch.object(sys, "platform", platform), \
                mock.patch.object(shutil, "which", lambda name, path=None: name if name in present else None):
            return launcher.tool_commands()

    def test_each_system_has_its_own(self):
        self.assertEqual(self.commands("darwin", "brew")[0][:2], ["brew", "install"])
        self.assertEqual(self.commands("linux", "apt-get", "pkexec")[0][:4], ["pkexec", "apt-get", "install", "-y"])
        self.assertEqual(self.commands("linux", "dnf")[0][:2], ["sudo", "dnf"])
        self.assertEqual([command[0].rsplit("/", 1)[-1] for command in self.commands("win32", "winget")],
                         ["winget", "pacman.exe"])

    def test_no_package_manager_is_said(self):
        for platform, words in {"darwin": "Homebrew", "win32": "MSYS2", "linux": "package manager"}.items():
            with self.assertRaisesRegex(launcher.LauncherError, words):
                self.commands(platform)


if __name__ == "__main__":
    unittest.main()
