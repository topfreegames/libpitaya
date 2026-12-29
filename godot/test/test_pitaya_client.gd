extends SceneTree
## Tests PitayaClient against the mock servers of libpitaya: ./run-tests.py --only-deps
## No class name of the addon is in this file: a script loads the addon here, thus the parser does not know it.

const NotifyServer := preload("notify_server.gd")
const COMPRESSION_PORT := 4100
const KICK_PORT := 4200
const TIMEOUT_PORT := 4300
const KILL_PORT := 4500
## The port with TLS of a mock server is the next one.
const TLS := 1
const LIMIT := 20.0
## Of 4 MB each: more than both ends of a socket hold. Linux lets the buffer of the receiver grow, for example to 32 MB (`tcp_rmem`).
const LARGE_MESSAGES := 12

var failures := 0
## The server of the present case, if it is one of this test: `_frame` polls it.
var server: NotifyServer = null


func _initialize() -> void:
	if GDExtensionManager.load_extension("res://addons/pitaya/pitaya.gdextension") != GDExtensionManager.LOAD_STATUS_OK:
		quit(1)
		return
	ClassDB.class_call_static(&"PitayaClient", &"set_app", "linux", "1.0.0", "1")
	_test_options()
	await _test_request()
	await _test_requests_before_the_connection()
	await _test_kick()
	await _test_timeout()
	await _test_lost()
	await _test_notify()
	await _test_notify_order()
	await _test_notify_before_the_connection()
	await _test_notify_not_sent()
	await _test_notify_too_late()
	server = null
	print("%d failures" % failures)
	quit(mini(failures, 1))


func _test_options() -> void:
	var wrong := {
		"host": {"port": 1, "roots_file": ""},
		"port": {"host": "localhost", "port": 0, "roots_file": ""},
		"roots_file": {"host": "localhost", "port": 1},
		"connect_timeout": {"host": "localhost", "port": 1, "roots_file": "", "connect_timeout": 0},
		"user": {"host": "localhost", "port": 1, "roots_file": "", "user": "Zoe"},
	}
	for option: String in wrong:
		_check("the option %s is wrong" % option, _new_client().open(wrong[option]), option)


func _test_request() -> void:
	for tls in [0, TLS]:
		var client := _open("127.0.0.1", COMPRESSION_PORT + tls)
		_check("connected", await _next(client), {"kind": "connected"})
		client.request(7, "some.route", "{}".to_utf8_buffer())
		var body := '{"isCompressed":false}'.to_utf8_buffer()
		_check("answer", await _next(client), {"kind": "answer", "id": 7, "route": "some.route", "body": body})
		client.close()
		_check("closed", await _next(client), {"kind": "closed", "reason": "closed", "error": "", "description": ""})
		client.request(8, "some.route", PackedByteArray())
		_check("after the end", await _next(client), {"kind": "no_answer", "id": 8, "code": "PC_RC_INVALID_STATE"})


func _test_requests_before_the_connection() -> void:
	var client := _open("127.0.0.1", COMPRESSION_PORT)
	for id in [3, 1, 2]:
		client.request(id, "some.route", "{}".to_utf8_buffer())
	_check("connected first", (await _next(client))["kind"], "connected")
	for id in [3, 1, 2]:
		_check("the answers keep their order", (await _next(client))["id"], id)


func _test_kick() -> void:
	var client := _open("127.0.0.1", KICK_PORT)
	_check("connected", (await _next(client))["kind"], "connected")
	_check("kicked", (await _next(client))["reason"], "kicked")


func _test_timeout() -> void:
	var client := _open("127.0.0.1", TIMEOUT_PORT)
	client.request(1, "some.route", "{}".to_utf8_buffer(), 1)
	_check("connected", (await _next(client))["kind"], "connected")
	_check("timeout", await _next(client), {"kind": "no_answer", "id": 1, "code": "PC_RC_TIMEOUT"})


