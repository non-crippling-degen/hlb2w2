#!/usr/bin/env python3
"""Makes the self-contained versions: package/make.py [macos] [windows] [linux]   (all three by default)

Run it on an Apple silicon Mac that has the tools for building the port by hand (see the README). The versions land in
build/versions. No ROM is needed, and nothing built from the game is in them.

What the player's computer would need heavy tools for is done here: the build's file list and flags are taken from
CMake, the shaders are compiled, and the pictures and font glyphs are drawn. The game is then built for each system
with the compiler files that its version carries, as the player's computer will, before the version is packed.
"""
import hashlib
import json
import os
import re
import shlex
import shutil
import struct
import subprocess
import sys
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
PORT = HERE.parent
WORK = PORT / "build"
sys.dont_write_bytecode = True
os.environ["HLB2W2_HOME"] = str(WORK / "home")
sys.path.insert(0, str(PORT))
import launcher  # noqa: E402

ZIG = "0.17.1"
PYTHON = ("https://github.com/astral-sh/python-build-standalone/releases/download/20261215/"
          "cpython-3.13.18%2B20261215-{}-install_only_stripped.tar.gz")
SDL = "https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/"
PARTS = {
    "zig-macos": (f"https://ziglang.org/download/{ZIG}/zig-aarch64-macos-{ZIG}.tar.xz",
                  "75f1bc7a1e9852f17ec9a0c1895f767c4ec56d46bc8a834920eece1d0359dd8d"),
    "zig-windows": (f"https://ziglang.org/download/{ZIG}/zig-x86_64-windows-{ZIG}.zip",
                    "b03f477a1943673e02aca0f570e8030dffd536ce1f45cbc4d3326ec31159562e"),
    "zig-linux": (f"https://ziglang.org/download/{ZIG}/zig-x86_64-linux-{ZIG}.tar.xz",
                  "3581863e3cbcfd0fce0efc682ce7e9e93da96668a977791d356a26d2a7e9b17a"),
    "python-macos": (PYTHON.format("aarch64-apple-darwin"),
                     "d48c41b0e03bb060c3a87e18b00e4b1947671fb0286fa6c9066e1637f40c82c8"),
    "python-windows": (PYTHON.format("x86_64-pc-windows-msvc"),
                       "8eeb270d51cc9cd544cb6c314719f170b251859b61016ec7915494d016ef5932"),
    "python-linux": (PYTHON.format("x86_64-unknown-linux-gnu"),
                     "ff74eb4cbfedf13968cb04545b4626bbcd1c05bf976f7dbaa625cb5143ef44b7"),
    "sdl-macos": (SDL + "SDL3-3.4.22.dmg", "9f5e89a9280b25ed82fc74f647d56fc75e5aac10da3e79851db43c9725365231"),
    "sdl-windows": (SDL + "SDL3-devel-3.4.22-mingw.tar.gz",
                    "ae41d22d9ce52214e9d691415caaa1205d9e3eedd0a903a87b0202dba73975c0"),
    "sdl-linux": ("https://conda.anaconda.org/conda-forge/linux-64/sdl3-3.4.22-h8e1bbd5_0.conda",
                  "5470e866348ed792dd2e1e4b7f3c3c938005c67fbf423a6af54c34c53c5b62f7"),
    "moltenvk": ("https://github.com/KhronosGroup/MoltenVK/releases/download/v1.4.2/MoltenVK-macos.tar",
                 "f95765a6229cb7b915990a2890ce12ebe36a730b021545d3d52ae69ce4c4024e"),
}

