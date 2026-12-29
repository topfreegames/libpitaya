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

`src/pitaya_client.h` describes each option and each event. After `closed`, a new try is a new object: the game decides when. With the option
`"reconnect": true` the client tries again by itself: each time that the connection breaks or does not open, it gives `broken`, and `connected` comes
again after a good try.

With TLS, the certificate of the server has to come from an issuer in `roots_file`. libpitaya does not compare the name in it with the host, thus use a
file with only your own issuer.

Build it with `tools/build.sh linux|android|macos|ios`, then copy `addons/pitaya` into the project. The library for each platform has libpitaya, libuv,
zlib and OpenSSL inside, and shows no name of them. Only the one for iOS leaves out OpenSSL: the app links `deps/openssl/ios/lib` itself.

## Listeners

`dispatch()` is the second way to take the events: it calls a function for each one, in their order. A push goes to the listeners of its route, and all
other events go to the function that the game gives. Use `poll()` or `dispatch()` for one object, not both: they take from one queue.

The listeners belong to one connection object: a script adds them again for each new object. In the client for Unity they stay after a new `Connect()`.

```gdscript
func _ready() -> void:
	client.on_route("room.chat", func(body: PackedByteArray) -> void: print(PitayaClient.decode_json(body)))

func _process(_delta: float) -> void:
	client.dispatch(_on_event)

func _on_event(event: Dictionary) -> void:
	match event["kind"]:
		"connected": client.request(1, "room.join", PitayaClient.encode_json({"name": "Zoe"}))
		"refused": print(PitayaClient.decode_error(event["body"], client.get_serializer())["code"])
		"broken", "closed": print(event["network_state"] == PitayaClient.NETWORK_KICKED, event["state"])
```

`encode_json()` and `decode_json()` keep an int as an int and the order of the keys. A float keeps its value, not its digits: `1.50` comes back as
`1.5`. An int with no place in 64 bits becomes a float. A game that needs more reads the bytes itself.

## From the client for Unity

Each public name of the client for Unity, and what a game calls in Godot:

