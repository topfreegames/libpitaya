extends "test_case.gd"
## Tests what PitayaClient has from the client for Unity: pinned keys, a new connection by itself, states, listeners, JSON and the log. Each case has
## its own servers, and no other server is necessary.

const PitayaServer := preload("pitaya_server.gd")
const LIMIT := 20.0
const ROOTS := "res://../fixtures/myCA.pem"
const SERVER_KEY := "res://../fixtures/server/pitaya.crt"
const WRONG_KEY := "res://../fixtures/ca_incorrect.crt"
const UNITY := "res://../unity/PitayaExample/Assets/Pitaya/"

## `_frame` polls them.
var servers: Array[PitayaServer] = []
## Servers whose client has its end, and how many connections each one had: no more may come. `_test_no_new_try` looks at the end.
var finished: Dictionary[PitayaServer, int] = {}
## The clients with the option reconnect: the game has them until the end.
var kept: Array[RefCounted] = []


func run() -> void:
	# The keys come first: nobody opened a connection before them.
	await _test_pinned_keys()
	await _test_states()
	await _test_reconnect()
	await _test_no_server()
	await _test_lost_handshake()
	await _test_close_at_each_moment()
	await _test_messages_between_tries()
	await _test_wrong_message()
	await _test_ends()
	await _test_close_before_the_event()
	await _test_routes()
	await _test_functions_that_change_the_client()
	_test_client_that_goes_away()
	await _test_json()
	await _test_log()
	await _test_no_new_try()
	_test_options()
	_test_readme()


func _test_pinned_keys() -> void:
	check("pin a wrong key", call_static(&"add_pinned_key_file", WRONG_KEY), "")
	await _check_key("a wrong key", false)
	check("pin the key of a text", call_static(&"add_pinned_key", FileAccess.get_file_as_string(SERVER_KEY)), "")
	await _check_key("one of two keys", true)
	call_static(&"clear_pinned_keys")
	await _check_key("no key", false)
	check("pin the key of a file", call_static(&"add_pinned_key_file", SERVER_KEY), "")
	await _check_key("the key of a file", true)
	call_static(&"clear_pinned_keys")
	call_static(&"skip_key_check", true)
	await _check_key("no check", true)
	call_static(&"skip_key_check", false)
	await _check_key("the check again", false)
	check("no file", call_static(&"add_pinned_key_file", "res://../fixtures/none.crt"), "PC_RC_NO_SUCH_FILE")
	check("a broken file", call_static(&"add_pinned_key_file", "res://../fixtures/corrupt-ca.crt"), "PC_RC_ERROR")
	check("a text that is no certificate", call_static(&"add_pinned_key", "key"), "PC_RC_ERROR")
	for number in 10:
		check("key %d" % number, call_static(&"add_pinned_key_file", WRONG_KEY), "")
	check("one key too many", call_static(&"add_pinned_key_file", SERVER_KEY), "PC_RC_ERROR")
	call_static(&"clear_pinned_keys")
	call_static(&"skip_key_check", true)


func _check_key(what: String, is_good: bool) -> void:
	var server := _new_server(true)
	server.is_reading = false
	var client := _open(server, {"reconnect": true})
	await _wait(0.3)
	server.is_reading = true
	if is_good:
		check(what, await _next(client), _connected())
		client.close()
	else:
		check(what, await _next(client), _end("closed", "failed", "Public key from server is not pinned.", &"NETWORK_FAIL_TO_CONNECT", &"STATE_INITED"))
		_finish(server)