# What of Zig each system's build reads, apart from the program itself
ZIG_LIBC = {
    "macos": ["darwin", "include/any-darwin-any"],
    "windows": ["mingw", "include/any-windows-any"],
    "linux": ["glibc", "include/generic-glibc", "include/x86-linux-gnu", "include/x86-linux-any",
              "include/any-linux-any"],
}
ZIG_UNUSED = ["docs", "init", "build-web", "libcxx", "libcxxabi", "libtsan", "fuzzer.zig"]
CARRIED = ("zig", "python", "lib")
# What of Python the app and the decompilation's header generator never load
PYTHON_UNUSED = ["include", "share", "libs", "Scripts", "bin/*-config", "bin/pip*", "bin/idle*", "bin/pydoc*",
                 "lib/pkgconfig", "lib/itcl*", "lib/thread*", "tcl/tix*", "tcl/*.lib", "tcl/nmake", "tcl/dde*",
                 "tcl/reg*",
                 # The program holds its own copy of libpython; nothing in the folder asks for the library
                 "lib/libpython3*",
                 "DLLs/_test*", "DLLs/*sqlite3*", "Lib/sqlite3", "lib/python3.13/sqlite3",
                 "lib/python3.13/lib-dynload/_sqlite3*",
                 *(f"{lib}/{name}" for lib in ("lib/python3.13", "Lib")
                   for name in ("site-packages/*", "ensurepip", "idlelib", "turtledemo", "test", "pydoc_data",
                                "config-*"))]


def run(*command, **options):
    return subprocess.run([str(word) for word in command], check=True, **options)


def output(*command) -> str:
    return run(*command, capture_output=True, text=True).stdout


def remove(path: Path):
    shutil.rmtree(path) if path.is_dir() and not path.is_symlink() else path.unlink(missing_ok=True)


def part(name: str) -> Path:
    """A part's own directory, downloaded, checked and unpacked."""
    url, wanted = PARTS[name]
    folder = WORK / "parts" / name
    if (folder / ".sha256").is_file() and (folder / ".sha256").read_text() == wanted:
        return folder
    archive = WORK / "dl" / url.rsplit("/", 1)[1].replace("%2B", "+")
    if not archive.is_file():
        print("downloading", url)
        archive.parent.mkdir(parents=True, exist_ok=True)
        with urllib.request.urlopen(url) as answer:
            archive.write_bytes(answer.read())
    if hashlib.sha256(archive.read_bytes()).hexdigest() != wanted:
        sys.exit(f"{archive} is not the file this script was written for")
    if folder.exists():
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    if archive.suffix == ".dmg":
        run("hdiutil", "attach", "-quiet", "-nobrowse", "-readonly", "-mountpoint", WORK / "mounted", archive)
        try:
            shutil.copytree(WORK / "mounted/SDL3.xcframework/macos-arm64_x86_64", folder / "macos", symlinks=True)
            shutil.copy2(WORK / "mounted" / "LICENSE.txt", folder)
        finally:
            run("hdiutil", "detach", "-quiet", WORK / "mounted")
    else:
        run("tar", "-xf", archive, "-C", folder)
        for inner in folder.glob("*.tar.zst"):
            run("tar", "-xf", inner, "-C", folder)
    (folder / ".sha256").write_text(wanted)
    return folder


# ---- what is the same for all three ----------------------------------------------------------------------------------

def zig(system: str, *arguments):
    program = part("zig-macos") / f"zig-aarch64-macos-{ZIG}" / "zig"
    whole = {name: value for name, value in os.environ.items() if name != "ZIG_LIB_DIR"}
    return run(program, "cc", "-target", launcher.TARGETS[system], *arguments, env=whole)


