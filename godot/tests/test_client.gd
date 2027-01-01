extends Node
## Tests PitayaClient with a server on this computer. It ends the app with the exit code 1 after a failure.

const Server := preload("res://example/server.gd")
const LIMIT_SECONDS := 15.0
const CERTIFICATE := "user://server.crt"

var _failures := 0
var _case := ""
var _server: Server = null
# One certificate for all tests: libpitaya keeps each one that it gets, and two of them with one name do not work together.
var _tls_options: TLSOptions = null
# What the present client told, in its sequence: the name of the signal or of the action, and its values.
var _told: Array[Array] = []


func _ready() -> void:
	for method in get_method_list():
		_case = method["name"]
		if _case.begins_with("_test_"):
			_told.clear()
			@warning_ignore("redundant_await")
			await call(_case)
			if _server != null:
				_server.stop()
				_server = null
	# The app ends during a search for an address.
	var client := _new_client()
	client.connect_to_host("nobody.invalid", 1)
	print("%d failures" % _failures)
	get_tree().quit(mini(_failures, 1))


func _process(_delta: float) -> void:
	if _server != null:
		_server.poll()


func _test_options() -> void:
	var client := PitayaClient.new()
	_check("the state at the start", client.state, PitayaClient.STATE_INITED)
	_check("the quality at the start", client.quality, -1)
	_check("the serializer at the start", client.serializer, "")
	_check("the time of a connection", client.connection_timeout, 30)
	_check("no reconnection", client.enable_reconnect, false)
	_check("no TLS", client.enable_tls, false)
	_check("the compression", client.disable_compression, false)
	_check("the version", PitayaClient.get_lib_version(), _version())


func _test_auto_poll() -> void:
	_start_server()
	var client := _new_client()
	client.auto_poll = false
	client.connect_to_host("127.0.0.1", _server.port)
	await _wait(0.3)
	_check("no poll()", _told, [])
	client.auto_poll = true
	await _wait_for(1)
	_check("the game turned it on", _told, [["network", PitayaClient.NETWORK_STATE_CONNECTED, null]])
	client.auto_poll = false
	_server.push("room.end", "{}".to_utf8_buffer())
	client.on_route("room.end", _on_push.bind("end"))
	await _wait(0.3)
	_check("the game turned it off", _told.size(), 1)
	client.poll()
	_check("its own poll()", _told.size(), 2)


# Before each test that calls update_client_info().
func _test_client_info() -> void:
	_start_server()
	var client := _new_client()
	await _connect(client)
	var platforms := {"Android": "android", "iOS": "ios", "macOS": "mac", "Linux": "linux", "Windows": "windows"}
	# On a phone, the values of export_presets.cfg.
	var is_phone := OS.has_feature("mobile")
	_check("the app", _server.client_handshake, {"sys": {"platform": platforms[OS.get_name()], "clientBuildNumber": "42" if is_phone else "1",
			"clientVersion": "1.2.3" if is_phone else "1.0.0", "libVersion": _version()}})


func _test_connect_and_disconnect() -> void:
	for has_tls: bool in [false, true]:
		_start_server(has_tls)
		var client := _new_client(has_tls)
		_check("connect", client.connect_to_host("127.0.0.1", _server.port), OK)
		await _wait_for(1)
		_check("connected", _told, [["network", PitayaClient.NETWORK_STATE_CONNECTED, null]])
		_check("the state", client.state, PitayaClient.STATE_CONNECTED)
		_check("the serializer", client.serializer, "json")
		client.disconnect_from_host()
		await _wait_for(2)
		_check("disconnected", _told.back(), ["network", PitayaClient.NETWORK_STATE_DISCONNECTED, null])
		_check("the state after it", client.state, PitayaClient.STATE_INITED)
		_told.clear()
		client.connect_to_host("127.0.0.1", _server.port)
		await _wait_for(1)
		_check("connected again with the same object", _told, [["network", PitayaClient.NETWORK_STATE_CONNECTED, null]])
		_server.stop()
		_told.clear()


func _test_handshake() -> void:
	_start_server()
	PitayaClient.update_client_info("platform", "77", "1.2.3")
	var client := _new_client()
	client.connect_to_host("127.0.0.1", _server.port)
	await _wait_for(1)
	_check("the app", _server.client_handshake, {"sys": {"platform": "platform", "clientBuildNumber": "77", "clientVersion": "1.2.3", "libVersion": _version()}})
	client = _new_client()
	_told.clear()
	_server.drop()
	client.connect_to_host("127.0.0.1", _server.port, {"name": "Zoë"})
	await _wait_for(1)
	_check("the data of the user", _server.client_handshake["user"], {"name": "Zoë"})


