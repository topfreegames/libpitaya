extends "test_case.gd"
## Tests that a client looks at the key of the server at each connection, also when the server answers before the client waits for the answer
## (https://github.com/topfreegames/libpitaya/issues/112). It needs Linux and Python 3, and it starts its server itself.

const LIMIT := 20.0
const FIXTURES := "res://../fixtures/"
const SERVER_KEY := FIXTURES + "server/pitaya.crt"
const WRONG_KEY := FIXTURES + "ca_incorrect.crt"

var port := 0


func run() -> void:
	var python := OS.execute_with_pipe("python3", [_path("res://test/tls_server.py"), _path(FIXTURES + "server"), str(OS.get_process_id())])
	port = int((python["stdio"] as FileAccess).get_line())
	check("the server works", port > 0, true)
	if port == 0:
		return
	check("pin a wrong key", call_static(&"add_pinned_key_file", WRONG_KEY), "")
	for number in 200:
		var client := _open(number % 2 == 1)
		client.request(1, "some.route", PackedByteArray())
		check("connection %d with a wrong key" % number, await _next(client, 2), ["closed Public key from server is not pinned.", "no_answer PC_RC_RESET"])
		check("its state", await _next_state(client, constant(&"STATE_CONNECTED")), constant(&"STATE_INITED"))
	check("pin the key of the server too", call_static(&"add_pinned_key_file", SERVER_KEY), "")
	for number in 20:
		check("connection %d with the key" % number, await _next(_open(false), 1), ["connected "])
	await _test_new_try()
	(python["stdio"] as FileAccess).close()


## The key was good, and it is not good any more when the client connects again by itself.
func _test_new_try() -> void:
	var clients: Array[RefCounted] = []
	for number in 40:
		clients.append(_open(true))
	for client in clients:
		check("connected", await _next(client, 1), ["connected "])
	call_static(&"clear_pinned_keys")
	for client in clients:
		# The server ends the connection. The new tries come one after the other too.
		client.notify("some.route", PackedByteArray())
		await create_timer(0.03).timeout
	for client in clients:
		var events := await _next(client, 2)
		check("the connection broke", events[0].get_slice(" ", 0), "broken")
		check("the new try", events[1], "closed Public key from server is not pinned.")


func _path(path: String) -> String:
	return ProjectSettings.globalize_path(path)


func _open(has_reconnect: bool) -> RefCounted:
	var client: RefCounted = ClassDB.instantiate(&"PitayaClient")
	var options := {"host": "127.0.0.1", "port": port, "roots_file": FIXTURES + "myCA.pem", "connect_timeout": 10, "reconnect": has_reconnect}
	check("the options are good", client.open(options), "")
	return client


## The state of this client when it is not this one and does not change any more, or after LIMIT seconds.
func _next_state(client: RefCounted, before: int) -> int:
	var end := Time.get_ticks_msec() + int(LIMIT * 1000)
	while client.get_state() in [before, constant(&"STATE_DISCONNECTING")] and Time.get_ticks_msec() < end:
		await process_frame
	return client.get_state()


## The next events of this client, each one with its error. After LIMIT seconds the others are empty.
func _next(client: RefCounted, count: int) -> Array[String]:
	var events: Array[String] = []
	var end := Time.get_ticks_msec() + int(LIMIT * 1000)
	while events.size() < count and Time.get_ticks_msec() < end:
		client.dispatch(func(event: Dictionary) -> void: events.append("%s %s" % [event["kind"], event.get("error", event.get("code", ""))]))
		await process_frame
	while events.size() < count:
		events.append("")
	return events