def prepare() -> Path:
    """An app folder with everything but the programs and libraries of one system."""
    app = WORK / "app"
    if app.exists():
        shutil.rmtree(app)
    made = app / "made"
    made.mkdir(parents=True)
    for name in ("launcher.py", "fetch.py", "LICENSE", "README.md"):
        shutil.copy2(PORT / name, app)
    shutil.copy2(HERE / "start/hlb2w2.png", app)
    for name in ("pc", "patches"):
        shutil.copytree(PORT / name, app / name, ignore=shutil.ignore_patterns(".DS_Store", "tests"))

    setup = (PORT / "setup.sh").read_text()
    sequence = (PORT / "pc" / "sequence.cmake").read_text()
    lists = (PORT / "pc" / "CMakeLists.txt").read_text()
    plan = {
        "zig": ZIG,
        "decompilation": {"url": re.search(r"HLB2W2_UPSTREAM:-([^}]+)", setup)[1],
                          "commit": re.search(r"(?m)^COMMIT=(\w+)", setup)[1]},
        "libntr": {"url": re.search(r"GIT_REPOSITORY (\S+)", sequence)[1],
                   "commit": re.search(r"GIT_TAG (\w+)", sequence)[1]},
        "native_include": re.search(r"foreach\(header ([^)]+)\)", lists)[1].split(),
        "groups": [],
    }
    write_plan(app, plan)

    # The sources, as the player's computer will have them
    launcher.APP = app
    launcher.HOME.mkdir(parents=True, exist_ok=True)
    launcher.fetch_sources(print)
    changed = WORK / "libntr"
    if changed.exists():
        shutil.rmtree(changed)
    diff = PORT / "pc" / "patches" / "libntr-envelope.patch"
    originals = {}
    for name in re.findall(r"(?m)^\+\+\+ b/(\S+)", diff.read_text()):
        kept = launcher.ORIGINALS / "libntr" / name
        originals[name] = kept if kept.is_file() else launcher.LIBNTR / name
        (changed / name).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(originals[name], changed / name)
    run("patch", "-s", "-p1", "-i", diff, cwd=changed)
    for name, original in originals.items():
        script = made / "libntr" / (name + ".ed")
        script.parent.mkdir(parents=True, exist_ok=True)
        script.write_bytes(subprocess.run(["diff", "-e", original, changed / name], capture_output=True).stdout)

    include = made / "include"
    shutil.copytree(part("sdl-windows") / "SDL3-3.4.22/x86_64-w64-mingw32/include", include)
    shutil.copytree(HERE / "shim", include, dirs_exist_ok=True, ignore=shutil.ignore_patterns("iconv.c"))
    for name in ("gx", "skin"):
        for stage in ("vert", "frag"):
            run("glslc", "-mfmt=c", "-O", PORT / f"pc/shaders/{name}.{stage}", "-o", include / f"{name}_{stage}.h")
    scene = re.findall(r"(?m)^add_scene_shader\((\w+)([^)]*)\)", lists)
    assert scene, "pc/CMakeLists.txt no longer names the scene's shaders as it did"
    for name, flags in scene:
        run("glslc", "-mfmt=c", "-O", "-DSCENE", *flags.split(), PORT / "pc/shaders/gx.frag", "-o", include / f"{name}.h")
    launcher.lay_port()

    cmake = WORK / "cmake"
    if cmake.exists():
        shutil.rmtree(cmake)
    run("cmake", "-S", launcher.SOURCE / "pc", "-B", cmake, "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_TESTING=OFF",
        "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", f"-DFETCHCONTENT_SOURCE_DIR_PC_LIBNTR={launcher.LIBNTR}",
        "-DCMAKE_PREFIX_PATH=/opt/homebrew", stdout=subprocess.DEVNULL)
    commands = json.loads((cmake / "compile_commands.json").read_text())
    plan["groups"] = groups(commands, cmake)
    write_plan(app, plan)

    shutil.copytree(cmake / "assets", made / "assets")
    (made / "assets" / "pictures").mkdir()
    draw(commands, made)
    licenses(app)
    return app


def write_plan(app: Path, plan: dict):
    (app / "made" / "build.json").write_text(json.dumps(plan, indent=1))


def groups(commands: list, cmake: Path) -> list:
    """The compile commands, as sources that share flags, without what is this computer's own."""
    places = [(str(cmake / "native-include"), "{home}/native-include"), (str(cmake), "{home}/include"),
              (str(launcher.LIBNTR), "{libntr}"), (str(launcher.SOURCE / "pc") + "/../", "{source}/"),
              (str(launcher.SOURCE), "{source}")]

    def placed(path: str) -> str:
        for real, name in places:
            if path.startswith(real):
                return name + path[len(real):]
        return ""

    found = {}
    for command in commands:
        words = shlex.split(command["command"])[1:]
        flags = ["-w", "-O3", "-std=c99", "-fno-sanitize=undefined", "-ffunction-sections", "-fdata-sections"]
        for at, word in enumerate(words):
            if word.startswith("-D"):
                flags.append(word)
            elif word.startswith("-I") and placed(word[2:]):
                flags += ["-I", placed(word[2:])]
            elif word == "-isystem" and placed(words[at + 1]):
                flags += ["-isystem", placed(words[at + 1])]
        flags += ["-isystem", "{home}/include"]
        found.setdefault(tuple(flags), []).append(placed(str(Path(command["file"]))))
        # shim.c needs only what is in its own directory
        shim = ("-w", "-O3", "-isystem", "{home}/include")
    found[shim] = ["{home}/include/shim.c"]
    assert all(all(sources) for sources in found.values())
    return [{"flags": list(flags), "sources": sources} for flags, sources in found.items()]


