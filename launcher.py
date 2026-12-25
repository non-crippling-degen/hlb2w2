#!/usr/bin/env python3
"""Installs and starts the port from your own Black 2 ROM, on Windows, macOS and Linux.

    python3 launcher.py                   a window: choose the ROM, Install, Play
    python3 launcher.py --terminal ROM    the same without a window
    python3 launcher.py --terminal        once installed: bring it up to date if the port changed, and play

An install takes the game's data files out of the ROM, fetches the part of the decompilation the port is built from,
lays the port over it and builds the game, after asking to install any tools the build is missing. Everything it makes
is under game/ beside this file. The checkout there is the launcher's own: changes made in it are overwritten
(setup.sh is the way to a checkout of yours). Saves are elsewhere and are never touched. The ROM is only read.
"""
import argparse
import hashlib
import os
import queue
import re
import shutil
import struct
import subprocess
import sys
import threading
import traceback
from pathlib import Path

HERE = Path(__file__).resolve().parent
GAME = HERE / "game"
SOURCE = GAME / "source"
FILES = GAME / "files"
BUILD = GAME / "build"
STAMP = GAME / "installed"
EXECUTABLE = BUILD / ("pokebw2-pc.exe" if sys.platform == "win32" else "pokebw2-pc")

UPSTREAM = os.environ.get("HLB2W2_UPSTREAM", "https://github.com/fuddlesworth/pokebw2.git")

GAME_CODE = "IREO"
# Every file of an intact dump: names and contents, as extract() digests them
FILES_SHA256 = "c52501ffa025394e7f961e61ed0b11ae635b634201d92ce781fd8e66d1d4be01"
OTHER_GAMES = {
    "IRDO": "White 2, which the port does not support yet",
    "IRBO": "the first Black, not Black 2",
    "IRAO": "the first White, not Black 2",
}

# What the build reads of the decompilation: its code, and the names and texts its headers are generated from. The
# rest, over a hundred thousand files, is data that comes out of the ROM here. pc/ is among them although the port
# replaces it: git would remove the files left as they were from a place it is told to keep empty.
SOURCE_PARTS = ["/configure.py", "/generated/", "/include/", "/lib/", "/pc/", "/src/", "/tools/",
                "/config/deadstrip.toml", "/config/compiler_flags.toml",
                "/config/b2_us/arm9/ltd_autoload_0/symbols.txt",
                "/res/text/", "/res/field/places/", "/res/field/trades/", "/res/pokemon/*/*.json",
                *(f"/res/{kind}/**/*.json" for kind in ("abilities", "items", "moves", "natures", "trainers", "types"))]

PROGRAMS = ["git", "clang", "cmake", "ninja", "glslc", "pkg-config"]
LIBRARIES = {"SDL3": "sdl3 >= 3.2", "FreeType": "freetype2", "librsvg": "librsvg-2.0 >= 2.52"}
MSYS2 = Path(r"C:\msys64")
LINUX_PACKAGES = {
    "apt-get": "install -y git clang cmake ninja-build glslc pkg-config libsdl3-dev libfreetype-dev librsvg2-dev "
               "libvulkan1 mesa-vulkan-drivers",
    "dnf": "install -y git clang cmake ninja-build glslc pkgconf-pkg-config SDL3-devel freetype-devel librsvg2-devel "
           "vulkan-loader mesa-vulkan-drivers",
    "pacman": "-S --needed --noconfirm git clang cmake ninja shaderc pkgconf sdl3 freetype2 librsvg "
              "vulkan-icd-loader",
}


class LauncherError(Exception):
    """Something the player can act on; its text is shown as it is."""


# ---- the computer ----------------------------------------------------------------------------------------------------

