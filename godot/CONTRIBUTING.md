# How to contribute

For people and agents. [`AGENTS.md`](AGENTS.md) tells what is where in this folder, and what must stay true.

Each person can read this repository, so write no name, address, key, certificate or token of a game or of its server.

## Language

All text is clear, in Simplified Technical English (ASD-STE100): issues, pull requests, comments, commits, documents, and the comments in the code. There is no limit
of words. Write all that the reader needs, and nothing else. A comment in the code tells why the code is so, and not what it does.

## Issues

An issue has one defect or one proposal, the version, the system, and steps that work with the example or with a new project. Keep what you measured apart from what
you think.

Look first if the client for Unity does the same. If it does, the defect or the wish is about libpitaya itself, and the correction goes into `src/`.

## Pull requests

1. The folder `godot/` adds no rule to libpitaya: see [`AGENTS.md`](AGENTS.md). A new function of `pitaya.h` comes here too, or into the list `NOT_IN_THE_CLASS` of
   `run_tests.py` with its reason.
2. A change of the behavior has a test that fails without it, and a line in the `CHANGELOG.md` of the package. Its `docs/` and the help tell it.
3. Before the push, build the library for your computer and run the tests:

```sh
sources/extension/build.sh macos       # or linux
GODOT=<editor> ./run_tests.py
```

The workflow [`godot.yaml`](../.github/workflows/godot.yaml) builds the library for all systems and tests real apps. On a computer:

| To | Run | It needs |
|---|---|---|
| test a real app for this computer | `TEMPLATES=<folder> GODOT=<editor> ./run_tests.py computer` | the folder `templates` of the export templates of Godot |
| make a test app for Android | the same with `android` | the library for Android, `JAVA_HOME` and `ANDROID_HOME` |
| make a test app for iOS | the same with `ios` | the library for iOS, and Xcode |
| start a real app in a browser | the same with `web` | the library for the web, and `CHROME`: the program of Chrome or Chromium |

The test app runs the tests at its start, and writes `0 failures` to its log: use it on a real phone before a version.

## Versions

- The version is the one of the libpitaya that is inside. Its only place is `package.json`, and `build.sh` gives it to libpitaya, which tells it to the server.
- A version for a test has an end, for example `4.8.0-alpha.1`. A correction of it is `4.8.0-alpha.2`.
- A released version never changes.