def draw(commands: list, made: Path):
    """Draws the pictures and glyphs that the shim gives the game."""
    skin = next(command for command in commands if command["file"].endswith("/dex_skin.c"))
    words = shlex.split(skin["command"])[1:]
    flags = [word for word in words[:words.index("-o")] if word not in ("-Werror", "-Wpedantic")]
    libraries = shlex.split(output("pkg-config", "--libs", "sdl3", "freetype2", "librsvg-2.0"))
    program = made / "prerender"
    # The shaders are in there, and so is the shim, which must not be found before what it stands for
    run("clang", *flags, "-w", "-idirafter", made / "include", "-o", program, HERE / "prerender.c", "-Wl,-dead_strip",
        *libraries, cwd=skin["directory"])
    run(program, *sorted((made / "assets" / "fonts").glob("*.ttf")))
    program.unlink()


def licenses(app: Path):
    folder = app / "licenses"
    folder.mkdir()
    for name, path in {"SDL": part("sdl-macos") / "LICENSE.txt",
                       "Zig": part("zig-macos") / f"zig-aarch64-macos-{ZIG}" / "LICENSE",
                       "Python": part("python-macos") / "python/lib/python3.13/LICENSE.txt",
                       "MoltenVK": part("moltenvk") / "MoltenVK/LICENSE"}.items():
        shutil.copy2(path, folder / f"{name}.txt")


# ---- one system's version --------------------------------------------------------------------------------------------

def assemble(system: str, prepared: Path) -> Path:
    """The version as a folder: the app bundle on a Mac, and a program beside its app/ on the others."""
    folder = WORK / "versions" / system / ("hlb2w2.app" if system == "macos" else "hlb2w2")
    if folder.exists():
        shutil.rmtree(folder)
    app = folder / ("Contents/Resources/app" if system == "macos" else "app")
    shutil.copytree(prepared, app)

    shutil.copytree(part(f"python-{system}") / "python", app / "python", symlinks=True)
    for pattern in PYTHON_UNUSED:
        for path in list((app / "python").glob(pattern)):
            remove(path)

    source = next(part(f"zig-{system}").glob("zig-*"))
    (app / "zig").mkdir()
    shutil.copy2(source / ("zig.exe" if system == "windows" else "zig"), app / "zig")
    shutil.copytree(source / "lib", app / "zig" / "lib", ignore=lambda directory, names: (
        ZIG_UNUSED + ["libc"] if Path(directory) == source / "lib" else []))
    for name in ZIG_LIBC[system]:
        # mingw's lists of what is in Windows' libraries, for processors that the port is not built for
        shutil.copytree(source / "lib" / "libc" / name, app / "zig" / "lib" / "libc" / name,
                        ignore=shutil.ignore_patterns("lib32", "libarm32"))

    lib = app / "lib"
    lib.mkdir()
    if system == "macos":
        sdl = part("sdl-macos") / "macos/SDL3.framework/Versions/A/SDL3"
        molten = part("moltenvk") / "MoltenVK/MoltenVK/dynamic/dylib/macOS/libMoltenVK.dylib"
        for path, name in ((sdl, "libSDL3.dylib"), (molten, "libMoltenVK.dylib")):
            run("lipo", path, "-thin", "arm64", "-output", lib / name)
            run("install_name_tool", "-id", f"@rpath/{name}", lib / name, stderr=subprocess.DEVNULL)
            run("codesign", "-f", "-s", "-", lib / name, stderr=subprocess.DEVNULL)
        (folder / "Contents/MacOS").mkdir()
        shutil.copy2(HERE / "start/Info.plist", folder / "Contents")
        shutil.copy2(HERE / "start/macos.sh", folder / "Contents/MacOS/hlb2w2")
        shutil.copy2(HERE / "start/hlb2w2.icns", folder / "Contents/Resources")
    elif system == "windows":
        sdl = part("sdl-windows") / "SDL3-3.4.22/x86_64-w64-mingw32"
        shutil.copy2(sdl / "bin/SDL3.dll", lib)
        shutil.copy2(sdl / "lib/libSDL3.dll.a", lib)
        zig(system, "-Os", "-s", "-municode", "-Wl,--subsystem,windows", HERE / "start/windows.c",
            HERE / "start/windows.rc", "-o", folder / "hlb2w2.exe")
    else:
        shutil.copy2(part("sdl-linux") / "lib/libSDL3.so.0", lib / "libSDL3.so.0")
        zig(system, "-Os", "-s", "-shared", "-Wl,-soname,libiconv.so.2", HERE / "shim/iconv.c", "-o",
            lib / "libiconv.so.2")
        shutil.copy2(HERE / "start/linux.sh", folder / "hlb2w2")
    # An update fits a version that carries the same of these
    digest = hashlib.sha256()
    for name in CARRIED:
        for path, data in launcher.files_under(app / name).items():
            digest.update(f"{name}/{path}\0{len(data)}\0".encode() + data)
    (app / "made" / "carried").write_text(digest.hexdigest())
    if system == "macos":
        run("codesign", "-f", "-s", "-", folder, stderr=subprocess.DEVNULL)
    return folder


