#!/usr/bin/env python3
"""The app: installs and starts the port from your own Black 2 ROM.

It runs inside a self-contained version that package/make.py makes, which has this file, a Python, a C compiler (Zig),
SDL, the port's pc/ and patches/, and made/, what make.py prepared. Nothing has to be installed on the computer.

An install takes the game's data files out of the ROM, fetches the part of the decompilation the port is built from,
lays the port over it and compiles the game, all in the player's data folder. Saves are elsewhere and are never
touched. The ROM is only read.

It looks for a newer release when it opens. An update holds what the port changes, not the Python, the compiler and the
libraries: it goes into the data folder, and the app that was downloaded, which is never written to, goes on as the
launcher in there.
"""
import argparse
import bisect
import gc
import hashlib
import importlib
import io
import json
import os
import platform
import queue
import re
import shutil
import struct
import subprocess
import sys
import threading
import traceback
import zipfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import fetch

# The oldest systems a built game runs on: Zig's own floor on a Mac, and Ubuntu 20.04's C library
TARGETS = {"windows": "x86_64-windows-gnu", "macos": "aarch64-macos.13.0", "linux": "x86_64-linux-gnu.2.31"}


def use(system: str, app: Path, bundle: Path = None):
    """Which system's version this is, and where it lies. package/make.py builds for the others too.

    bundle is the downloaded version's app folder, with the Python, zig/ and lib/, when app is an update.
    """
    global SYSTEM, APP, BUNDLE
    SYSTEM, APP, BUNDLE = system, app, bundle or app


use({"win32": "windows", "darwin": "macos"}.get(sys.platform, "linux"), Path(__file__).resolve().parent)


def data_folder() -> Path:
    if "HLB2W2_HOME" in os.environ:
        return Path(os.environ["HLB2W2_HOME"]).resolve()
    if SYSTEM == "windows":
        return Path(os.environ["LOCALAPPDATA"]) / "hlb2w2"
    if SYSTEM == "macos":
        return Path.home() / "Library" / "Application Support" / "hlb2w2"
    return Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local" / "share") / "hlb2w2"


HOME = data_folder()
SOURCE = HOME / "source"
ORIGINALS = HOME / "originals"
LIBNTR = HOME / "libntr"
FILES = HOME / "files"
OBJECTS = HOME / "objects"
BUILD = HOME / "game"
STAMP = HOME / "installed"
# What a player sends when it goes wrong: what the last install said, and what the game logs as it runs
INSTALL_LOG = HOME / "install-log.txt"
GAME_LOG = HOME / "log.txt"
UPDATES = HOME / "updates"
RELEASES = "https://api.github.com/repos/non-crippling-degen/hlb2w2/releases?per_page=10"
EXECUTABLE = BUILD / ("pokebw2-pc.exe" if SYSTEM == "windows" else "pokebw2-pc")

GAME_CODE = "IREO"
# Every file of an intact dump: names and contents, as extract() digests them
FILES_SHA256 = "c52501ffa025394e7f961e61ed0b11ae635b634201d92ce781fd8e66d1d4be01"
OTHER_GAMES = {
    "IRDO": "White 2, which the port does not support yet",
    "IRBO": "the first Black, not Black 2",
    "IRAO": "the first White, not Black 2",
}

# What the build reads of the decompilation: its code, and the names and texts its headers are generated from. The
# rest, over a hundred thousand files, is data that comes out of the ROM here, and a pc/ that the port replaces.
SOURCE_PARTS = re.compile(
    r"configure\.py|(generated|include|lib|src|tools|res/text|res/field/(places|trades))/.*|"
    r"res/(abilities|items|moves|natures|trainers|types|pokemon)/.*\.json|"
    r"config/(deadstrip\.toml|compiler_flags\.toml|b2_us/arm9/ltd_autoload_0/symbols\.txt)")
LIBNTR_PARTS = re.compile(r"include/.*|LICENSE.*|libraries/(sim7/src/snd/snd_(seq|exchannel)|snd/src/snd_util)\.c")


class LauncherError(Exception):
    """Something the player can act on; its text is shown as it is."""


# ---- the ROM ---------------------------------------------------------------------------------------------------------