func _test_request() -> void:
	for has_tls: bool in [false, true]:
		for disable_compression: bool in [false, true]:
			_start_server(has_tls)
			var client := _new_client(has_tls)
			client.disable_compression = disable_compression
			await _connect(client)
			var bodies: Array[PackedByteArray] = ["{}".to_utf8_buffer(), "libpitaya ".repeat(5000).to_utf8_buffer(), PackedByteArray([0, 255, 128, 0, 10]), PackedByteArray()]
			for body in bodies:
				client.request("room.echo", body, _on_answer, _on_error, 10)
			await _wait_for(bodies.size())
			_check("the answers", _told, bodies.map(func(body: PackedByteArray) -> Array: return ["answer", body]))
			_check("the server", _server.messages, bodies.map(func(body: PackedByteArray) -> Dictionary: return _message(Server.Type.REQUEST, "room.echo", body)))
			_server.stop()
			_told.clear()


func _test_error_of_the_server() -> void:
	# The message Error of Pitaya: code "GAME-1", msg "no", and metadata with "level" and "3".
	var protobuf := PackedByteArray([0x0A, 6]) + "GAME-1".to_utf8_buffer() + PackedByteArray([0x12, 2]) + "no".to_utf8_buffer()
	protobuf += PackedByteArray([0x1A, 10, 0x0A, 5]) + "level".to_utf8_buffer() + PackedByteArray([0x12, 1]) + "3".to_utf8_buffer()
	var bodies := {"json": '{"code":"GAME-1","msg":"no","metadata":{"level":"3"}}'.to_utf8_buffer(), "protobuf": protobuf}
	for serializer: String in bodies:
		_start_server()
		_server.handshake["sys"]["serializer"] = serializer
		_server.errors["room.join"] = bodies[serializer]
		_server.errors["room.broken"] = PackedByteArray([0xFF, 0xFF])
		# run_tests.py looks for this word in the log.
		_server.errors["room.text"] = "private_word".to_utf8_buffer()
		_server.errors["room.empty"] = PackedByteArray()
		var client := _new_client()
		await _connect(client)
		_check("the serializer", client.serializer, serializer)
		client.request("room.join", PackedByteArray(), _on_answer, _on_error)
		client.request("room.broken", PackedByteArray(), _on_answer, _on_error)
		client.request("room.text", PackedByteArray(), _on_answer, _on_error)
		client.request("room.empty", PackedByteArray(), _on_answer, _on_error)
		await _wait_for(4)
		var unreadable := ["error", "PC_RC_SERVER_ERROR", "", {}]
		_check(serializer, _told, [["error", "GAME-1", "no", {"level": "3"}], unreadable, unreadable, unreadable])
		_server.stop()
		_told.clear()


func _test_requests_with_no_answer() -> void:
	_start_server()
	_server.is_answering = false
	var client := _new_client()
	client.request("room.join", PackedByteArray(), _on_answer, _on_error)
	_check("no answer in the call itself", _told, [])
	await _wait_for(1)
	_check("before the connection", _told, [["error", "PC_RC_INVALID_STATE", "Failed to send request", {}, "not sent"]])
	await _connect(client)
	client.request("room.join", PackedByteArray(), _on_answer, _on_error, 1)
	await _wait_for(1)
	_check("the time is over", _told, [["error", "PC_RC_TIMEOUT", "Internal Pitaya error", {}]])
	_told.clear()
	client.request("room.join", PackedByteArray(), _on_answer, _on_error)
	client.request("room.join", PackedByteArray(), _on_answer)
	await _wait(0.2)
	client.disconnect_from_host()
	await _wait_for(2)
	_check("the end of the connection", _told, [["error", "PC_RC_RESET", "Internal Pitaya error", {}], ["network", PitayaClient.NETWORK_STATE_DISCONNECTED, null]])
	await _connect(client)
	client.request("room.join", PackedByteArray(), _on_answer, _on_error, 1)
	client.clear_all_callbacks()
	await _wait(4.0)
	_check("no callback after clear_all_callbacks()", _told, [])
	client.request("room.join", PackedByteArray(), _on_answer, _on_error)
	client = null
	await _wait(0.3)
	_check("no callback from an object that is not there", _told, [])