def pack(system: str, folder: Path) -> Path:
    archive = WORK / "versions" / {"macos": "hlb2w2-macos-arm64.dmg", "windows": "hlb2w2-windows-x64.zip",
                                   "linux": "hlb2w2-linux-x64.tar.xz"}[system]
    archive.unlink(missing_ok=True)
    if system == "macos":
        run("hdiutil", "create", "-quiet", "-volname", "hlb2w2", "-srcfolder", folder.parent, "-format", "ULMO",
            archive)
    elif system == "windows":
        run("zip", "-q", "-r", "-9", archive, folder.name, cwd=folder.parent)
    else:
        run("tar", "--uid", "0", "--gid", "0", "--options", "xz:compression-level=9", "-cJf", archive, "-C",
            folder.parent, folder.name)
    return archive


def pack_update(system: str, folder: Path) -> Path:
    """What the app fetches when it updates itself: all but what it carries already."""
    archive = WORK / "versions" / f"hlb2w2-update-{system}.zip"
    archive.unlink(missing_ok=True)
    app = folder / ("Contents/Resources/app" if system == "macos" else "app")
    run("zip", "-q", "-r", "-9", archive, ".", "-x", *(f"{name}/*" for name in (*CARRIED, "licenses")), cwd=app)
    return archive


def build_game(system: str, folder: Path) -> str:
    """Builds the game as the version in folder will, but with this computer's Zig program."""
    app = folder / ("Contents/Resources/app" if system == "macos" else "app")
    launcher.use(system, app)
    launcher.OBJECTS = launcher.HOME / f"objects-{system}"
    launcher.BUILD = launcher.HOME / f"game-{system}"
    launcher.EXECUTABLE = launcher.BUILD / ("pokebw2-pc.exe" if system == "windows" else "pokebw2-pc")
    launcher.compiler = lambda: [part("zig-macos") / f"zig-aarch64-macos-{ZIG}" / "zig", "cc", "-target",
                                 launcher.TARGETS[system]]
    os.environ["ZIG_LIB_DIR"] = str(app / "zig" / "lib")
    launcher.lay_port()
    said = launcher.build(lambda line: print(f"\r{system}: {line[:100]:<100}", end="", flush=True))
    print()
    return said


