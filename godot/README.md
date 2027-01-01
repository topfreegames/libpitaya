# libpitaya for Godot

The client of a [Pitaya](https://github.com/topfreegames/pitaya) server for a game in Godot 4.8: the class `PitayaClient`, for GDScript and for a GDExtension in
C++ or Rust.

```gdscript
var client := PitayaClient.new()

func _ready():
	client.network_state_changed.connect(_on_network_state_changed)
	client.connect_to_host("localhost", 3251)

func _on_network_state_changed(state, error):
	if state == PitayaClient.NETWORK_STATE_CONNECTED:
		client.request("room.join", "{}".to_utf8_buffer(), func(body): print(body.get_string_from_utf8()))
```

- **Only libpitaya.** It is the same library as in the client for Unity, with the same names, and no rule of its own.
- **All functions of the game run on its main thread**, one time in each frame. libpitaya has a thread of its own.
- **The game never waits for the network**, also when it closes a connection.
- **One library for each system**, with libuv, zlib and OpenSSL inside: Android, iOS, Linux, macOS and Windows. On the web, the scripts load, and each connection fails.

## Start

This folder is a Godot project. `packages/com.wildlifestudios.pitaya/` is the part for a game.

1. Build the library for your computer and for the systems of the game: [`sources/extension/build.sh`](sources/extension/build.sh) tells what each one needs.
2. Open this folder with Godot 4.8 to try the [example](example). It has a small server inside.
3. Run [`sources/copy_source.sh`](sources/copy_source.sh): it puts the source into the package, for the people and the agents of the game to read.
4. Copy the folder `packages/com.wildlifestudios.pitaya/` into your project, at the same path.

| To | Read |
|---|---|
| connect, and send the first message | [`start.md`](packages/com.wildlifestudios.pitaya/docs/start.md) |
| connect with TLS, or pin a key | [`certificates.md`](packages/com.wildlifestudios.pitaya/docs/certificates.md) |
| come from the client for Unity | [`upgrade.md`](packages/com.wildlifestudios.pitaya/docs/upgrade.md) |
| know what each function does | The help of the editor, or [its source](sources/extension/doc_classes/PitayaClient.xml) |
| know what changed | [`CHANGELOG.md`](packages/com.wildlifestudios.pitaya/CHANGELOG.md) |
| correct or add something | [`CONTRIBUTING.md`](CONTRIBUTING.md), and the rules in [`AGENTS.md`](AGENTS.md) |