func _test_states() -> void:
	var client: RefCounted = ClassDB.instantiate(&"PitayaClient")
	check("the state before open()", client.get_state(), constant(&"STATE_INITED"))
	check("the quality before open()", client.get_quality(), -1)
	check("the serializer before open()", client.get_serializer(), "")
	var server := _new_server(false)
	server.is_reading = false
	server.handshake["sys"]["heartbeat"] = 1
	client = _open(server)
	await _wait(0.2)
	check("the state before the handshake", client.get_state(), constant(&"STATE_CONNECTING"))
	server.is_reading = true
	check("connected", await _next(client), _connected())
	check("the state of the connection", client.get_state(), constant(&"STATE_CONNECTED"))
	check("the serializer", client.get_serializer(), "json")
	check("the quality before a heartbeat", client.get_quality(), -1)
	await _wait_until(func() -> bool: return client.get_quality() >= 0)
	check("the quality after a heartbeat", client.get_quality() >= 0, true)
	client.close()
	check("the state after close()", client.get_state() in [constant(&"STATE_DISCONNECTING"), constant(&"STATE_INITED")], true)
	check("closed", await _next(client), _end("closed", "closed", "", &"NETWORK_DISCONNECTED", &"STATE_INITED"))
	check("the state at the end", client.get_state(), constant(&"STATE_INITED"))
	check("the serializer at the end", client.get_serializer(), "json")
	var numbers := {
		&"STATE_UNKNOWN": 4, &"NETWORK_CLOSED": 0, &"NETWORK_CONNECTING": 1, &"NETWORK_FAIL_TO_CONNECT": 2, &"NETWORK_CONNECTED": 3,
		&"NETWORK_DISCONNECTED": 4, &"NETWORK_TIMEOUT": 5, &"NETWORK_ERROR": 6, &"NETWORK_KICKED": 7, &"STATE_INITED": 0, &"STATE_CONNECTING": 1,
		&"STATE_CONNECTED": 2, &"STATE_DISCONNECTING": 3, &"LOG_DEBUG": 0, &"LOG_INFO": 1, &"LOG_WARN": 2, &"LOG_ERROR": 3, &"LOG_DISABLE": 4,
	}
	for name: StringName in numbers:
		check(name, constant(name), numbers[name])


func _test_reconnect() -> void:
	for has_tls: bool in [false, true]:
		var server := _new_server(has_tls)
		var client := _open(server, {"reconnect": true})
		check("connected", await _next(client), _connected())
		for number in 2:
			server.is_reading = false
			client.request(number, "some.route", "1".to_utf8_buffer())
			await _wait(0.1)
			server.drop()
			server.is_reading = true
			var event := await _next(client)
			check("the connection broke", [event["kind"], event["reason"], event["network_state"]], ["broken", "lost", constant(&"NETWORK_DISCONNECTED")])
			check("its state", event["state"], constant(&"STATE_CONNECTING"))
			check("the open request", await _next(client), {"kind": "no_answer", "id": number, "code": "PC_RC_RESET"})
			check("the client has the same state", client.get_state(), constant(&"STATE_CONNECTING"))
			check("connected again", await _next(client), _connected())
			client.request(10 + number, "some.route", "2".to_utf8_buffer())
			check("an answer", (await _next(client))["id"], 10 + number)
		check("each connection of the client", server.connections, 3)
		client.close()
		check("closed", await _next(client), _end("closed", "closed", "", &"NETWORK_DISCONNECTED", &"STATE_INITED"))
		_finish(server)


func _test_no_server() -> void:
	var server := _new_server(false)
	server.stop()
	var client := _open(server, {"reconnect": true})
	for number in 2:
		var event := await _next(client)
		check("no server", [event["kind"], event["reason"], event["error"]], ["broken", "failed", "Connect Error"])
		check("its states", [event["network_state"], event["state"]], [constant(&"NETWORK_FAIL_TO_CONNECT"), constant(&"STATE_CONNECTING")])
		await _wait(0.1)
		check("the client has the same state", client.get_state(), constant(&"STATE_CONNECTING"))
	client.close()
	check("closed between two tries", await _next(client), _end("closed", "closed", "", &"NETWORK_DISCONNECTED", &"STATE_INITED"))
	server.start()
	_finish(server)
	# The same while the client connects.
	server = _new_server(false)
	server.is_reading = false
	client = _open(server, {"reconnect": true})
	await _wait(0.2)
	client.close()
	check("closed while it connects", await _next(client), _end("closed", "closed", "", &"NETWORK_DISCONNECTED", &"STATE_INITED"))
	server.is_reading = true
	await _wait(0.2)
	_finish(server)