| Unity | Godot |
|---|---|
| `PitayaClient(enableReconnect, certificateName, connectionTimeout)` | `PitayaClient.new()`, and the options `reconnect`, `roots_file` and `connect_timeout` of `open()` |
| `Connect(host, port, handshakeOpts)` | `open()` with `host`, `port` and `user`. One object has one connection: the next one is a new object |
| `Disconnect()` | `close()` |
| `Dispose()` | Not necessary: the connection ends with the last reference to the object. `close()` before it, if the open requests need their end |
| `NetWorkStateChangedEvent` | The events `connected`, `broken` and `closed` of `dispatch()`, with `network_state` |
| `NetworkError`: `Error`, `Description` | `error` and `description` of `broken` and `closed` |
| `State` | `get_state()`, and `state` in the events of `dispatch()` |
| `Quality` | `get_quality()` |
| `Request(route, msg, action, errorAction, timeout)` | `request(id, route, body, timeout)`: the events `answer`, `refused` and `no_answer` have this id |
| `Notify(route, msg, timeout)` | `notify(route, body, timeout)` |
| `OnRoute(route, action)` | `on_route(route, listener)` |
| `OffRoute(route)` | `off_route(route)` |
| `RemoveAllOnRouteEvents()` | `off_all_routes()` |
| `ClearAllCallbacks()` | Not necessary: the game leaves out the events with an old id |
| `PitayaError`: `Code`, `Msg`, `Metadata` | `decode_error(body, serializer)` for `refused`: `code`, `msg`, `metadata`. `no_answer` has only `code` |
| `SerializerFactory`, `ISerializerFactory`, `IPitayaSerializer`, `CreateJsonSerializer`, `JsonSerializer`, `LegacyJsonSerializer`: `Encode`, `Decode` | `encode_json(value)` and `decode_json(body)` |
| `CreateProtobufSerializer`, `ProtobufSerializer` | Not necessary: the game has the classes of its `.proto` files, and gives and takes their bytes |
| `ClientSerializer()`, `SerializationFormat`, `SerializerJson`, `SerializerProtobuf` | `get_serializer()`: `"json"` or `"protobuf"` |
| `SetCertificateName(name)`, `SetCertificatePath(path)` | The option `roots_file` of `open()` |
| `AddPinnedPublicKeyFromCertificateString(caString)` | `PitayaClient.add_pinned_key(certificate)` |
| `AddPinnedPublicKeyFromCertificateFile(name)` | `PitayaClient.add_pinned_key_file(path)` |
| `ClearPinnedPublicKeys()` | `PitayaClient.clear_pinned_keys()` |
| `SkipKeyPinCheck(shouldSkip)` | `PitayaClient.skip_key_check(skip)` |
| `SetLogLevel(level)` | `PitayaClient.set_log_level(level)` |
| `SetLogFunction(fn)`, `NativeLogFunction` | `PitayaClient.poll_log()`, one time in each frame: it gives the lines, and the game calls its own function |
| `PitayaClientState` | The enum `State`, with the same numbers |
| `PitayaNetWorkState` | The enum `NetworkState`, with the same numbers |
| `PitayaLogLevel` | The enum `LogLevel`, with the same numbers |
| `PitayaConstants`: each `PcRc` | Its name in `code`, for example `"PC_RC_TIMEOUT"` |
| `PitayaConstants`: each `PcSt` and each `PcEv`, `PcWithoutTimeout`, `PitayaInternalError` | Not necessary: numbers inside of the client. A `timeout` of 0 is no limit |
| `MainQueueDispatcher`, `MainQueueDispatcherFactory`, `NullPitayaQueueDispatcher`, `IPitayaQueueDispatcher`, `QueueDispatcher`: `Create`, `Dispatch`, `ShouldThrowExceptions`, `ExceptionErrorMessage` | Not necessary: `dispatch()` and `poll()` work on the thread that calls them |
| `IPitayaClient`, `IPitayaBinding`, `PitayaBinding`, `StaticPitayaBinding`, `CreateClient` | Not necessary: a script needs no interface to put a different object in the place of the client |
| `IPitayaListener`: `OnRequestResponse`, `OnRequestError`, `OnNetworkEvent`, `OnUserDefinedPush` | Not necessary: `dispatch()` calls the functions of the game |
| `EventManager`: `AddCallBack`, `InvokeCallBack`, `InvokeErrorCallBack`, `AddOnRouteEvent`, `RemoveOnRouteEvent`, `InvokeOnEvent` | Not necessary: a part inside of the client |

The network events, with the numbers that a game for Unity sees:

| Event of `dispatch()` | Event in Unity | `network_state` | `state` |
|---|---|---|---|
| `connected` | `Connected` | 3 | 2, connected |
| `broken`, `failed` | `FailToConnect` | 2 | 1, connecting |
| `broken`, `lost` | `Disconnected`, or `Error` for a message that the client cannot read | 4 or 6 | 1, connecting |
| `closed`, `failed` | `FailToConnect` | 2 | 0, inited |
| `closed`, `lost` | `Disconnected`, or `Error` for a message that the client cannot read | 4 or 6 | 0, inited. 1 for `Error` |
| `closed`, `kicked` | `Kicked`, and directly after it `Disconnected` | 7 | 0, inited |
| `closed`, `closed` | `Disconnected` | 4 | 0, inited |

Without `reconnect`, `state` is 0 after each lost connection, also when the game did not end it: `reason` tells who did. The game called `close()`, and an
older event comes after it: `state` is the one of now, 3 (disconnecting) or 0.

## Tests

They need the library for this computer (`tools/build.sh linux`). The first one also needs the mock servers of libpitaya, and the last one Linux and
Python 3:

```bash
./run-tests.py --only-deps &
godot --headless --path godot --script test/test_pitaya_client.gd
godot --headless --path godot --script test/test_pitaya_json.gd
godot --headless --path godot --script test/test_pitaya_unity.gd
godot --headless --path godot --script test/test_pitaya_key.gd
```