func _test_lost() -> void:
	var client := _open("127.0.0.1", KILL_PORT)
	_check("connected", (await _next(client))["kind"], "connected")
	_check("lost", (await _next(client))["reason"], "lost")


func _test_notify() -> void:
	var large := '{"text":"%s"}' % "libpitaya ".repeat(2000)
	var bodies := {
		"small": "{}".to_utf8_buffer(),
		"large": large.to_utf8_buffer(),
		"bytes": PackedByteArray([0, 255, 128, 0, 10]),
		"empty": PackedByteArray(),
	}
	for has_tls in [false, true]:
		var client := _open_own_server(has_tls)
		_check("connected", await _next(client), {"kind": "connected"})
		var expected: Array[Dictionary] = []
		for route: String in bodies:
			client.notify(route, bodies[route])
			expected.append({"type": NotifyServer.Type.NOTIFY, "route": route, "body": bodies[route]})
		await _wait_messages(bodies.size())
		_check("the server has each notify", server.messages, expected)
		await _wait(1.0)
		_check("no event for a notify that went out", client.poll(), [])


func _test_notify_order() -> void:
	var client := _open_own_server(false)
	_check("connected", await _next(client), {"kind": "connected"})
	var expected: Array[String] = []
	for number in 200:
		client.notify("some.notify", str(number).to_utf8_buffer(), 10)
		expected.append("some.notify %d" % number)
		if number % 10 == 9:
			client.request(number, "some.request", str(number).to_utf8_buffer(), 10)
			expected.append("some.request %d" % number)
		await _wait(0.02)
	for number in range(9, 200, 10):
		var answer := {"kind": "answer", "id": number, "route": "some.request", "body": PackedByteArray()}
		_check("only the answers", await _next(client), answer)
	_check("the notifies and the requests keep their order", _received(), expected)


func _test_notify_before_the_connection() -> void:
	for has_tls in [false, true]:
		var client := _open_own_server(has_tls)
		client.notify("first", "1".to_utf8_buffer())
		client.request(5, "second", "2".to_utf8_buffer())
		client.notify("third", "3".to_utf8_buffer())
		_check("connected first", await _next(client), {"kind": "connected"})
		_check("the answer", (await _next(client))["id"], 5)
		await _wait_messages(3)
		_check("the messages wait and keep their order", _received(), ["first 1", "second 2", "third 3"] as Array[String])
		_check("no other event", client.poll(), [])


func _test_notify_not_sent() -> void:
	var body := "{}".to_utf8_buffer()
	var early := _new_client()
	early.notify("some.route", body)
	early.request(4, "some.route", body)
	var refused := [_not_sent("some.route", "PC_RC_INVALID_STATE"), {"kind": "no_answer", "id": 4, "code": "PC_RC_INVALID_STATE"}]
	_check("before open()", early.poll(), refused)
	_check("one time", early.poll(), [])
	for has_tls in [false, true]:
		var client := _open_own_server(has_tls)
		server.is_reading = false
		client.notify("first", body)
		client.notify("second", body)
		client.close()
		var events: Array[Dictionary] = []
		for number in 3:
			events.append(await _next(client))
		_check("the end before the connection", events, [_not_sent("first", "PC_RC_RESET"), _not_sent("second", "PC_RC_RESET"),
				{"kind": "closed", "reason": "closed", "error": "", "description": ""}] as Array[Dictionary])
		client = _open_own_server(has_tls)
		_check("connected", await _next(client), {"kind": "connected"})
		client.close()
		_check("closed", (await _next(client))["kind"], "closed")
		client.notify("some.route", body)
		_check("after the end", await _next(client), _not_sent("some.route", "PC_RC_INVALID_STATE"))


