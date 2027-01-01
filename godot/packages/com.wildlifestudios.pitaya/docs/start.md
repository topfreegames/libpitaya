# Start

One object is one connection. libpitaya works on a thread of its own, and the functions of the game run on the main thread, one time in each frame.

```gdscript
extends Node

var _client := PitayaClient.new()


func _ready() -> void:
	_client.network_state_changed.connect(_on_network_state_changed)
	_client.on_route("room.chat", _on_chat)
	_client.connect_to_host("localhost", 3251)


func _on_network_state_changed(state: PitayaClient.NetworkState, error: PitayaNetworkError) -> void:
	match state:
		PitayaClient.NETWORK_STATE_CONNECTED:
			_client.request("room.join", JSON.stringify({"name": "Zoe"}).to_utf8_buffer(), _on_joined, _on_error, 15)
			_client.notify("room.ready", "{}".to_utf8_buffer())
		PitayaClient.NETWORK_STATE_FAIL_TO_CONNECT, PitayaClient.NETWORK_STATE_DISCONNECTED, PitayaClient.NETWORK_STATE_ERROR:
			if error != null:
				print(error.error, " ", error.description)


func _on_joined(body: PackedByteArray) -> void:
	print(JSON.parse_string(body.get_string_from_utf8()))


func _on_chat(body: PackedByteArray) -> void:
	print(body.get_string_from_utf8())


func _on_error(error: PitayaError) -> void:
	print(error.code, " ", error.msg)
```

## The body of a message

The body is bytes. `client.serializer` tells what the server wants: `json` or `protobuf`. For JSON, use the class `JSON` of Godot. It reads each number as a `float`.
For Protocol Buffers, use the library of your game.

## What you must know

- **Send only after `NETWORK_STATE_CONNECTED`.** libpitaya refuses a message directly after `connect_to_host()`: it fails with `PC_RC_INVALID_STATE`, and the error comes in the
  next frame. The `timeout` of a message starts when you call `request()` or `notify()`, so a message that your game holds until the connection is ready needs a limit in your
  game.
- **Call `on_route()` before `connect_to_host()`.** A message of the server whose route has no action when it comes is lost, with no line in the log. This is the same in Unity.
- **The times are not exact.** libpitaya looks each 2 seconds for a request whose time ended.
- **After an error, look at `error.not_sent` before you send again.** If it is `true`, no part of the message left the device. If it is `false`, the server can have the
  message: for example, the connection ended before the answer (`PC_RC_RESET`).
- **The order at the end of a connection.** After `disconnect_from_host()`, the errors of the requests with no answer come first, and then `NETWORK_STATE_DISCONNECTED`. When the
  connection is lost, or at a kick, the state comes first. This is the same in Unity.
- **The server tells the time between two heartbeats, in whole seconds.** With less than 1, there are no heartbeats, and libpitaya does not find a dead connection with them.
- **Set each option before the first `connect_to_host()`.** For a different option, make a new object.
- **Connect again yourself, or set `enable_reconnect`.** It is off, as in the client for Unity. With it, `reconnect_started` and `reconnect_failed` tell what libpitaya
  does.
- **The game can let the object go at each time.** It does not wait for the network.
- **A message of the server with an empty body does not come.** libpitaya drops it. Let the server send `{}`.
- **While an app is in the background, its frames stop**, so no function of the game runs. libpitaya can find later that the connection ended.

## A thread of your own

Set `auto_poll` to `false`, and call `poll()`. Make the object, call it and let it go on this one thread. Its functions then run there too.

## From C++ and Rust

A GDExtension has no types for the classes of a different one, so use the class by its name: `ClassDB.instantiate("PitayaClient")` gives the object. Call its functions
with `call()`, and read its properties with `get()`. An error comes as an object too. In godot-rust, this is `ClassDb::singleton().instantiate("PitayaClient")`.

A static function has `ClassDB.class_call_static("PitayaClient", "set_log_level", 1)`, and a constant has
`ClassDB.class_get_integer_constant("PitayaClient", "NETWORK_STATE_CONNECTED")`.

## The log

```gdscript
PitayaClient.set_log_level(PitayaClient.LOG_LEVEL_INFO)
```

The log is off at the start. Its lines can have the address of the server and the routes, so do not turn it on in the app for the players.