func _test_notify() -> void:
	for has_tls: bool in [false, true]:
		_start_server(has_tls)
		var client := _new_client(has_tls)
		client.notify("room.move", "1".to_utf8_buffer())
		await _wait_for(1)
		_check("before the connection", _told, [["notify_failed", "room.move", "PC_RC_INVALID_STATE", "Failed to send notify"]])
		await _connect(client)
		var expected: Array[Dictionary] = []
		for number in 100:
			var body := str(number).to_utf8_buffer()
			if number % 10 == 0:
				client.request("room.echo", body, _on_answer, _on_error)
			else:
				client.notify("room.move", body)
			expected.append(_message(Server.Type.REQUEST if number % 10 == 0 else Server.Type.NOTIFY, "room.echo" if number % 10 == 0 else "room.move", body))
		await _wait_for(10)
		await _wait(0.2)
		_check("the sequence of the calls", _server.messages, expected)
		_check("only the answers", _told.map(func(told: Array) -> String: return told[0]), _filled(10, "answer"))
		_server.stop()
		_told.clear()


func _test_push() -> void:
	_start_server()
	var client := _new_client()
	await _connect(client)
	client.on_route("room.chat", _on_push.bind("first"))
	client.on_route("room.chat", _on_push.bind("second"))
	client.on_route("room.end", _on_push.bind("end"))
	_server.push("room.chat", "{}".to_utf8_buffer())
	_server.push("room.other", "{}".to_utf8_buffer())
	# libpitaya drops a message with no body, and the help tells it.
	_server.push("room.end", PackedByteArray())
	_server.push("room.end", "1".to_utf8_buffer())
	await _wait_for(3)
	_check("each action of a route", _told, [["first", "{}".to_utf8_buffer()], ["second", "{}".to_utf8_buffer()], ["end", "1".to_utf8_buffer()]])
	_told.clear()
	client.off_route("room.chat")
	_server.push("room.chat", "{}".to_utf8_buffer())
	_server.push("room.end", "2".to_utf8_buffer())
	await _wait_for(1)
	_check("after off_route()", _told, [["end", "2".to_utf8_buffer()]])
	_told.clear()
	client.remove_all_on_route_events()
	_server.push("room.end", "3".to_utf8_buffer())
	await _wait(0.3)
	_check("after remove_all_on_route_events()", _told, [])


func _test_ends() -> void:
	_start_server()
	var client := _new_client()
	await _connect(client)
	_server.kick()
	await _wait_for(2)
	_check("kicked", _told, [["network", PitayaClient.NETWORK_STATE_KICKED, null], ["network", PitayaClient.NETWORK_STATE_DISCONNECTED, null]])
	_server.drop()
	await _connect(client)
	_server.is_answering = false
	client.request("room.join", PackedByteArray(), _on_answer, _on_error)
	await _wait(0.2)
	_server.drop()
	await _wait_for(2)
	_check("lost", _told, [["network", PitayaClient.NETWORK_STATE_DISCONNECTED, "Read Error Or Close"], ["error", "PC_RC_RESET", "Internal Pitaya error", {}]])


func _test_broken_messages() -> void:
	const PUSH := Server.Type.PUSH << 1
	var messages := {
		"a type that is not there": PackedByteArray([7 << 1, 0]),
		"a body that is not compressed": PackedByteArray([PUSH | Server.COMPRESSED, 1, 0x61, 1, 2, 3]),
		"the number of a route": PackedByteArray([PUSH | 1, 0, 7, 1]),
		"a route longer than the message": PackedByteArray([PUSH, 9, 0x61, 0x62]),
	}
	for name_of_message: String in messages:
		_start_server()
		var client := _new_client()
		await _connect(client)
		_server.send(Server.Packet.DATA, messages[name_of_message])
		await _wait_for(1)
		_check(name_of_message, _told, [["network", PitayaClient.NETWORK_STATE_ERROR, "Decode Error"]])
		_server.stop()


func _test_send_after_the_end() -> void:
	# Without NoPipeSignal, the first write after the end of the connection ends the app on Linux.
	_start_server()
	for _try in 20:
		var client := _new_client()
		await _connect(client)
		_server.drop()
		for _count in 50:
			client.notify("room.move", "1".to_utf8_buffer())
			OS.delay_usec(50)
		await _wait_for(1)
		_check("lost", _told.any(func(told: Array) -> bool: return told == ["network", PitayaClient.NETWORK_STATE_DISCONNECTED, "Read Error Or Close"]), true)


func _test_quality() -> void:
	_start_server()
	_server.handshake["sys"]["heartbeat"] = 1
	var client := _new_client()
	await _connect(client)
	_check("after the handshake", client.quality >= 0 and client.quality < 1000, true)
	await _wait(1.5)
	_check("after a heartbeat", client.quality >= 0 and client.quality < 1000, true)
	client.disconnect_from_host()
	await _wait_for(1)
	_check("with no connection", client.quality, -1)