def read_tables(rom) -> list:
    """The ROM's files, as (path, start, end), after checking that it is the game the port is for."""
    rom.seek(0, os.SEEK_END)
    size = rom.tell()
    rom.seek(0)
    header = rom.read(0x200)
    code = header[0xC:0x10].decode("ascii", "replace")
    if len(header) < 0x200 or not re.fullmatch("[A-Z0-9]{4}", code):
        raise LauncherError("This is not a DS ROM. Choose the .nds file itself, not an archive holding it.")
    if code != GAME_CODE:
        what = OTHER_GAMES.get(code, f"another game or another region's version (code {code})")
        raise LauncherError(f"This ROM is {what}. The port needs Pokémon Black Version 2 (USA, Europe).")
    names_at, names_size, places_at, places_size = struct.unpack_from("<4I", header, 0x40)
    if names_at + names_size > size or places_at + places_size > size:
        raise LauncherError("This ROM is cut short; dump it again.")
    rom.seek(names_at)
    names = rom.read(names_size)
    rom.seek(places_at)
    places = rom.read(places_size)

    found = []

    def walk(directory: int, path: str, depth: int):
        if depth > 16:
            raise ValueError("directories too deep")
        entry, file_id = struct.unpack_from("<IH", names, (directory & 0xFFF) * 8)
        while names[entry]:
            length = names[entry] & 0x7F
            name = names[entry + 1:entry + 1 + length].decode("ascii")
            # The names become paths on this computer
            if not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_.\-]*", name):
                raise ValueError(f"bad file name {name!r}")
            is_directory = names[entry] & 0x80
            entry += 1 + length
            if is_directory:
                walk(struct.unpack_from("<H", names, entry)[0], f"{path}{name}/", depth + 1)
                entry += 2
            else:
                start, end = struct.unpack_from("<2I", places, file_id * 8)
                if not start <= end <= size:
                    raise ValueError(f"{path}{name} lies outside the ROM")
                found.append((path + name, start, end))
                file_id += 1

    try:
        walk(0xF000, "", 0)
    except (ValueError, IndexError, struct.error) as error:
        raise LauncherError(f"This ROM is damaged ({error}); dump it again.") from error
    return sorted(found)


def extract(rom_path: Path, output: Path) -> bool:
    """Writes the ROM's data files to output, all of them or none. Returns whether they are the original game's."""
    partial = output.with_name(output.name + ".partial")
    shutil.rmtree(partial, ignore_errors=True)
    digest = hashlib.sha256()
    with open(rom_path, "rb") as rom:
        for path, start, end in read_tables(rom):
            rom.seek(start)
            data = rom.read(end - start)
            digest.update(f"{path}\0{len(data)}\0".encode() + data)
            target = partial / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
    if output.exists():
        shutil.rmtree(output)
    partial.rename(output)
    return digest.hexdigest() == FILES_SHA256


# ---- the decompilation and the port ----------------------------------------------------------------------------------

def apply_ed(text: bytes, script: bytes) -> bytes:
    """Applies an ed script as `diff -e` writes it: a, c and d commands, from the last line of the file to the first."""
    lines = text.split(b"\n")
    commands = iter(script.replace(b"\r\n", b"\n").split(b"\n"))
    for command in commands:
        if command in (b"w", b"q", b""):
            continue
        match = re.fullmatch(rb"(\d+)(?:,(\d+))?([acd])", command)
        if not match:
            raise ValueError(f"unknown edit {command!r}")
        first, last = int(match[1]), int(match[2] or match[1])
        if last < first or last > len(lines):
            raise ValueError(f"edit {command!r} is outside the file")
        new = list(iter(lambda: next(commands), b".")) if match[3] != b"d" else []
        if match[3] == b"a":
            lines[first:first] = new
        else:
            lines[first - 1:last] = new
    return b"\n".join(lines)


def put(path: Path, data: bytes):
    """Writes a file unless it is already right, so that an update compiles only what changed."""
    if not path.is_file() or path.read_bytes() != data:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)


def files_under(directory: Path) -> dict:
    return {path.relative_to(directory).as_posix(): path.read_bytes() for path in sorted(directory.rglob("*"))
            if path.is_file() and path.name != ".DS_Store"}


def plan() -> dict:
    """How the game is built: the sources' addresses and commits, and what to compile with which flags."""
    return json.loads((APP / "made" / "build.json").read_text(encoding="utf-8"))


