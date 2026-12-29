extends "notify_server.gd"
## The server of notify_server.gd, for test_pitaya_unity.gd: it answers each request with the body of the request, and it can send a push, refuse a
## request or a handshake, remove its client, end the connection, and take the next client after it.

const KICK := 5
const PUSH := 3
const ERROR := 0x20

var handshake := {"code": 200, "sys": {"dict": {}, "serializer": "json"}}
## The error for each route that the server refuses: its bytes.
var errors: Dictionary[String, PackedByteArray] = {}
## So many clients lose their connection when they send the handshake.
var lost_handshakes := 0
## False: a request gets no answer.
var is_answering := true
## How many clients came.
var connections := 0


func poll() -> void:
	var had_client := _tcp != null
	super.poll()
	if not had_client and _tcp != null:
		connections += 1
	elif had_client and is_reading and _tcp != null and _tcp.get_status() != StreamPeerTCP.STATUS_CONNECTED:
		drop()


func has_tls() -> bool:
	return _tls_options != null


## Ends the connection.
func drop() -> void:
	if _tcp != null:
		_tcp.disconnect_from_host()
	_tcp = null
	_tls = null
	_buffer.clear()


## Nobody listens at the port.
func stop() -> void:
	drop()
	_listener.stop()


func start() -> void:
	_listener.listen(port, "127.0.0.1")


func push(route: String, body: PackedByteArray) -> void:
	super._send(Packet.DATA, PackedByteArray([PUSH << 1, route.length()]) + route.to_utf8_buffer() + body)


func kick() -> void:
	_stream().put_data(PackedByteArray([KICK, 0, 0, 0]))


## A message with a type that does not exist.
func send_wrong_message() -> void:
	super._send(Packet.DATA, PackedByteArray([7 << 1, 0]))


## Bytes with no TLS.
func send_text(text: String) -> void:
	_tcp.put_data(text.to_utf8_buffer())


func _send(packet: Packet, body: PackedByteArray) -> void:
	if packet == Packet.HANDSHAKE:
		if lost_handshakes > 0:
			lost_handshakes -= 1
			drop()
			return
		body = JSON.stringify(handshake).to_utf8_buffer()
	elif packet == Packet.DATA:
		if not is_answering:
			return
		var request: Dictionary = messages.back()
		if errors.has(request["route"]):
			body[0] |= ERROR
			body += errors[request["route"]]
		else:
			body += request["body"] as PackedByteArray
	super._send(packet, body)