func _test_lost_handshake() -> void:
	for has_tls: bool in [false, true]:
		var server := _new_server(has_tls)
		server.lost_handshakes = 1
		var client := _open(server, {"reconnect": true})
		var event := await _next(client)
		check("no answer to the handshake", [event["kind"], event["reason"], event["error"]], ["broken", "failed", "Failed to complete pitaya connection"])
		check("its states", [event["network_state"], event["state"]], [constant(&"NETWORK_FAIL_TO_CONNECT"), constant(&"STATE_CONNECTING")])
		check("connected with the next try", await _next(client), _connected())
		client.close()


## The answer of the handshake comes while the game closes the connection.
func _test_close_at_each_moment() -> void:
	for number in 200:
		var server := _new_server(false)
		var client := _open(server, {"reconnect": true})
		OS.delay_msec(2)
		# It takes the connection, reads the handshake and answers it.
		server.poll()
		OS.delay_usec(number * 2)
		client.close()
		OS.delay_msec(1)
		var kinds := _take(client).map(func(event: Dictionary) -> String: return event["kind"])
		check("one end, and nothing after it", [kinds.count("closed"), kinds.back()], [1, "closed"])
		servers.erase(server)


func _test_messages_between_tries() -> void:
	var body := "{}".to_utf8_buffer()
	var server := _new_server(false)
	var client := _open(server, {"reconnect": true})
	check("connected", await _next(client), _connected())
	server.stop()
	check("the connection broke", (await _next(client))["kind"], "broken")
	client.request(1, "some.route", body)
	client.notify("some.notify", body)
	check("the next try fails", (await _next(client))["reason"], "failed")
	check("the request ends with it", await _next(client), {"kind": "no_answer", "id": 1, "code": "PC_RC_RESET"})
	check("the notify too", await _next(client), {"kind": "not_sent", "route": "some.notify", "code": "PC_RC_RESET"})
	# The server takes the connection, and it does not answer the handshake.
	server.is_reading = false
	server.start()
	client.request(2, "some.route", body, 1)
	client.notify("some.notify", body, 1)
	client.request(3, "some.route", body, 60)
	client.request(4, "some.route", body)
	var start := Time.get_ticks_msec()
	check("the time of a request", await _next(client), {"kind": "no_answer", "id": 2, "code": "PC_RC_TIMEOUT"})
	check("the time of a notify", await _next(client), {"kind": "not_sent", "route": "some.notify", "code": "PC_RC_TIMEOUT"})
	check("it counts from the call", Time.get_ticks_msec() - start < 2000, true)
	server.is_reading = true
	check("connected again", await _next(client), _connected())
	for id: int in [3, 4]:
		check("the others wait", await _next(client), {"kind": "answer", "id": id, "route": "some.route", "body": body})
	# A part of the time goes by before the connection, and the rest after it: libpitaya looks each 2 seconds.
	server.drop()
	check("the connection broke", (await _next(client))["kind"], "broken")
	server.is_reading = false
	client.request(5, "some.route", body, 4)
	start = Time.get_ticks_msec()
	await _wait(3.0)
	server.is_answering = false
	server.is_reading = true
	check("connected again", await _next(client), _connected())
	check("the time after the connection", await _next(client), {"kind": "no_answer", "id": 5, "code": "PC_RC_TIMEOUT"})
	check("it counts from the call too", Time.get_ticks_msec() - start < 8000, true)
	client.close()


func _test_wrong_message() -> void:
	for has_reconnect: bool in [true, false]:
		var server := _new_server(false)
		var client := _open(server, {"reconnect": has_reconnect})
		check("connected", await _next(client), _connected())
		server.send_wrong_message()
		var kind := "broken" if has_reconnect else "closed"
		check("a wrong message", await _next(client), _end(kind, "lost", "Decode Error", &"NETWORK_ERROR", &"STATE_CONNECTING"))
		await _wait(0.1)
		check("the client has the same state", client.get_state(), constant(&"STATE_CONNECTING"))
		if has_reconnect:
			server.drop()
			check("connected again", await _next(client), _connected())
		client.close()