def app_version() -> str:
    """Changes whenever what an install would build does."""
    digest = hashlib.sha256(Path(__file__).read_bytes())
    for part in ("pc", "patches", "made", "lib"):
        for name, data in files_under((BUNDLE if part == "lib" else APP) / part).items():
            digest.update(f"{part}/{name}\0{len(data)}\0".encode() + data)
    return digest.hexdigest()


def fetch_sources(log):
    for name, folder, parts in ("decompilation", SOURCE, SOURCE_PARTS), ("libntr", LIBNTR, LIBNTR_PARTS):
        wanted = plan()[name]
        stamp = folder / ".fetched"
        mark = f"{wanted['commit']} {parts.pattern}"
        if stamp.is_file() and stamp.read_text(encoding="utf-8") == mark:
            continue
        for old in (folder, ORIGINALS / name, HOME / "native-include"):
            shutil.rmtree(old, ignore_errors=True)
        log(f"{wanted['url']} at {wanted['commit'][:9]}")
        try:
            fetch.checkout(wanted["url"], wanted["commit"], parts.fullmatch, folder, log)
        except OSError as error:
            raise LauncherError(f"Could not fetch the {name}: {error}. Check the internet connection.") from error
        stamp.write_text(mark, encoding="utf-8")


def lay_port():
    """Puts the port's files over the decompilation, and its edits into both sources."""
    for name, folder, scripts in ("decompilation", SOURCE, APP / "patches"), ("libntr", LIBNTR, APP / "made/libntr"):
        originals = ORIGINALS / name
        edits = {path[:-3]: data for path, data in files_under(scripts).items() if path.endswith(".ed")}
        for path in edits:
            if not (originals / path).is_file():
                put(originals / path, (folder / path).read_bytes())
        # A file that an earlier version edited and this one does not goes back to its original
        for path, original in files_under(originals).items():
            try:
                put(folder / path, apply_ed(original, edits.get(path, b"")))
            except ValueError as error:
                raise LauncherError(f"The edit for {path} did not apply: {error}.") from error
    port = files_under(APP / "pc")
    for path in files_under(SOURCE / "pc") if (SOURCE / "pc").is_dir() else ():
        if path not in port:
            (SOURCE / "pc" / path).unlink()
    for path, data in port.items():
        put(SOURCE / "pc" / path, data)
    # The headers the port takes from the game's own, apart from those that would stand in for the system's
    for name in plan()["native_include"]:
        source = SOURCE / "include" / name
        for path, data in files_under(source).items() if source.is_dir() else [("", source.read_bytes())]:
            put(HOME / "native-include" / name / path, data)
    for path, data in files_under(APP / "made" / "include").items():
        put(HOME / "include" / path, data)


# ---- the compiler ----------------------------------------------------------------------------------------------------

def quiet() -> dict:
    # Windows opens a console for each program that a windowed one starts
    return {"creationflags": subprocess.CREATE_NO_WINDOW} if sys.platform == "win32" else {}


def tool(command: list, what: str, cwd: Path = HOME) -> str:
    cache = str(HOME / "zig-cache")
    env = {**os.environ, "ZIG_GLOBAL_CACHE_DIR": cache, "ZIG_LOCAL_CACHE_DIR": cache, "PYTHONDONTWRITEBYTECODE": "1",
           "PYTHONUTF8": "1"}
    result = subprocess.run([str(word) for word in command], cwd=cwd, env=env, stdin=subprocess.DEVNULL,
                            capture_output=True, encoding="utf-8", errors="replace", **quiet())
    if result.returncode:
        raise LauncherError(f"{what} failed:\n{(result.stderr or result.stdout).strip()[-3000:]}")
    return result.stderr


def compiler() -> list:
    return [BUNDLE / "zig" / ("zig.exe" if sys.platform == "win32" else "zig"), "cc", "-target", TARGETS[SYSTEM]]


