# libpitaya for Godot: rules for agents

- This folder is a Godot project that develops one package, `packages/com.wildlifestudios.pitaya/`. A game gets only this folder, at the same path.
- **It is only a wrapper.** The class calls the functions of libpitaya, with the names of the client for Unity. A new rule, a correction or a wish for the connection
  goes into `src/` of libpitaya, where Unity gets it too. Ask first: does the original have it?
- Before a commit: `sources/extension/build.sh <macos or linux>`, then `GODOT=<editor> ./run_tests.py`. For one part: `./run_tests.py import client`. A warning of
  GDScript is an error (the step `scripts`).
- Short code, nothing for a possible future.

## The parts

| Where | What |
|---|---|
| `sources/extension/pitaya_client.*` | The class `PitayaClient`, and the queue between the thread of libpitaya and the game |
| `sources/extension/pitaya_error.*` | The two classes of an error. An error of the server comes as JSON or as Protocol Buffers |
| `sources/extension/library.*` | What libpitaya has one time for the whole app: its start, the version of the app, and the log |
| `sources/extension/no_library.cpp` | libpitaya for the web: no connection |
| `sources/extension/doc_classes/` | The help of the editor |
| `sources/extension/build.sh` | Builds all parts for one system. `CMakeLists.txt` is for libpitaya, and `SConstruct` for our code |
| `example/` | An app with a client, and the small server of the tests, `server.gd` |
| `tests/test_client.gd` | The tests of the client. They also run in a real app, on a computer and on a phone |
| `run_tests.py` | All steps of the tests |

The `bin/` of the package is not in Git: `build.sh` writes it.

## What must stay true

- **Two things are not in the client for Unity**, because Godot needs them: the object does not wait when it goes away (`PitayaClient::~PitayaClient`), and a write
  to a closed connection does not end an app on Linux (`NoPipeSignal`).
- **No function of Godot runs on the thread of libpitaya.** Its callbacks write plain C++ into `Queue`. A function of the game runs only in `poll()`.
- **`Queue` lives until the thread of libpitaya ends**, which can be after the object and after the engine.
- **libpitaya does not use its polling mode** (`enable_polling`): in it, each answer comes as an error.
- **All of `pitaya.h` is in the class**, or in `NOT_IN_THE_CLASS` of `run_tests.py` with a reason (the step `all_of_libpitaya`).
- **No name of OpenSSL, libuv or zlib is visible outside of the library**: an app can have a second copy of them. On iOS, where the library is static, `build.sh` checks
  that its only name is `pitaya_init`.
- **No `for` over a `PackedStringArray`, and no `ptr()` of it**: with godot-cpp, both end the app on a processor of 32 bits. Use the index.
- **The public names are the ones of the client for Unity**, in the form of Godot. `docs/upgrade.md` has each difference, with its reason.
- **The help tells what is true in libpitaya**, also where it is a limit.