## The ends with no new try, also with the option.
func _test_ends() -> void:
	for has_reconnect: bool in [true, false]:
		var server := _new_server(false)
		var client := _open(server, {"reconnect": has_reconnect})
		check("connected", await _next(client), _connected())
		server.kick()
		await _check_end(client, server, _end("closed", "kicked", "", &"NETWORK_KICKED", &"STATE_INITED"))
		server = _new_server(false)
		server.handshake["code"] = 500
		client = _open(server, {"reconnect": has_reconnect})
		await _check_end(client, server, _end("closed", "failed", "Handshake Error", &"NETWORK_FAIL_TO_CONNECT", &"STATE_INITED"))
		server = _new_server(false)
		client = _open(server, {"reconnect": has_reconnect, "roots_file": ROOTS, "connect_timeout": 3})
		await _wait_until(func() -> bool: return server.connections == 1)
		server.send_text("a server with no TLS")
		await _check_end(client, server, _end("closed", "failed", "TLS Handshake Error", &"NETWORK_FAIL_TO_CONNECT", &"STATE_INITED"))
	# Only without the option.
	var lost := _new_server(false)
	var last := _open(lost)
	check("connected", await _next(last), _connected())
	lost.drop()
	var event := await _next(last)
	check("lost", [event["kind"], event["reason"], event["network_state"], event["state"]],
			["closed", "lost", constant(&"NETWORK_DISCONNECTED"), constant(&"STATE_INITED")])
	check("the client has the same state", last.get_state(), constant(&"STATE_INITED"))
	_finish(lost)


func _check_end(client: RefCounted, server: PitayaServer, expected: Dictionary) -> void:
	check("the end", await _next(client), expected)
	await _wait(0.1)
	check("the client has the same state", client.get_state(), expected["state"])
	check("nothing comes after it", _take(client), [] as Array[Dictionary])
	_finish(server)


## The game closes the connection, and an older event waits.
func _test_close_before_the_event() -> void:
	for has_reconnect: bool in [true, false]:
		var server := _new_server(false)
		var client := _open(server, {"reconnect": has_reconnect})
		check("connected", await _next(client), _connected())
		server.drop()
		await _wait(0.3)
		client.close()
		var event := await _next(client)
		check("the older event", event["reason"], "lost")
		check("the game ended it", event["state"], constant(&"STATE_INITED"))
	# The old form of the events has no new key.
	var old_server := _new_server(false)
	var old_client := _open(old_server)
	await _wait_until(func() -> bool: return old_client.get_state() == constant(&"STATE_CONNECTED"))
	await _wait(0.1)
	check("connected in poll()", old_client.poll(), [{"kind": "connected"}])
	old_client.close()
	await _wait(0.1)
	check("closed in poll()", old_client.poll(), [{"kind": "closed", "reason": "closed", "error": "", "description": ""}])


func _test_routes() -> void:
	var calls: Array[String] = []
	var server := _new_server(false)
	var client := _open(server)
	client.on_route("chat", func(body: PackedByteArray) -> void: calls.append("first " + body.get_string_from_utf8()))
	client.on_route("chat", func(body: PackedByteArray) -> void: calls.append("second " + body.get_string_from_utf8()))
	client.on_route("room", func(body: PackedByteArray) -> void: calls.append("room " + body.get_string_from_utf8()))
	var on_event := func(event: Dictionary) -> void: calls.append("%s %s" % [event["kind"], event.get("id", "")])
	check("connected", await _next(client), _connected())
	client.request(1, "some.route", "{}".to_utf8_buffer())
	await _wait_until(func() -> bool: return server.messages.size() == 1)
	server.push("chat", "1".to_utf8_buffer())
	server.push("nobody", "2".to_utf8_buffer())
	server.push("room", "3".to_utf8_buffer())
	client.request(2, "some.route", "{}".to_utf8_buffer())
	await _wait_until(func() -> bool: return server.messages.size() == 2)
	await _wait(0.3)
	client.dispatch(on_event)
	check("all in their order", calls, ["answer 1", "first 1", "second 1", "room 3", "answer 2"] as Array[String])
	calls.clear()
	client.off_route("chat")
	server.push("chat", "4".to_utf8_buffer())
	server.push("room", "5".to_utf8_buffer())
	await _wait(0.3)
	client.dispatch(on_event)
	check("one route has no listener any more", calls, ["room 5"] as Array[String])
	calls.clear()
	client.off_all_routes()
	server.push("room", "6".to_utf8_buffer())
	await _wait(0.3)
	client.dispatch(on_event)
	check("no route has one", calls, [] as Array[String])
	server.push("room", "7".to_utf8_buffer())
	await _wait(0.3)
	check("poll() gives a push", client.poll(), [{"kind": "push", "route": "room", "body": "7".to_utf8_buffer()}])
	client.close()


