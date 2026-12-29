# libpitaya for Godot

A GDExtension for Godot 4.5 and newer: the class `PitayaClient`. It knows only bytes, and the game reads and writes the bodies, for example as JSON or
Protocol Buffers. No callback comes to a script on the thread of libpitaya: `poll()` gives the events.

```gdscript
PitayaClient.set_app("android", "1.0.0", "1")
var client := PitayaClient.new()
var error := client.open({"host": "game.example.com", "port": 443, "roots_file": "user://roots.pem", "connect_timeout": 10})

# One time in each frame.
for event in client.poll():
	match event["kind"]:
		"connected":
			client.request(1, "room.join", '{"name": "Zoe"}'.to_utf8_buffer())
			client.notify("room.ready", "{}".to_utf8_buffer())
		"answer": print((event["body"] as PackedByteArray).get_string_from_utf8())
		"not_sent": print(event["route"], event["code"])
		"closed": print(event["reason"], event["error"])
```

`request()` gets exactly one event with its id. `notify()` sends a message with no answer: a good one gives no event, and one that did not go out, or
not in time, gives `not_sent`. No `not_sent` is no proof that the server got the message: what is on its way at the end of the connection is lost. Both
go out in the order of their calls, and before `connected` they wait.

`src/pitaya_client.h` describes each option and each event. After `closed`, a new try is a new object: the game decides when.
With TLS, the certificate of the server has to come from an issuer in `roots_file`. libpitaya does not compare the name in it with the host, thus use a
file with only your own issuer.

Build it with `tools/build.sh linux|android|macos|ios`, then copy `addons/pitaya` into the project. The library for each platform has libpitaya, libuv,
zlib and OpenSSL inside, and shows no name of them. Only the one for iOS leaves out OpenSSL: the app links `deps/openssl/ios/lib` itself.

## Tests

They need the library for this computer (`tools/build.sh linux`) and the mock servers of libpitaya:

```bash
./run-tests.py --only-deps &
godot --headless --path godot --script test/test_pitaya_client.gd
```