def without_ids(program: bytes) -> bytes:
    """A Windows program without its build's ids, which are hashes that the libraries' paths go into."""
    stamp_at = struct.unpack_from("<I", program, 0x3C)[0] + 8
    return re.sub(rb"RSDS.{16}", b"RSDS", program.replace(program[stamp_at:stamp_at + 4], bytes(4)), flags=re.S)


def bring_runtime(folder: Path):
    """Puts the Windows C library that Zig built for the game's link into the version, with the words of that link.

    Building it takes a player's computer about a third as long as compiling the game.
    """
    os.environ["ZIG_VERBOSE_LINK"] = "1"
    said = build_game("windows", folder)
    del os.environ["ZIG_VERBOSE_LINK"]
    game = without_ids(launcher.EXECUTABLE.read_bytes())
    runtime = folder / "app" / "made" / "runtime"
    runtime.mkdir()
    words = []
    for word in next(line for line in said.splitlines() if line.startswith("lld-link ")).split(" ")[1:]:
        path = launcher.HOME / word
        if option := re.fullmatch(r"(-(?:PDB|OUT|IMPLIB):)(.+)", word):
            words.append(option[1] + "{game}/" + Path(option[2]).name)
        elif word.startswith("-"):
            words.append(word)
        elif path.parent == launcher.OBJECTS:
            if "objects" not in words:
                words.append("objects")
        elif path.parent == folder / "app" / "lib":
            words.append("{app}/lib/" + path.name)
        else:
            if (runtime / path.name).exists():
                sys.exit(f"Two files of the Windows C library are called {path.name}")
            # Its notes for a debugger name this computer's folders
            home = str(Path.home()).encode()
            (runtime / path.name).write_bytes(path.read_bytes().replace(home, b"/" + b"x" * (len(home) - 1)))
            words.append("{runtime}/" + path.name)
    (runtime / "link.json").write_text(json.dumps(words, indent=1))
    launcher.EXECUTABLE.unlink()
    build_game("windows", folder)
    if without_ids(launcher.EXECUTABLE.read_bytes()) != game:
        sys.exit("The link with the Windows C library brought along makes another game than Zig's own")


def unported() -> list:
    """The console functions that the game names, that the port has no version of, and that nothing reaches.

    Run after the Mac's build, whose linker dropped the code that names them: that it linked is how it is known that
    the game does not reach them. The same link without dropping anything lists them.
    """
    result = subprocess.run([str(word) for word in (
        *launcher.compiler(), f"@{launcher.HOME / 'objects.txt'}", launcher.BUILD / "libSDL3.dylib", "-o",
        WORK / "undefined")], capture_output=True, text=True)
    names = sorted(set(re.findall(r"undefined symbol: _(\w+)", result.stderr)))
    if not names:
        sys.exit(f"No undefined names were listed:\n{result.stderr[-2000:]}")
    return names


def stand_ins(app: Path, names: list):
    """Defines them for the Windows linker, which wants every name before it drops anything."""
    (app / "made/include/missing.c").write_text(
        "// Console functions that the port has no version of and never reaches; the Windows linker wants them named\n"
        "#include <stdlib.h>\n" + "".join(f"void {name}(void) {{\n    abort();\n}}\n" for name in names))
    plan = json.loads((app / "made/build.json").read_text())
    plan["groups"][-1]["sources"].append("{home}/include/missing.c")
    write_plan(app, plan)


def main():
    wanted = sys.argv[1:] or list(launcher.TARGETS)
    prepared = prepare()
    # Always built, as the Windows version needs what this build finds out
    folder = assemble("macos", prepared)
    build_game("macos", folder)
    names = unported()
    if "macos" in wanted:
        report(pack("macos", folder))
        report(pack_update("macos", folder))
    for system in wanted:
        if system == "macos":
            continue
        folder = assemble(system, prepared)
        if system == "windows":
            stand_ins(folder / "app", names)
            bring_runtime(folder)
        else:
            build_game(system, folder)
        report(pack(system, folder))
        report(pack_update(system, folder))


def report(archive: Path):
    print(f"{archive.relative_to(PORT)}: {archive.stat().st_size / 1e6:.0f} MB")


if __name__ == "__main__":
    main()