def environment() -> dict:
    """The environment of everything the launcher starts. A program opened by a double click does not have the package
    manager's directories on its PATH, and on Windows the game finds its libraries in MSYS2's."""
    env = dict(os.environ)
    places = {"win32": [MSYS2 / "clang64" / "bin", MSYS2 / "usr" / "bin"],
              "darwin": [Path("/opt/homebrew/bin"), Path("/usr/local/bin")]}.get(sys.platform, [])
    env["PATH"] = os.pathsep.join([*map(str, places), env.get("PATH", "")])
    # The edits are against the files as committed: git on Windows must not change their line ends
    count = int(env.get("GIT_CONFIG_COUNT", "0"))
    env.update({"GIT_CONFIG_COUNT": str(count + 1), f"GIT_CONFIG_KEY_{count}": "core.autocrlf",
                f"GIT_CONFIG_VALUE_{count}": "false", "GIT_TERMINAL_PROMPT": "0"})
    return env


def missing_tools() -> list:
    env = environment()
    missing = [name for name in PROGRAMS if not shutil.which(name, path=env["PATH"])]
    if "pkg-config" in missing:
        return missing + list(LIBRARIES)
    return missing + [name for name, wanted in LIBRARIES.items()
                      if subprocess.run([shutil.which("pkg-config", path=env["PATH"]), "--exists", wanted],
                                        env=env, capture_output=True).returncode]


def tool_commands() -> list:
    """The commands that install everything the build needs, with this computer's package manager."""
    if sys.platform == "win32":
        pacman = MSYS2 / "usr" / "bin" / "pacman.exe"
        names = ["clang", "cmake", "ninja", "shaderc", "pkgconf", "sdl3", "freetype", "librsvg"]
        packages = [str(pacman), "-Sy", "--needed", "--noconfirm", "git",
                    *("mingw-w64-clang-x86_64-" + name for name in names)]
        if pacman.exists():
            return [packages]
        if shutil.which("winget"):
            return [["winget", "install", "--exact", "--id", "MSYS2.MSYS2", "--accept-package-agreements",
                     "--accept-source-agreements"], packages]
        raise LauncherError("Install MSYS2 from https://www.msys2.org in its default folder, then try again.")
    if sys.platform == "darwin":
        if not shutil.which("brew", path=environment()["PATH"]):
            raise LauncherError("Install Homebrew from https://brew.sh, then try again.")
        return [["brew", "install", "cmake", "ninja", "shaderc", "pkgconf", "sdl3", "freetype", "librsvg", "molten-vk",
                 "vulkan-loader"]]
    for manager, packages in LINUX_PACKAGES.items():
        if shutil.which(manager):
            # pkexec asks for the password in a window of its own
            return [["pkexec" if shutil.which("pkexec") else "sudo", manager, *packages.split()]]
    raise LauncherError("Install them with your distribution's package manager, then try again.")


def tools_question(missing: list) -> str:
    """What to ask before installing the missing tools; raises when they have to be installed by hand."""
    try:
        commands = tool_commands()
    except LauncherError as error:
        raise LauncherError(f"The build needs: {', '.join(missing)}.\n{error}") from None
    return (f"The build needs: {', '.join(missing)}.\n\nInstall them now? This runs:\n\n" +
            "\n".join(" ".join(command) for command in commands))