func _test_functions_that_change_the_client() -> void:
	var calls: Array[String] = []
	var server := _new_server(false)
	var clients: Array[RefCounted] = [_open(server)]
	check("connected", await _next(clients[0]), _connected())
	# A listener takes itself and the next one away: the present push still goes to both.
	clients[0].on_route("chat", func(_body: PackedByteArray) -> void:
		calls.append("first")
		clients[0].off_route("chat")
	)
	clients[0].on_route("chat", func(_body: PackedByteArray) -> void: calls.append("second"))
	server.push("chat", "1".to_utf8_buffer())
	server.push("chat", "2".to_utf8_buffer())
	await _wait(0.3)
	check("no other event", _take(clients[0]), [] as Array[Dictionary])
	check("the listeners of the first push", calls, ["first", "second"] as Array[String])
	# A listener adds one: it comes with the next push.
	clients[0].on_route("chat", func(_body: PackedByteArray) -> void:
		calls.append("old")
		clients[0].on_route("chat", func(_next_body: PackedByteArray) -> void: calls.append("new"))
	)
	calls.clear()
	server.push("chat", "1".to_utf8_buffer())
	server.push("chat", "2".to_utf8_buffer())
	await _wait(0.3)
	check("no other event", _take(clients[0]), [] as Array[Dictionary])
	check("the listeners of two pushes", calls, ["old", "old", "new"] as Array[String])
	clients[0].off_all_routes()
	# dispatch() in dispatch() does nothing.
	clients[0].on_route("chat", func(body: PackedByteArray) -> void:
		calls.append("begin " + body.get_string_from_utf8())
		Engine.print_error_messages = false
		clients[0].dispatch(func(_event: Dictionary) -> void: calls.append("inside"))
		Engine.print_error_messages = true
		calls.append("end " + body.get_string_from_utf8())
	)
	calls.clear()
	server.push("chat", "3".to_utf8_buffer())
	server.push("chat", "4".to_utf8_buffer())
	await _wait(0.3)
	check("no other event", _take(clients[0]), [] as Array[Dictionary])
	check("one after the other", calls, ["begin 3", "end 3", "begin 4", "end 4"] as Array[String])
	# A new request for each one that gets no answer: its event comes with the next call.
	clients[0].close()
	check("closed", (await _next(clients[0]))["kind"], "closed")
	calls.clear()
	clients[0].request(1, "some.route", PackedByteArray())
	var ask_again := func(event: Dictionary) -> void:
		calls.append(event["code"])
		clients[0].request(1, "some.route", PackedByteArray())
	for number in 3:
		clients[0].dispatch(ask_again)
	check("one event in each call", calls, ["PC_RC_INVALID_STATE", "PC_RC_INVALID_STATE", "PC_RC_INVALID_STATE"] as Array[String])
	# The listener has the list, and the list has the client.
	clients.clear()


## A function forgets the client, and nobody else has it: it lives until its dispatch() is ready.
func _test_client_that_goes_away() -> void:
	var clients: Array[RefCounted] = []
	var parts := _add_client(clients)
	var reference: WeakRef = parts[1]
	var ids: Array[int] = []
	var forget := func(event: Dictionary) -> void:
		clients.clear()
		if reference.get_ref() != null:
			ids.append(event["id"])
	(parts[0] as Callable).call(forget)
	check("the events of a client that nobody has", ids, [1, 2] as Array[int])
	check("it goes away after them", reference.get_ref() == null, true)