def up_to_date(output: Path, command: str, times: dict) -> bool:
    """Whether an object is newer than every file it was made of, and was made by the same command.

    The compiler's own headers are left out: they are in the app, which moves and is replaced, so that an object may
    name those of an earlier version's folder, now gone. The command names the compiler's version.
    """
    listing, made_by = output.with_suffix(".d"), output.with_suffix(".cmd")
    if not (output.is_file() and listing.is_file() and made_by.is_file()):
        return False
    if made_by.read_text(encoding="utf-8") != command:
        return False
    # Make's rule: the output, a colon, and the files, with spaces in names escaped and lines continued
    text = listing.read_text(encoding="utf-8").replace("\\\n", " ").replace("\\\r\n", " ")
    made = output.stat().st_mtime_ns
    for name in re.findall(r"(?:\\ |\S)+", text.split(": ", 1)[1]):
        name = name.replace("\\ ", " ")
        if "/app/zig/lib/" in Path(name).as_posix():
            continue
        if name not in times:
            times[name] = os.stat(name).st_mtime_ns if os.path.exists(name) else sys.maxsize
        if times[name] > made:
            return False
    return True


def build(log) -> str:
    """Compiles what changed and links the game. Returns what the linker said."""
    tool([sys.executable, "tools/decomp/compile_all.py", "--generate-headers-only"], "Generating the headers", SOURCE)
    places = {"source": SOURCE, "home": HOME, "libntr": LIBNTR}
    work, objects, times = [], [], {}
    for group in plan()["groups"]:
        flags = [flag.format(**places) for flag in group["flags"]]
        made_by = " ".join([plan()["zig"], TARGETS[SYSTEM], *flags])
        for name in group["sources"]:
            output = OBJECTS / (re.sub(r"[^A-Za-z0-9]+", "_", name) + ".o")
            objects.append(output)
            if not up_to_date(output, made_by, times):
                work.append((name.split("}/")[-1], made_by, output,
                             [*compiler(), *flags, "-MD", "-MF", output.with_suffix(".d"), "-c", name.format(**places),
                              "-o", output]))
    OBJECTS.mkdir(exist_ok=True)

    def compile_one(item):
        name, made_by, output, command = item
        output.with_suffix(".cmd").unlink(missing_ok=True)
        tool(command, f"Compiling {name}")
        output.with_suffix(".cmd").write_text(made_by, encoding="utf-8")
        return name

    with ThreadPoolExecutor(int(os.environ.get("HLB2W2_JOBS") or os.cpu_count() or 2)) as pool:
        try:
            for count, name in enumerate(pool.map(compile_one, work), 1):
                log(f"[{count}/{len(work)}] {name}")
        except BaseException:
            pool.shutdown(cancel_futures=True)
            raise

    log("Linking")
    BUILD.mkdir(exist_ok=True)
    libraries = [Path(shutil.copy2(path, BUILD)) for path in sorted((BUNDLE / "lib").iterdir()) if path.suffix != ".a"]
    shutil.copytree(APP / "made" / "assets", BUILD / "assets", dirs_exist_ok=True)
    listing = HOME / "objects.txt"
    listing.write_text("\n".join('"' + path.as_posix() + '"' for path in objects), encoding="utf-8")
    link = {"windows": ["-Wl,--gc-sections", "-Wl,--subsystem,windows", "-ldbghelp", *(BUNDLE / "lib").glob("*.a")],
            "macos": ["-Wl,-dead_strip", "-Wl,-rpath,@loader_path", *BUILD.glob("libSDL3*")],
            "linux": ["-Wl,--gc-sections", "-Wl,-rpath,$ORIGIN", *BUILD.glob("libSDL3*"), "-lm"]}[SYSTEM]
    # Zig builds the Windows C library before its first link, 440 files. The app brings it built, with the words of the
    # link that Zig would make; if that link does not work here, Zig makes it all.
    runtime = APP / "made" / "runtime"
    if runtime.is_dir():
        places = {"runtime": runtime.as_posix(), "app": BUNDLE.as_posix(), "game": BUILD.as_posix()}
        words = [word.format(**places) for word in json.loads((runtime / "link.json").read_text(encoding="utf-8"))]
        linking = HOME / "link.txt"
        linking.write_text("\n".join([*(f'"{word}"' for word in words[:words.index("objects")]),
                                      listing.read_text(encoding="utf-8"),
                                      *(f'"{word}"' for word in words[words.index("objects") + 1:])]), encoding="utf-8")
        try:
            return tool([compiler()[0], "lld-link", f"@{linking}"], "Linking the game")
        except LauncherError as error:
            log(f"{error}\nLinking again, with a C library built here")
    # The names of the functions stay in, for the log of a crash to say where it was
    return tool([*compiler(), "-O3", f"@{listing}", *link, "-o", EXECUTABLE], "Linking the game")