func _test_no_connection() -> void:
	_start_server()
	_server.stop()
	var client := _new_client()
	var descriptions: Array[String] = []
	client.network_state_changed.connect(func(_state: PitayaClient.NetworkState, error: PitayaNetworkError) -> void: descriptions.append(error.description))
	client.connect_to_host("127.0.0.1", _server.port)
	await _wait_for(1)
	_check("the description", descriptions, ["connection refused"])
	_check("nobody listens", _told, [["network", PitayaClient.NETWORK_STATE_FAIL_TO_CONNECT, "Connect Error"]])
	_told.clear()
	client.connect_to_host("nobody.invalid", 1)
	await _wait_for(1)
	_check("no address", _told, [["network", PitayaClient.NETWORK_STATE_FAIL_TO_CONNECT, "DNS Resolve Error"]])
	_told.clear()
	# This address takes no connection and refuses none.
	client = _new_client()
	client.connection_timeout = 1
	client.connect_to_host("10.255.255.1", 1)
	await _wait_for(1)
	_check("the kind of the end", _told[0][1], PitayaClient.NETWORK_STATE_FAIL_TO_CONNECT)


func _test_certificate_of_a_different_server() -> void:
	# No test gives this certificate to libpitaya.
	_server = Server.new(_new_tls_options("user://different.crt"))
	var client := _new_client(true)
	client.connect_to_host("127.0.0.1", _server.port)
	await _wait_for(1)
	_check("refused", _told, [["network", PitayaClient.NETWORK_STATE_FAIL_TO_CONNECT, "TLS Handshake Error"]])


func _test_reconnect() -> void:
	_start_server()
	var client := _new_client()
	client.enable_reconnect = true
	client.reconnect_delay = 1
	client.reconnect_delay_max = 1
	client.reconnect_max_retry = 2
	await _connect(client)
	_server.drop()
	await _wait_for(3)
	_check("lost, and connected again", _told, [["network", PitayaClient.NETWORK_STATE_DISCONNECTED, "Read Error Or Close"], ["reconnect_started"],
			["network", PitayaClient.NETWORK_STATE_CONNECTED, null]])
	_told.clear()
	_server.stop()
	while _told.is_empty() or _told.back()[0] != "reconnect_failed":
		await _wait_for(_told.size() + 1)
		if _told.size() > 10:
			break
	_check("no more tries", _told.back(), ["reconnect_failed", "Exceed Max Retry"])


func _test_poll_on_a_thread() -> void:
	_start_server()
	var port := _server.port
	var thread := Thread.new()
	thread.start(func() -> Array:
		var threads: Array[int] = []
		var client := PitayaClient.new()
		client.auto_poll = false
		client.network_state_changed.connect(func(_state: PitayaClient.NetworkState, _error: PitayaNetworkError) -> void: threads.append(OS.get_thread_caller_id()))
		client.connect_to_host("127.0.0.1", port)
		for _try in 500:
			client.poll()
			if not threads.is_empty():
				break
			OS.delay_msec(10)
		return [OS.get_thread_caller_id(), threads])
	while thread.is_alive():
		await get_tree().process_frame
	var result: Array = thread.wait_to_finish()
	_check("the event comes on the thread of the caller", result[1], [result[0]])


func _test_no_wait_at_the_end() -> void:
	_start_server()
	var longest := 0
	for host: String in ["127.0.0.1", "10.255.255.1", "nobody.invalid"]:
		for _try in 20:
			var client := _new_client()
			client.connect_to_host(host, _server.port)
			if _try % 2 == 0:
				await get_tree().process_frame
			var start := Time.get_ticks_usec()
			client = null
			longest = maxi(longest, Time.get_ticks_usec() - start)
	_check("the longest wait is shorter than 20 ms: %d us" % longest, longest < 20000, true)


func _test_action_lets_the_client_go() -> void:
	_start_server()
	var clients: Array[PitayaClient] = [_new_client()]
	await _connect(clients[0])
	_server.errors["room.join"] = PackedByteArray()
	clients[0].on_route("room.end", func(_body: PackedByteArray) -> void: clients.clear())
	clients[0].on_route("room.chat", _on_push.bind("chat"))
	var reference: WeakRef = weakref(clients[0])
	_server.push("room.end", "{}".to_utf8_buffer())
	_server.push("room.chat", "{}".to_utf8_buffer())
	await _wait(0.5)
	_check("the object went away", reference.get_ref(), null)


