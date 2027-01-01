#!/usr/bin/env python3
"""Run the tests with a Godot editor.

Use: run_tests.py [name of a step ...]     The editor: the environment variable GODOT, or `godot`.
The project needs the library for this computer first: sources/extension/build.sh. With no name, all steps run but the ones of APPS. They export a real app, and
need TEMPLATES: the folder `templates` of the export templates of this editor. CONTRIBUTING.md tells more. All that a run writes goes to .run/."""
import functools
import http.server
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import threading
import time
import zipfile

ROOT = pathlib.Path(__file__).resolve().parent
PACKAGE = ROOT / "packages/com.wildlifestudios.pitaya"
EXTENSION = ROOT / "sources/extension"
RUN = ROOT / ".run"
LIMIT_SECONDS = 180
BUILD_LIMIT_SECONDS = 1800
PROCESSORS = {"arm64-v8a": "arm64", "armeabi-v7a": "arm32", "x86_64": "x86_64", "x86": "x86_32"}
# The functions of pitaya.h that the class does not have, each with its reason.
NOT_IN_THE_CLASS = {
    "a buffer is a PackedByteArray": ("pc_buf_empty", "pc_buf_copy", "pc_buf_free", "pc_buf_from_string", "pc_buf_debug_print"),
    "the class takes the body of a message as bytes": ("pc_string_request_with_timeout", "pc_string_notify_with_timeout"),
    "the file can be in res://, so the class reads it": ("pc_lib_add_pinned_public_key_from_certificate_file",),
    "the game has these values already: it gave them": ("pc_client_config", "pc_request_route", "pc_request_msg", "pc_request_timeout", "pc_notify_msg",
                                                        "pc_notify_timeout", "pc_notify_ex_data"),
    "the class has the version as a text, and names for the numbers": ("pc_lib_version", "pc_client_state_str", "pc_client_ev_str"),
    "the client lives as long as its object": ("pc_client_size", "pc_client_rm_ev_handler", "pc_client_trans_data", "pc_lib_cleanup"),
    "in this mode, libpitaya gives each answer as an error": ("pc_client_poll",),
}

sys.dont_write_bytecode = True