# ---- updates ---------------------------------------------------------------------------------------------------------

def number(name: str) -> tuple:
    """The release that a tag or the port's log.h names: "alpha-6.5" and "alpha 6.5" are (6, 5)."""
    match = re.search(r"alpha[ -](\d+(?:\.\d+)*)", name)
    return tuple(int(part) for part in match[1].split(".")) if match else ()


def number_of(app: Path) -> tuple:
    return number((app / "pc" / "log.h").read_text(encoding="utf-8"))


def newer_release():
    """The newest release's update for this system, as (number, address, digest), or None if this app is as new."""
    with fetch.ask(RELEASES, headers={"User-Agent": "hlb2w2"}) as answer:
        releases = json.load(answer)
    found = [(number(release["tag_name"]), asset["browser_download_url"], asset["digest"]) for release in releases
             for asset in release["assets"] if asset["name"] == f"hlb2w2-update-{SYSTEM}.zip"]
    newest = max(found, default=None)
    return newest if newest and newest[0] > number_of(APP) else None


def newest_update():
    """The folder of the newest update that is newer than this app and made for the parts that this one carries."""
    def carried(app: Path) -> str:
        return (app / "made" / "carried").read_text(encoding="utf-8")

    found = [(number_of(stamp.parent), stamp.parent) for stamp in UPDATES.glob("*/complete")
             if carried(stamp.parent) == carried(BUNDLE)]
    newest = max(found, default=None)
    return newest[1] if newest and newest[0] > number_of(APP) else None


def get_update(update: tuple, log):
    release, url, digest = update
    name = ".".join(map(str, release))
    data = bytearray()
    try:
        with fetch.ask(url, headers={"User-Agent": "hlb2w2"}) as answer:
            while chunk := answer.read(1 << 20):
                data += chunk
                log(f"{len(data) / 1e6:.0f} MB")
    except OSError as error:
        raise LauncherError(f"Could not fetch alpha {name}: {error}. Check the internet connection.") from error
    if digest != "sha256:" + hashlib.sha256(data).hexdigest():
        raise LauncherError(f"Alpha {name} arrived damaged; try again.")
    folder = UPDATES / name
    shutil.rmtree(folder, ignore_errors=True)
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        archive.extractall(folder)
    (folder / "complete").touch()
    if newest_update() != folder:
        raise LauncherError(f"Alpha {name} cannot be added to this version. Download the whole of it from "
                            "https://github.com/non-crippling-degen/hlb2w2/releases and open that instead.")


def hand_over(folder: Path) -> int:
    """Goes on as the launcher of an update."""
    sys.path.insert(0, str(folder))
    for name in ("launcher", "fetch"):
        sys.modules.pop(name, None)
    newer = importlib.import_module("launcher")
    newer.use(SYSTEM, folder, BUNDLE)
    return newer.main()


# ---- install and play ------------------------------------------------------------------------------------------------

def installed() -> bool:
    return (FILES.is_dir() and EXECUTABLE.is_file() and STAMP.is_file() and
            STAMP.read_text(encoding="utf-8") == app_version())


def install(rom, show_step, show):
    """Does what is left to do, and keeps what it says. rom may be None once the game's data is there."""
    HOME.mkdir(parents=True, exist_ok=True)
    with open(INSTALL_LOG, "w", encoding="utf-8") as kept:
        def log(line):
            print(line, file=kept, flush=True)
            show(line)

        def step(line):
            print("==", line, file=kept, flush=True)
            show_step(line)

        print(f"{platform.platform()}, {os.cpu_count()} processors", file=kept)
        try:
            install_steps(rom, step, log)
        except Exception:
            traceback.print_exc(file=kept)
            raise


def install_steps(rom, step, log):
    if rom:
        step("Taking the game's data out of the ROM")
        if not extract(rom, FILES):
            log("Note: this ROM's data is not the original game's. It is a modified game or a damaged dump, and the "
                "port may misbehave with it.")
    elif not FILES.is_dir():
        raise LauncherError("Choose your Black 2 ROM first.")
    version = app_version()
    step("Fetching the decompilation")
    fetch_sources(log)
    step("Laying the port over it")
    lay_port()
    step("Building the game")
    build(log)
    STAMP.write_text(version, encoding="utf-8")
    step("Ready to play")