## The server stops to read: large messages fill the socket, and a small one after them is not in time. The connection stays good.
func _test_notify_too_late() -> void:
	var client := _open_own_server(false)
	_check("connected", await _next(client), {"kind": "connected"})
	server.is_reading = false
	var random := RandomNumberGenerator.new()
	random.seed = 1
	var words := PackedInt32Array()
	words.resize(1 << 20)
	for index in words.size():
		words[index] = random.randi()
	var large := words.to_byte_array()
	for number in LARGE_MESSAGES:
		client.notify("large", large, 60)
	await _wait(0.2)
	client.notify("late", "{}".to_utf8_buffer(), 1)
	_check("not in time", await _next(client), _not_sent("late", "PC_RC_TIMEOUT"))
	server.is_reading = true
	client.request(1, "some.route", "{}".to_utf8_buffer())
	_check("the connection is good", await _next(client), {"kind": "answer", "id": 1, "route": "some.route", "body": PackedByteArray()})
	var routes := server.messages.map(func(message: Dictionary) -> String: return message["route"])
	var sent: Array[String] = []
	sent.resize(LARGE_MESSAGES)
	sent.fill("large")
	_check("the server has the large messages", routes, sent + ["some.route"])
	_check("each byte is right", server.messages.slice(0, LARGE_MESSAGES).all(func(message: Dictionary) -> bool: return message["body"] == large), true)
	_check("no other event", client.poll(), [])
	# The end of a connection whose socket is full: one event for each message that did not go out.
	server.is_reading = false
	for number in LARGE_MESSAGES:
		client.notify("large", large)
	client.notify("last", "{}".to_utf8_buffer())
	await _wait(0.2)
	client.close()
	var event := await _next(client)
	while event == _not_sent("large", "PC_RC_RESET"):
		event = await _next(client)
	_check("not sent at the end", event, _not_sent("last", "PC_RC_RESET"))
	_check("closed after it", (await _next(client))["kind"], "closed")


func _not_sent(route: String, code: String) -> Dictionary:
	return {"kind": "not_sent", "route": route, "code": code}


func _new_client() -> RefCounted:
	return ClassDB.instantiate(&"PitayaClient")


func _open(host: String, port: int) -> RefCounted:
	var client := _new_client()
	var options := {"host": host, "port": port, "roots_file": "" if port % 100 == 0 else "res://../fixtures/myCA.pem", "connect_timeout": 10}
	_check("the options are good", client.open(options), "")
	return client


## A client of a new server of this test.
func _open_own_server(has_tls: bool) -> RefCounted:
	server = NotifyServer.new(has_tls)
	var client := _new_client()
	var options := {"host": "127.0.0.1", "port": server.port, "roots_file": "res://../fixtures/myCA.pem" if has_tls else "", "connect_timeout": 10}
	_check("the options are good", client.open(options), "")
	return client


## The routes of the messages of the server with their bodies, which are short texts here.
func _received() -> Array[String]:
	var texts: Array[String] = []
	for message in server.messages:
		texts.append("%s %s" % [message["route"], (message["body"] as PackedByteArray).get_string_from_utf8()])
	return texts


func _frame() -> void:
	if server != null:
		server.poll()
	await process_frame


func _wait(seconds: float) -> void:
	var end := Time.get_ticks_msec() + int(seconds * 1000)
	while Time.get_ticks_msec() < end:
		await _frame()


func _wait_messages(count: int) -> void:
	var end := Time.get_ticks_msec() + int(LIMIT * 1000)
	while server.messages.size() < count and Time.get_ticks_msec() < end:
		await _frame()


## The next event of this client, or an empty one after LIMIT seconds.
func _next(client: RefCounted) -> Dictionary:
	var queue: Array = client.get_meta(&"events", [])
	var end := Time.get_ticks_msec() + int(LIMIT * 1000)
	while queue.is_empty() and Time.get_ticks_msec() < end:
		queue.append_array(client.poll())
		await _frame()
	var event: Dictionary = {"kind": "nothing"} if queue.is_empty() else queue.pop_front()
	client.set_meta(&"events", queue)
	return event


func _check(what: String, result: Variant, expected: Variant) -> void:
	if result != expected:
		failures += 1
		printerr("%s: %s, expected %s" % [what, result, expected])