def run(*arguments: str, limit: int = LIMIT_SECONDS, cwd: pathlib.Path = RUN) -> tuple[int, str]:
    environment = {name: value for name, value in os.environ.items() if "TOKEN" not in name} | {"HOME": str(RUN / "home")}
    try:
        done = subprocess.run(arguments, env=environment, cwd=cwd, timeout=limit, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except subprocess.TimeoutExpired as late:
        return 124, f"{(late.output or b'').decode(errors='replace')}\n{arguments[0]} did not end in {limit} seconds"
    return done.returncode, done.stdout.decode(errors="replace")


def godot(*arguments: str, project: pathlib.Path = ROOT, limit: int = LIMIT_SECONDS) -> str:
    """The output. An error of a script is a failure, also when the exit code is 0."""
    code, output = run(os.environ.get("GODOT", "godot"), "--headless", "--path", str(project), *arguments, limit=limit)
    assert code == 0 and "SCRIPT ERROR" not in output, output
    return output


def import_project() -> None:
    """The import must change no file of the repository, and make no new one: each game gets these files as they are here."""
    before = repository_files()
    if not (ROOT / ".godot").exists():
        # Godot 4.8 can crash at the end of the first import of a project, with each GDExtension. All is imported then, and the next start is good.
        run(os.environ.get("GODOT", "godot"), "--headless", "--path", str(ROOT), "--import")
    output = godot("--import")
    after = repository_files()
    changed = sorted(str(path.relative_to(ROOT)) for path in before.keys() | after.keys() if before.get(path) != after.get(path))
    assert not changed, "\n".join([output, "the import changed these files; look at them, and commit them:", *changed])


def repository_files() -> dict[pathlib.Path, bytes]:
    others = {".godot", ".run", "__pycache__", "bin", "build", "source"}
    return {path: path.read_bytes() for path in ROOT.rglob("*") if path.is_file() and not others.intersection(path.relative_to(ROOT).parts)}


def client() -> None:
    """The log has no part of a message of the server."""
    output = godot("res://tests/test_client.tscn")
    assert "private_word" not in output, output


def example() -> None:
    """The example connects to its own server."""
    output = godot("--quit-after", "300")
    assert "connected, with the serializer json" in output and "ERROR" not in output, output


def help_of_the_editor() -> None:
    """The engine writes this help from the functions of the library, with our texts. Each function has its text, thus it changes nothing."""
    ours, folder = EXTENSION / "doc_classes", RUN / "help"
    shutil.rmtree(folder, ignore_errors=True)
    shutil.copytree(ours, folder / "doc_classes")
    godot("--doctool", str(folder), "--gdextension-docs")
    for file in {path.name for path in [*ours.iterdir(), *(folder / "doc_classes").iterdir()]}:
        text = (folder / "doc_classes" / file).read_text()
        assert text == (ours / file).read_text(), f"{file} is not the help of the library. Take {folder / 'doc_classes' / file}, and write its new texts"
        assert not re.search(r"<description>\s*</description>", text), f"{file} has a function with no text"


def all_of_libpitaya() -> None:
    """Each function of pitaya.h is in the code of the class, or in the list of the ones that are not, with a reason."""
    header = (ROOT.parent / "include/pitaya.h").read_text()
    functions = set(re.findall(r"^PC_EXPORT [^(;]*?(\w+)\(", header, re.M))
    code = "".join(path.read_text() for path in EXTENSION.glob("*.cpp") if path.name != "no_library.cpp")
    used = {name for name in functions if re.search(rf"\b{name}\(", code)}
    left_out = {name for names in NOT_IN_THE_CLASS.values() for name in names}
    assert functions - used == left_out, (f"new in pitaya.h: {sorted(functions - used - left_out)}, "
                                          f"and in NOT_IN_THE_CLASS with no reason: {sorted(left_out - (functions - used))}")


def reading() -> None:
    """An agent of a game reads the source and the help in the package. No export has them, also not one that takes all files."""
    code, output = run("sh", str(ROOT / "sources/copy_source.sh"))
    assert code == 0, output
    texts = {str(path.relative_to(PACKAGE)) for folder in ("docs", "source") for path in (PACKAGE / folder).rglob("*") if path.is_file()}
    needed = {"source/README.md", "source/libpitaya/include/pitaya.h", "source/libpitaya/src/pc_pitaya.c", "source/extension/pitaya_client.cpp",
              "source/extension/doc_classes/PitayaClient.xml", "docs/start.md"}
    assert needed <= texts and not [path for path in texts if "/build/" in path], sorted(texts)
    folder, archive = RUN / "reading", RUN / "reading.zip"
    shutil.rmtree(folder, ignore_errors=True)
    shutil.copytree(ROOT, folder, ignore=shutil.ignore_patterns(".run", "__pycache__", "sources"))
    presets = folder / "export_presets.cfg"
    presets.write_text(presets.read_text().replace('include_filter=""', 'include_filter="*"'))
    archive.unlink(missing_ok=True)
    godot("--export-pack", "macOS" if sys.platform == "darwin" else "Linux", str(archive), project=folder)
    with zipfile.ZipFile(archive) as exported:
        files = {name.removeprefix("packages/com.wildlifestudios.pitaya/") for name in exported.namelist()}
    assert "package.json" in files and not files & texts, f"the export has the texts of the package, or not its other files: {sorted(files)}"
    shutil.rmtree(folder)


def copy_for_an_app(name: str, scene: str = "res://tests/test_client.tscn") -> pathlib.Path:
    """A copy of this project: its app runs the tests of the client at the start, and then ends."""
    install_templates()
    folder = RUN / name
    shutil.rmtree(folder, ignore_errors=True)
    shutil.copytree(ROOT, folder, ignore=shutil.ignore_patterns(".run", "__pycache__", "sources"))
    project = (folder / "project.godot").read_text()
    (folder / "project.godot").write_text(project.replace('run/main_scene="res://example/main.tscn"', f'run/main_scene="{scene}"'))
    (folder / "app").mkdir()
    (folder / "app/.gdignore").touch()
    return folder


def install_templates() -> None:
    """An export looks for the templates in the home of the user."""
    templates = pathlib.Path(os.environ["TEMPLATES"]).resolve()
    folder = RUN / "home" / ("Library/Application Support/Godot" if sys.platform == "darwin" else ".local/share/godot") / "export_templates"
    folder.mkdir(parents=True, exist_ok=True)
    link = folder / (templates / "version.txt").read_text().strip()
    if not link.exists():
        link.symlink_to(templates)


def computer() -> None:
    """A real app for this computer passes the tests of the client."""
    folder = copy_for_an_app("computer")
    preset, file, program = ("macOS", "game.zip", "Pitaya example.app/Contents/MacOS/Pitaya example") if sys.platform == "darwin" else ("Linux", "game", "game")
    output = godot("--export-release", preset, str(folder / "app" / file), project=folder)
    if preset == "macOS":
        run("ditto", "-x", "-k", str(folder / "app" / file), str(folder / "app"))
    assert (folder / "app" / program).is_file(), output
    code, output = run(str(folder / "app" / program), "--headless")
    assert code == 0 and "\n0 failures" in output and "SCRIPT ERROR" not in output, output
    shutil.rmtree(folder)


def android() -> None:
    """A real app has the library of each processor, and a phone with memory pages of 16 KB can load it. .run/android.apk runs the tests on a phone."""
    folder = copy_for_an_app("android")
    key = RUN / "test.keystore"
    key.unlink(missing_ok=True)
    code, output = run("keytool", "-genkeypair", "-keystore", str(key), "-alias", "test", "-storepass", "for-a-test", "-keyalg", "RSA", "-validity", "10000",
                       "-dname", "CN=A test")
    assert code == 0, output
    os.environ.update(GODOT_ANDROID_KEYSTORE_RELEASE_PATH=str(key), GODOT_ANDROID_KEYSTORE_RELEASE_USER="test", GODOT_ANDROID_KEYSTORE_RELEASE_PASSWORD="for-a-test")
    app = RUN / "android.apk"
    app.unlink(missing_ok=True)
    version = ".".join((pathlib.Path(os.environ["TEMPLATES"]) / "version.txt").read_text().split(".")[:2])
    settings = RUN / "home" / ("Library/Application Support/Godot" if sys.platform == "darwin" else ".config/godot") / f"editor_settings-{version}.tres"
    settings.parent.mkdir(parents=True, exist_ok=True)
    settings.write_text('[gd_resource type="EditorSettings" format=3]\n\n[resource]\n'
                        f'export/android/java_sdk_path = {json.dumps(os.environ["JAVA_HOME"])}\nexport/android/android_sdk_path = {json.dumps(os.environ["ANDROID_HOME"])}\n')
    # The templates of a fork of Godot can have fewer processors.
    with zipfile.ZipFile(pathlib.Path(os.environ["TEMPLATES"]) / "android_release.apk") as files:
        processors = {name.split("/")[1] for name in files.namelist() if name.endswith("/libgodot_android.so")}
    presets = (folder / "export_presets.cfg").read_text()
    for processor in PROCESSORS.keys() - processors:
        presets = presets.replace(f"architectures/{processor}=true", f"architectures/{processor}=false")
    (folder / "export_presets.cfg").write_text(presets)
    output = godot("--export-release", "Android", str(app), project=folder)
    assert app.is_file(), output
    with zipfile.ZipFile(app) as files:
        libraries = {name: files.read(name) for name in files.namelist() if "libpitaya" in name}
    assert set(libraries) == {f"lib/{processor}/libpitaya.{PROCESSORS[processor]}.so" for processor in processors}, sorted(libraries)
    for processor in processors & {"arm64-v8a", "x86_64"}:
        data = libraries[f"lib/{processor}/libpitaya.{PROCESSORS[processor]}.so"]
        # An ELF file of 64 bits: the table of its segments, with the type (1: to load) and the alignment of each one.
        start, size, count = int.from_bytes(data[32:40], "little"), int.from_bytes(data[54:56], "little"), int.from_bytes(data[56:58], "little")
        segments = [data[start + size * index:start + size * (index + 1)] for index in range(count)]
        alignments = [int.from_bytes(segment[48:56], "little") for segment in segments if int.from_bytes(segment[:4], "little") == 1]
        assert alignments and min(alignments) >= 16384, f"{processor}: {alignments}"
    shutil.rmtree(folder)


def ios() -> None:
    """A real app links for a phone. .run/ios has it, with no signature: it runs the tests. The templates of Godot have no simulator for arm64."""
    folder = copy_for_an_app("ios_project")
    godot("--export-release", "iOS", str(folder / "app/game.ipa"), project=folder, limit=BUILD_LIMIT_SECONDS)
    # Not in the folder of the Xcode project, which searches all its subfolders for frameworks.
    code, output = run("xcodebuild", "-project", "game.xcodeproj", "-scheme", "game", "-sdk", "iphoneos", "-configuration", "Release", "-derivedDataPath",
                       str(folder / "build"), "-quiet", "-jobs", os.environ.get("JOBS", str(os.cpu_count())), "ARCHS=arm64", "CODE_SIGNING_ALLOWED=NO", "build", limit=BUILD_LIMIT_SECONDS, cwd=folder / "app")
    assert code == 0, output[-8000:]
    shutil.rmtree(RUN / "ios", ignore_errors=True)
    shutil.copytree(folder / "build/Build/Products/Release-iphoneos/game.app", RUN / "ios/game.app", symlinks=True)
    shutil.rmtree(folder)


class Site(http.server.SimpleHTTPRequestHandler):
    """The folder of a web app, with the headers that a page with threads needs. The page sends each line of its console to here, one after the other."""
    lines: list[str] = []
    CONSOLE = """<script>let lastLine = Promise.resolve();
    for (const kind of ["log", "warn", "error"]) {
        const write = console[kind];
        console[kind] = (...parts) => { write(...parts); lastLine = lastLine.then(() => fetch("console", {method: "POST", body: parts.join(" ")})); };
    }</script>"""

    def end_headers(self) -> None:
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        super().end_headers()

    def do_POST(self) -> None:
        self.lines.append(self.rfile.read(int(self.headers["Content-Length"])).decode())
        self.send_response(204)
        self.end_headers()

    def log_message(self, *_arguments: object) -> None:
        pass


def web() -> None:
    """A real app for the web starts in a browser: the class is there, and connect_to_host() fails. CHROME: the program of the browser."""
    folder = copy_for_an_app("web", "res://example/main.tscn")
    presets = (folder / "export_presets.cfg").read_text()
    option = "variant/thread_support=true\n"
    (folder / "export_presets.cfg").write_text(presets.replace(option, f"{option}html/head_include={json.dumps(Site.CONSOLE)}\n"))
    godot("--export-release", "Web", str(folder / "app/index.html"), project=folder)
    wanted = "connect_to_host(): Failed"
    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Site, directory=str(folder / "app"))) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        browser = subprocess.Popen([os.environ["CHROME"], "--headless=new", "--no-sandbox", "--enable-unsafe-swiftshader", "--use-mock-keychain",
                                    f"--user-data-dir={RUN / 'chrome'}", f"http://127.0.0.1:{server.server_port}/index.html"],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            end = time.monotonic() + 60
            while time.monotonic() < end and wanted not in "\n".join(Site.lines):
                time.sleep(0.2)
        finally:
            browser.terminate()
            browser.wait()
            server.shutdown()
    text = "\n".join(Site.lines)
    assert wanted in text and "SCRIPT ERROR" not in text, f"the page wrote:\n{text}"
    shutil.rmtree(folder)


STEPS = {
    "import": import_project,
    "scripts": lambda: godot("res://tests/test_scripts.tscn"),
    "client": client,
    "example": example,
    "help": help_of_the_editor,
    "all_of_libpitaya": all_of_libpitaya,
    "reading": reading,
}
APPS = {"computer": computer, "android": android, "ios": ios, "web": web}


def main() -> int:
    (RUN / "home").mkdir(parents=True, exist_ok=True)
    (RUN / ".gdignore").touch()
    failed = 0
    for name in sys.argv[1:] or STEPS:
        began = time.monotonic()
        problem = ""
        try:
            (STEPS | APPS)[name]()
        except (AssertionError, OSError, ValueError, KeyError) as error:
            problem = f"\n{type(error).__name__}: {error}"
            failed += 1
        print(f"{'FAIL' if problem else 'PASS'} {name} ({time.monotonic() - began:.1f} s){problem}", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