def run(command: list, env: dict, log, cwd: Path = HERE):
    """Runs a program, passing on each line it prints."""
    program = shutil.which(str(command[0]), path=env["PATH"]) or str(command[0])
    process = subprocess.Popen([program, *map(str, command[1:])], cwd=cwd, env=env, stdin=subprocess.DEVNULL,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8", errors="replace")
    with process:
        for line in process.stdout:
            log(line.rstrip())
    if process.returncode:
        raise LauncherError(f"{Path(program).stem} failed (status {process.returncode}); the log says why.")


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


def commit_wanted() -> str:
    """The decompilation's commit the port is written against. setup.sh names it."""
    return re.search(r"^COMMIT=([0-9a-f]{40})$", (HERE / "setup.sh").read_text(encoding="utf-8"), re.M)[1]


def port_files() -> list:
    return sorted(path for path in (HERE / "pc").rglob("*") if path.is_file() and path.name != ".DS_Store")


def port_version() -> str:
    """Changes whenever what an install would build does."""
    digest = hashlib.sha256(commit_wanted().encode())
    for path in port_files() + sorted((HERE / "patches").rglob("*.ed")):
        data = path.read_bytes()
        digest.update(f"{path.relative_to(HERE).as_posix()}\0{len(data)}\0".encode() + data)
    return digest.hexdigest()


def git(env: dict, *arguments: str, check: bool = True) -> bytes:
    result = subprocess.run([shutil.which("git", path=env["PATH"]), "-C", str(SOURCE), *arguments], env=env,
                            capture_output=True)
    if check and result.returncode:
        raise LauncherError(f"git {arguments[0]} failed: {result.stderr.decode(errors='replace').strip()}")
    return result.stdout


def fetch_source(env: dict, log):
    """Makes SOURCE a checkout of the wanted commit with SOURCE_PARTS alone, fetching nothing else."""
    commit = commit_wanted()
    if not (SOURCE / ".git").exists():
        SOURCE.mkdir(parents=True, exist_ok=True)
        git(env, "init", "--quiet")
    for name, value in {"url": UPSTREAM, "promisor": "true", "partialclonefilter": "blob:none"}.items():
        git(env, "config", f"remote.origin.{name}", value)
    git(env, "sparse-checkout", "set", "--no-cone", *SOURCE_PARTS)
    if git(env, "rev-parse", "--verify", "--quiet", "HEAD", check=False).decode().strip() != commit:
        run(["git", "-C", SOURCE, "fetch", "--depth", "1", "--filter=blob:none", "origin", commit], env, log)
        run(["git", "-C", SOURCE, "checkout", "--quiet", "--force", "--detach", commit], env, log)


def lay_port(env: dict):
    """Makes the checkout the decompilation's commit with the port over it. A file already right is not written, so that
    an update rebuilds only what changed."""
    commit = commit_wanted()
    wanted = {path.relative_to(HERE).as_posix(): path.read_bytes() for path in port_files()}
    for name in (HERE / "patches" / "FILES").read_text(encoding="utf-8").split():
        script = (HERE / "patches" / (name + ".ed")).read_bytes()
        try:
            wanted[name] = apply_ed(git(env, "show", f"{commit}:{name}"), script)
        except ValueError as error:
            raise LauncherError(f"The edit for {name} did not apply: {error}.") from error

    # Back to the commit's own: what an earlier version of the port edited and this one does not
    changed = git(env, "diff", "--name-only", "-z", commit).decode().split("\0")
    stale = [name for name in changed if name and name not in wanted and not name.startswith("pc/")]
    if stale:
        git(env, "checkout", commit, "--", *stale)
    for path in (SOURCE / "pc").rglob("*"):
        if path.is_file() and path.relative_to(SOURCE).as_posix() not in wanted:
            path.unlink()
    for name, data in wanted.items():
        target = SOURCE / name
        if not target.is_file() or target.read_bytes() != data:
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)


def build(env: dict, log):
    options = []
    if sys.platform == "win32":
        # clang defines __stdcall itself there, as pc/sequence.cmake does too; and its linker names the console's own
        # functions as missing even though nothing the port keeps calls them, where the others drop the callers first
        options = ["-DCMAKE_C_FLAGS=-Wno-macro-redefined", "-DCMAKE_EXE_LINKER_FLAGS=-Wl,-Xlink=/force:unresolved"]
    run(["cmake", "-S", SOURCE / "pc", "-B", BUILD, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
         "-DCMAKE_C_COMPILER=clang", "-DBUILD_TESTING=OFF", f"-DPython3_EXECUTABLE={Path(sys.executable).as_posix()}",
         *options], env, log)
    run(["cmake", "--build", BUILD, "--target", "pokebw2-pc"], env, log)