## A client with two events, its dispatch() and a weak reference to it. A function of its own, because a variable keeps the client.
func _add_client(clients: Array[RefCounted]) -> Array:
	var client: RefCounted = ClassDB.instantiate(&"PitayaClient")
	client.request(1, "some.route", PackedByteArray())
	client.request(2, "some.route", PackedByteArray())
	clients.append(client)
	return [Callable(client, &"dispatch"), weakref(client)]


func _test_json() -> void:
	var message := {"id": 9007199254740993, "name": "Zoë", "items": [1, 2.5, null], "b": true, "a": {}}
	var json: PackedByteArray = call_static(&"encode_json", message)
	var server := _new_server(false)
	var refusal := {"code": "PIT-404", "msg": "no such room", "metadata": {"room": "7"}}
	server.errors["refused.route"] = call_static(&"encode_json", refusal)
	var client := _open(server)
	check("connected", await _next(client), _connected())
	client.request(1, "some.route", json)
	var answer: Dictionary = call_static(&"decode_json", (await _next(client))["body"])
	check("the answer of a request", answer, message)
	check("the order of its keys", answer.keys(), message.keys())
	client.notify("some.notify", json)
	await _wait_until(func() -> bool: return server.messages.size() == 2)
	check("a notify", call_static(&"decode_json", server.messages[1]["body"]), message)
	var pushes: Array[Dictionary] = []
	client.on_route("some.push", func(body: PackedByteArray) -> void: pushes.append(call_static(&"decode_json", body)))
	server.push("some.push", json)
	await _wait(0.3)
	check("only the listener gets a push", _take(client), [] as Array[Dictionary])
	check("a push", pushes, [message] as Array[Dictionary])
	client.request(2, "refused.route", json)
	var event := await _next(client)
	check("refused", [event["kind"], event["id"]], ["refused", 2])
	check("its error in JSON", call_static(&"decode_error", event["body"], client.get_serializer()), refusal)
	client.close()
	server = _new_server(false)
	server.handshake["sys"]["serializer"] = "protobuf"
	# Error {code: "PIT-404", msg: "no such room", metadata: {"room": "7"}} of error.proto.
	server.errors["refused.route"] = "\u000a\u0007PIT-404\u0012\u000cno such room\u001a\u0009\u000a\u0004room\u0012\u00017".to_utf8_buffer()
	client = _open(server)
	check("connected", await _next(client), _connected())
	check("the serializer", client.get_serializer(), "protobuf")
	client.request(3, "refused.route", PackedByteArray())
	event = await _next(client)
	check("its error in Protobuf", call_static(&"decode_error", event["body"], client.get_serializer()), refusal)
	client.close()


func _test_log() -> void:
	check("no line before a level", call_static(&"poll_log"), [])
	var server := _new_server(false)
	call_static(&"set_log_level", constant(&"LOG_INFO"))
	var client := _open(server)
	check("connected", await _next(client), _connected())
	var lines: Array = call_static(&"poll_log")
	var texts := lines.map(func(line: Dictionary) -> String: return line["text"])
	check("the line of the handshake", "tcp__on_handshake_resp - handshake ok" in texts, true)
	check("no line below the level", lines.all(func(line: Dictionary) -> bool: return line["level"] >= constant(&"LOG_INFO")), true)
	call_static(&"set_log_level", constant(&"LOG_DEBUG"))
	for number in 200:
		client.request(number, "some.route", "{}".to_utf8_buffer())
		await _frame()
	await _wait(0.3)
	check("200 answers", _take(client).size(), 200)
	lines = call_static(&"poll_log")
	check("the newest lines", lines.size(), 1000)
	call_static(&"set_log_level", constant(&"LOG_DISABLE"))
	call_static(&"poll_log")
	client.close()
	check("closed", (await _next(client))["kind"], "closed")
	check("no line after the level", call_static(&"poll_log"), [])


## A new try comes at the latest after 2 seconds.
func _test_no_new_try() -> void:
	check("the servers", finished.size() >= 10, true)
	await _wait(4.0)
	for server in finished:
		check("no new connection", server.connections, finished[server])