func _test_log() -> void:
	var lines: Array[String] = []
	PitayaClient.set_log_function(func(_level: PitayaClient.LogLevel, text: String) -> void: lines.append(text))
	_start_server()
	await _connect(_new_client())
	_check("no line at the start", lines, [])
	PitayaClient.set_log_level(PitayaClient.LOG_LEVEL_INFO)
	_told.clear()
	_server.drop()
	await _connect(_new_client())
	_check("the lines of the library", lines.any(func(text: String) -> bool: return text.contains("client connected")), true)
	PitayaClient.set_log_level(PitayaClient.LOG_LEVEL_DISABLE)
	PitayaClient.set_log_function(Callable())


func _test_pinned_key() -> void:
	_start_server(true)
	_check("no certificate", PitayaClient.add_pinned_public_key_from_certificate_string("text"), FAILED)
	_check("the key of the server", PitayaClient.add_pinned_public_key_from_certificate_file(CERTIFICATE), OK)
	await _connect(_new_client(true))
	_server.drop()
	PitayaClient.clear_pinned_public_keys()
	var client := _new_client(true)
	client.connect_to_host("127.0.0.1", _server.port)
	await _wait_for(1)
	_check("a key that is not in the list", _told[0][1], PitayaClient.NETWORK_STATE_FAIL_TO_CONNECT)
	PitayaClient.skip_key_pin_check(true)


func _new_client(has_tls: bool = false) -> PitayaClient:
	var client := PitayaClient.new()
	if has_tls:
		_check("the certificate", client.set_certificate_path(CERTIFICATE), OK)
		_check("TLS", client.enable_tls, true)
	client.network_state_changed.connect(func(state: PitayaClient.NetworkState, error: PitayaNetworkError) -> void: _told.append(["network", state, _text(error)]))
	client.notify_failed.connect(func(route: String, error: PitayaError) -> void: _told.append(["notify_failed", route, error.code, error.msg]))
	client.reconnect_started.connect(func() -> void: _told.append(["reconnect_started"]))
	client.reconnect_failed.connect(func(error: PitayaNetworkError) -> void: _told.append(["reconnect_failed", _text(error)]))
	return client


func _connect(client: PitayaClient) -> void:
	_told.clear()
	client.connect_to_host("127.0.0.1", _server.port)
	await _wait_for(1)
	_check("connected", _told, [["network", PitayaClient.NETWORK_STATE_CONNECTED, null]])
	_told.clear()


## With TLS, the server has the certificate in the file CERTIFICATE.
func _start_server(has_tls: bool = false) -> void:
	if has_tls and _tls_options == null:
		_tls_options = _new_tls_options(CERTIFICATE)
	_server = Server.new(_tls_options if has_tls else null)


func _new_tls_options(path: String) -> TLSOptions:
	var crypto := Crypto.new()
	var key := crypto.generate_rsa(2048)
	var certificate := crypto.generate_self_signed_certificate(key, "CN=%s" % path.get_file())
	certificate.save(path)
	return TLSOptions.server(key, certificate)


func _version() -> String:
	var description: Dictionary = JSON.parse_string(FileAccess.get_file_as_string("res://packages/com.wildlifestudios.pitaya/package.json"))
	return description["version"]


func _on_answer(body: PackedByteArray) -> void:
	_told.append(["answer", body])


func _on_error(error: PitayaError) -> void:
	_told.append(["error", error.code, error.msg, error.metadata] + (["not sent"] if error.not_sent else []))


func _on_push(body: PackedByteArray, name_of_action: String) -> void:
	_told.append([name_of_action, body])


func _message(type: Server.Type, route: String, body: PackedByteArray) -> Dictionary:
	return {"type": type, "route": route, "body": body}


func _text(error: PitayaNetworkError) -> Variant:
	return null if error == null else error.error


func _filled(size: int, value: String) -> Array[String]:
	var values: Array[String] = []
	values.resize(size)
	values.fill(value)
	return values


func _wait(seconds: float) -> void:
	await get_tree().create_timer(seconds).timeout


## Until the client told so many things.
func _wait_for(count: int) -> void:
	var end := Time.get_ticks_msec() + int(LIMIT_SECONDS * 1000)
	while _told.size() < count:
		if Time.get_ticks_msec() > end:
			_check("the client told %d things" % count, _told, [])
			return
		await get_tree().process_frame


func _check(what: String, result: Variant, expected: Variant) -> void:
	if result != expected:
		_failures += 1
		printerr("%s, %s: %s, expected %s" % [_case, what, str(result).left(2000), str(expected).left(2000)])
