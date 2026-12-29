extends SceneTree
## Tests PitayaClient against the mock servers of libpitaya: ./run-tests.py --only-deps
## No class name of the addon is in this file: a script loads the addon here, thus the parser does not know it.

const COMPRESSION_PORT := 4100
const KICK_PORT := 4200
const TIMEOUT_PORT := 4300
const KILL_PORT := 4500
const MALFORMED_PORT := 4600
## The port with TLS of a mock server is the next one.
const TLS := 1
const LIMIT := 20.0

var failures := 0


func _initialize() -> void:
	if GDExtensionManager.load_extension("res://addons/pitaya/pitaya.gdextension") != GDExtensionManager.LOAD_STATUS_OK:
		quit(1)
		return
	ClassDB.class_call_static(&"PitayaClient", &"set_app", "linux", "1.0.0", "1")
	_test_options()
	await _test_request()
	await _test_requests_before_the_connection()
	await _test_verify_host()
	await _test_kick()
	await _test_timeout()
	await _test_lost()
	await _test_malformed_messages()
	print("%d failures" % failures)
	quit(mini(failures, 1))


func _test_options() -> void:
	var wrong := {
		"host": {"port": 1, "roots_file": ""},
		"port": {"host": "localhost", "port": 0, "roots_file": ""},
		"roots_file": {"host": "localhost", "port": 1},
		"connect_timeout": {"host": "localhost", "port": 1, "roots_file": "", "connect_timeout": 0},
		"verify_host": {"host": "localhost", "port": 1, "roots_file": "", "verify_host": 1},
		"user": {"host": "localhost", "port": 1, "roots_file": "", "user": "Zoe"},
	}
	for option: String in wrong:
		_check("the option %s is wrong" % option, _new_client().open(wrong[option]), option)


func _test_request() -> void:
	for tls in [0, TLS]:
		var client := _open("localhost", COMPRESSION_PORT + tls)
		_check("connected", await _next(client), {"kind": "connected"})
		client.request(7, "some.route", "{}".to_utf8_buffer())
		var body := '{"isCompressed":false}'.to_utf8_buffer()
		_check("answer", await _next(client), {"kind": "answer", "id": 7, "route": "some.route", "body": body})
		client.close()
		_check("closed", await _next(client), {"kind": "closed", "reason": "closed", "error": "", "description": ""})
		client.request(8, "some.route", PackedByteArray())
		_check("after the end", await _next(client), {"kind": "no_answer", "id": 8, "code": "PC_RC_INVALID_STATE"})


func _test_requests_before_the_connection() -> void:
	var client := _open("localhost", COMPRESSION_PORT)
	for id in [3, 1, 2]:
		client.request(id, "some.route", "{}".to_utf8_buffer())
	_check("connected first", (await _next(client))["kind"], "connected")
	for id in [3, 1, 2]:
		_check("the answers keep their order", (await _next(client))["id"], id)


## The certificate is for "localhost", and for no IP address.
func _test_verify_host() -> void:
	_check("the right host", (await _next(_open("localhost", COMPRESSION_PORT + TLS, {"verify_host": true})))["kind"], "connected")
	_check("no check", (await _next(_open("127.0.0.1", COMPRESSION_PORT + TLS)))["kind"], "connected")
	_check("a different host", await _next(_open("127.0.0.1", COMPRESSION_PORT + TLS, {"verify_host": true})),
			{"kind": "closed", "reason": "failed", "error": "TLS Handshake Error", "description": ""})


func _test_kick() -> void:
	var client := _open("localhost", KICK_PORT)
	_check("connected", (await _next(client))["kind"], "connected")
	_check("kicked", (await _next(client))["reason"], "kicked")


func _test_timeout() -> void:
	var client := _open("localhost", TIMEOUT_PORT)
	client.request(1, "some.route", "{}".to_utf8_buffer(), 1)
	_check("connected", (await _next(client))["kind"], "connected")
	_check("timeout", await _next(client), {"kind": "no_answer", "id": 1, "code": "PC_RC_TIMEOUT"})


func _test_lost() -> void:
	var client := _open("localhost", KILL_PORT)
	_check("connected", (await _next(client))["kind"], "connected")
	_check("lost", (await _next(client))["reason"], "lost")


func _test_malformed_messages() -> void:
	for route: String in ["response.broken_compression", "push.broken_compression", "push.unknown_route_code", "push.route_too_long"]:
		for tls in [0, TLS]:
			var client := _open("localhost", MALFORMED_PORT + tls)
			client.request(1, route, "{}".to_utf8_buffer())
			_check("connected", (await _next(client))["kind"], "connected")
			_check(route, await _next(client), {"kind": "closed", "reason": "lost", "error": "Decode Error", "description": ""})
			_check("the open request", await _next(client), {"kind": "no_answer", "id": 1, "code": "PC_RC_RESET"})


func _new_client() -> RefCounted:
	return ClassDB.instantiate(&"PitayaClient")


func _open(host: String, port: int, more := {}) -> RefCounted:
	var client := _new_client()
	var options := {"host": host, "port": port, "roots_file": "" if port % 100 == 0 else "res://../fixtures/myCA.pem", "connect_timeout": 10}
	options.merge(more)
	_check("the options are good", client.open(options), "")
	return client


## The next event of this client, or an empty one after LIMIT seconds.
func _next(client: RefCounted) -> Dictionary:
	var queue: Array = client.get_meta(&"events", [])
	var end := Time.get_ticks_msec() + int(LIMIT * 1000)
	while queue.is_empty() and Time.get_ticks_msec() < end:
		queue.append_array(client.poll())
		await process_frame
	var event: Dictionary = {"kind": "nothing"} if queue.is_empty() else queue.pop_front()
	client.set_meta(&"events", queue)
	return event


func _check(what: String, result: Variant, expected: Variant) -> void:
	if result != expected:
		failures += 1
		printerr("%s: %s, expected %s" % [what, result, expected])