func _test_options() -> void:
	var options := {"host": "localhost", "port": 1, "roots_file": "", "reconnect": 1}
	check("the option reconnect is wrong", ClassDB.instantiate(&"PitayaClient").open(options), "reconnect")


## Each public name of the client for Unity is in the first column of the table.
func _test_readme() -> void:
	var words := RegEx.create_from_string("\\w+")
	var known: Dictionary[String, bool] = {}
	for row in FileAccess.get_file_as_string("res://README.md").split("\n"):
		if row.begins_with("| "):
			for word in words.search_all(row.get_slice("|", 1)):
				known[word.get_string()] = true
	var member := RegEx.create_from_string("(?m)^\\s*public (?:[\\w.\\[\\]]+(?:<[^>(]*>+)? )*(\\w+)(?:<[\\w, ]+>)?\\s*(?:[({;=:]|$)")
	var count := 0
	for file: String in ["PitayaClient", "PitayaBinding", "PitayaConstants", "EventManager", "IPitayaClient", "IPitayaQueueDispatcher",
			"IPitayaSerializer", "ISerializerFactory", "JsonSerializer", "LegacyJsonSerializer", "ProtobufSerializer", "MainQueueDispatcher"]:
		var code := FileAccess.get_file_as_string(UNITY + file + ".cs")
		# The two structs that are not public.
		code = RegEx.create_from_string("internal struct \\w+\\s*\\{[^}]*\\}").sub(code, "", true)
		for found in member.search_all(code):
			var name := found.get_string(1)
			# One row for all codes, one for all states and one for all events.
			if file == "PitayaConstants" and name.substr(0, 4) in ["PcRc", "PcSt", "PcEv"]:
				name = name.substr(0, 4)
			check("the README has %s of %s.cs" % [name, file], known.has(name), true)
			count += 1
	check("the names of the client for Unity", count > 100, true)


func _connected() -> Dictionary:
	return {"kind": "connected", "network_state": constant(&"NETWORK_CONNECTED"), "state": constant(&"STATE_CONNECTED")}


func _end(kind: String, reason: String, error: String, network_state: StringName, state: StringName) -> Dictionary:
	return {"kind": kind, "reason": reason, "error": error, "description": "", "network_state": constant(network_state), "state": constant(state)}


func _new_server(has_tls: bool) -> PitayaServer:
	var server := PitayaServer.new(has_tls)
	servers.append(server)
	return server


func _open(server: PitayaServer, options := {}) -> RefCounted:
	var client: RefCounted = ClassDB.instantiate(&"PitayaClient")
	var all := {"host": "127.0.0.1", "port": server.port, "roots_file": ROOTS if server.has_tls() else "", "connect_timeout": 10}
	all.merge(options, true)
	check("the options are good", client.open(all), "")
	if all.get("reconnect", false):
		kept.append(client)
	return client


func _finish(server: PitayaServer) -> void:
	finished[server] = server.connections


func _frame() -> void:
	for server in servers:
		server.poll()
	await process_frame


func _wait(seconds: float) -> void:
	var end := Time.get_ticks_msec() + int(seconds * 1000)
	while Time.get_ticks_msec() < end:
		await _frame()


func _wait_until(is_ready: Callable) -> void:
	var end := Time.get_ticks_msec() + int(LIMIT * 1000)
	while not is_ready.call() and Time.get_ticks_msec() < end:
		await _frame()


## All events that wait now.
func _take(client: RefCounted) -> Array[Dictionary]:
	var events: Array[Dictionary] = []
	client.dispatch(func(event: Dictionary) -> void: events.append(event))
	return events


## The next event of this client, or an empty one after LIMIT seconds.
func _next(client: RefCounted) -> Dictionary:
	var queue: Array = client.get_meta(&"events", [])
	var end := Time.get_ticks_msec() + int(LIMIT * 1000)
	while queue.is_empty() and Time.get_ticks_msec() < end:
		queue.append_array(_take(client))
		await _frame()
	var event: Dictionary = {"kind": "nothing", "reason": "", "network_state": -1, "state": -1, "error": "", "id": -1, "body": PackedByteArray()} \
			if queue.is_empty() else queue.pop_front()
	client.set_meta(&"events", queue)
	return event