# ---- install and play ------------------------------------------------------------------------------------------------

def installed() -> bool:
    return (FILES.is_dir() and EXECUTABLE.is_file() and STAMP.is_file() and
            STAMP.read_text(encoding="utf-8") == port_version())


def install(rom, step, log):
    """Does what is left to do, installing missing tools too: the caller has asked. rom may be None once the game's
    data is there."""
    if sys.version_info < (3, 11):
        raise LauncherError(f"Python 3.11 or newer is needed; this is {sys.version.split()[0]}.")
    if rom:
        step("Taking the game's data out of the ROM")
        GAME.mkdir(exist_ok=True)
        if not extract(rom, FILES):
            log("Note: this ROM's data is not the original game's. It is a modified game or a damaged dump, and the "
                "port may misbehave with it.")
    elif not FILES.is_dir():
        raise LauncherError("Choose your Black 2 ROM first.")
    env = environment()
    if missing_tools():
        step("Installing the build's tools")
        for command in tool_commands():
            run(command, env, log)
        if missing := missing_tools():
            raise LauncherError(f"Still missing after the install: {', '.join(missing)}.")
    version = port_version()
    step("Fetching the decompilation")
    fetch_source(env, log)
    step("Laying the port over it")
    lay_port(env)
    step("Building the game")
    build(env, log)
    STAMP.write_text(version, encoding="utf-8")
    step("Ready to play")


def start_game() -> subprocess.Popen:
    return subprocess.Popen([str(EXECUTABLE), "--boot", "--data-root", str(FILES)], cwd=GAME, env=environment())


def terminal(rom, play: bool) -> int:
    try:
        if rom or not installed():
            missing = missing_tools()
            if missing and input(tools_question(missing) + "\n\n[y/N] ").strip().lower() not in ("y", "yes"):
                return 1
            install(rom, lambda text: print(f"== {text}", flush=True), lambda line: print(line, flush=True))
    except (LauncherError, OSError) as error:
        print(f"\n{error}", file=sys.stderr)
        return 1
    return start_game().wait() if play else 0


def window(tk, ttk, filedialog, messagebox, rom):
    root = tk.Tk()
    root.title("hlb2w2")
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
            label, line = "Update", "The port has changed since it was built"
        action.configure(text=label, state="normal" if chosen.get() or FILES.is_dir() else "disabled")
        choose.configure(state="normal")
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
            events.put(("failed", str(error)))
        except Exception:
            events.put(("failed", traceback.format_exc()))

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
            root.deiconify()
            status.set(f"The game stopped with status {game.returncode}")

    def act():
        if action["text"] == "Play":
            root.withdraw()
            watch(start_game())
            return
        try:
            missing = missing_tools()
            if missing and not messagebox.askokcancel("hlb2w2", tools_question(missing)):
                return
        except LauncherError as error:
            messagebox.showerror("hlb2w2", str(error))
            return
        action.configure(state="disabled")
        choose.configure(state="disabled")
        threading.Thread(target=work, args=(Path(chosen.get()) if chosen.get() else None,), daemon=True).start()

    choose.configure(command=pick)
    action.configure(command=act)
    refresh()
    poll()
    root.mainloop()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("rom", nargs="?", type=Path, help="your dump of Black 2 (USA, Europe); needed the first time")
    parser.add_argument("--terminal", action="store_true", help="do not open a window")
    parser.add_argument("--no-play", action="store_true", help="with --terminal: install only")
    arguments = parser.parse_args()
    rom = arguments.rom.resolve() if arguments.rom else None
    if not arguments.terminal:
        try:
            import tkinter
            from tkinter import filedialog, messagebox, ttk
        except ImportError:
            print("This Python has no tkinter, so there is no window; going on in the terminal.")
        else:
            window(tkinter, ttk, filedialog, messagebox, rom)
            return 0
    return terminal(rom, not arguments.no_play)


if __name__ == "__main__":
    sys.exit(main())