def start_game() -> subprocess.Popen:
    env = {**os.environ, "POKEBW2_LOG_FILE": str(GAME_LOG)}
    if SYSTEM == "macos":
        env.setdefault("SDL_VULKAN_LIBRARY", str(BUILD / "libMoltenVK.dylib"))
    return subprocess.Popen([str(EXECUTABLE), "--boot", "--data-root", str(FILES)], cwd=BUILD, env=env)


def functions(program: bytes) -> list:
    """The functions in a Linux program's own table of symbols, as (address, name), in order."""
    sections_at, = struct.unpack_from("<Q", program, 0x28)
    count, = struct.unpack_from("<H", program, 0x3C)
    # Each section: name, type, flags, address, offset, size, link
    sections = [struct.unpack_from("<IIQQQQI", program, sections_at + 64 * i) for i in range(count)]
    found = []
    for _, kind, _, _, start, size, link in sections:
        if kind == 2:
            names = sections[link][4]
            for at in range(start, start + size, 24):
                name, info, _, _, address = struct.unpack_from("<IBBHQ", program, at)
                if info & 15 == 2 and address:
                    found.append((address, program[names + name:program.index(b"\0", names + name)].decode()))
    return sorted(found)


def name_places():
    """Puts the functions' names into the log of a crash on Linux, where it has only the places in the program."""
    if SYSTEM != "linux" or not GAME_LOG.is_file():
        return
    known = functions(EXECUTABLE.read_bytes())

    def name(match):
        at = bisect.bisect(known, int(match[1], 16), key=lambda function: function[0]) - 1
        return f"{match[0]} {known[at][1]}" if at >= 0 else match[0]

    text = GAME_LOG.read_text(encoding="utf-8", errors="replace")
    GAME_LOG.write_text(re.sub(r"pokebw2-pc\(\+0x([0-9a-f]+)\)", name, text), encoding="utf-8")


def terminal(rom, play: bool) -> int:
    try:
        if rom or not installed():
            install(rom, lambda text: print(f"== {text}", flush=True), lambda line: print(line, flush=True))
    except (LauncherError, OSError) as error:
        print(f"\n{error}\n\nTo report this, send {INSTALL_LOG}", file=sys.stderr)
        return 1
    status = start_game().wait() if play else 0
    if status:
        name_places()
    return status


