# Pitaya

The client of a [Pitaya](https://github.com/topfreegames/pitaya) server for a game in Godot: the class `PitayaClient`, for GDScript and for a GDExtension in C++ or
Rust. It is [libpitaya](https://github.com/topfreegames/libpitaya), the same library as in the client for Unity, with the same names and no rule of its own.

| To | Read |
|---|---|
| connect, and send the first message | [`docs/start.md`](docs/start.md) |
| connect with TLS, or pin a key | [`docs/certificates.md`](docs/certificates.md) |
| come from the client for Unity | [`docs/upgrade.md`](docs/upgrade.md) |
| know what each function does | The help of the editor: press F1 and write `PitayaClient` |
| read the source of the library, or the help as files | [`source/`](source/README.md). The game does not compile it |
| know the rules for an agent that works on the game | [`AGENTS.md`](AGENTS.md) |
| know what changed | [`CHANGELOG.md`](CHANGELOG.md) |

It needs Godot 4.8. The library is for Android, iOS, Linux, macOS and Windows. On the web, the class is there, so the scripts load, and each connection fails: a page
cannot open a connection of this kind.

The code, an example and the issues: [the folder `godot/` of libpitaya](https://github.com/topfreegames/libpitaya/tree/master/godot).