def window(rom):
    import tkinter as tk
    from tkinter import filedialog, ttk

    root = tk.Tk()
    root.title("hlb2w2")
    # A Mac shows the bundle's own icon
    if SYSTEM != "macos":
        root.iconphoto(True, tk.PhotoImage(file=APP / "hlb2w2.png"))
    root.minsize(560, 360)
    frame = ttk.Frame(root, padding=16)
    frame.pack(fill="both", expand=True)
    frame.columnconfigure(0, weight=1)
    frame.rowconfigure(2, weight=1)
    chosen = tk.StringVar(value=str(rom or ""))
    status = tk.StringVar()
    ttk.Label(frame, text="Pokémon Black Version 2 (USA, Europe) ROM").grid(row=0, column=0, sticky="w")
    ttk.Entry(frame, textvariable=chosen, state="readonly").grid(row=1, column=0, sticky="ew", padx=(0, 8), pady=4)
    choose = ttk.Button(frame, text="Choose…")
    choose.grid(row=1, column=1)
    text = tk.Text(frame, height=12, wrap="word", state="disabled")
    text.grid(row=2, column=0, columnspan=2, sticky="nsew", pady=8)
    ttk.Label(frame, textvariable=status).grid(row=3, column=0, sticky="w")
    bar = ttk.Progressbar(frame, maximum=1)
    bar.grid(row=4, column=0, sticky="ew", padx=(0, 8))
    action = ttk.Button(frame)
    action.grid(row=4, column=1)
    # Shown once there is something newer
    offer = ttk.Button(frame)
    events = queue.Queue()

    def say(line: str):
        text.configure(state="normal")
        text.insert("end", line + "\n")
        text.configure(state="disabled")
        text.see("end")

    def refresh():
        if chosen.get():
            label, line = "Install", "Ready to install"
        elif not FILES.is_dir():
            label, line = "Install", "Choose your own ROM to begin"
        elif installed():
            label, line = "Play", "Ready to play"
        else:
            label, line = "Update", "This version is newer than the game it built"
        action.configure(text=label, state="normal" if chosen.get() or FILES.is_dir() else "disabled")
        choose.configure(state="normal")
        offer.configure(state="normal")
        status.set(line)

    def pick():
        name = filedialog.askopenfilename(title="Choose your Black 2 ROM",
                                          filetypes=[("Nintendo DS ROM", "*.nds"), ("All files", "*")])
        if name:
            chosen.set(name)
            refresh()

    def work(path):
        try:
            install(path, lambda line: events.put(("step", line)), lambda line: events.put(("log", line)))
            events.put(("done", ""))
        except (LauncherError, OSError) as error:
            events.put(("failed", f"{error}\n\nTo report this, send {INSTALL_LOG}"))
        except Exception:
            events.put(("failed", f"{traceback.format_exc()}\n\nTo report this, send {INSTALL_LOG}"))

    def look():
        try:
            if update := newer_release():
                events.put(("newer", update))
        except (OSError, ValueError, KeyError) as error:
            print("Could not look for a newer version:", error)

    def get(update):
        try:
            events.put(("step", "Fetching the new version"))
            get_update(update, lambda line: events.put(("log", line)))
            events.put(("updated", ""))
        except Exception as error:
            events.put(("failed", str(error)))

    def poll():
        while not events.empty():
            kind, line = events.get()
            if kind == "log":
                if counted := re.match(r"\[(\d+)/(\d+)\]", line):
                    bar.configure(value=int(counted[1]) / int(counted[2]))
                say(line)
            elif kind == "step":
                status.set(line)
                bar.configure(value=0)
                say(f"== {line}")
            elif kind == "done":
                chosen.set("")
                refresh()
            elif kind == "newer":
                offer.configure(text=f"Get alpha {'.'.join(map(str, line[0]))}", state=str(choose["state"]),
                                command=lambda update=line: start(get, update))
                offer.grid(row=3, column=1, pady=(0, 4))
            elif kind == "updated":
                # main() goes on with the update
                root.destroy()
                return
            else:
                refresh()
                status.set("It did not work")
                say("\n" + line)
        root.after(100, poll)

    def watch(game):
        if game.poll() is None:
            root.after(200, watch, game)
        elif game.returncode == 0:
            root.destroy()
        else:
            name_places()
            root.deiconify()
            status.set("The game crashed. Your last save is kept.")
            say(f"The game stopped with status {game.returncode}. To report this, send {GAME_LOG}")

    def start(task, *arguments):
        for button in action, choose, offer:
            button.configure(state="disabled")
        threading.Thread(target=task, args=arguments, daemon=True).start()

    def act():
        if action["text"] == "Play":
            root.withdraw()
            watch(start_game())
            return
        start(work, Path(chosen.get()) if chosen.get() else None)

    choose.configure(command=pick)
    action.configure(command=act)
    refresh()
    # An update was asked for in the window before this one, so its game is built without asking again
    if APP != BUNDLE and FILES.is_dir() and not installed():
        act()
    threading.Thread(target=look, daemon=True).start()
    poll()
    root.mainloop()


def main() -> int:
    parser = argparse.ArgumentParser(description="Installs and starts the port from your own Black 2 ROM.")
    parser.add_argument("rom", nargs="?", type=Path, help="your dump of Black 2 (USA, Europe); needed the first time")
    parser.add_argument("--terminal", action="store_true", help="do not open a window")
    parser.add_argument("--no-play", action="store_true", help="with --terminal: install only")
    arguments = parser.parse_args()
    if newer := newest_update():
        try:
            return hand_over(newer)
        except Exception:
            # This version still works
            INSTALL_LOG.write_text(f"{newer} did not start\n{traceback.format_exc()}", encoding="utf-8")
    for folder in UPDATES.glob("*"):
        if folder != APP:
            shutil.rmtree(folder, ignore_errors=True)
    rom = arguments.rom.resolve() if arguments.rom else None
    if arguments.terminal:
        return terminal(rom, not arguments.no_play)
    window(rom)
    # The closed window has to go here: Tk ends the program if another thread's garbage collection drops it later
    gc.collect()
    return main() if newest_update() else 0


if __name__ == "__main__":
    sys.exit(main())
