extends RefCounted
## A Pitaya server for one client at a time, on this computer. It keeps each message, and answers a request with the body of this request. Call poll() in each
## frame.

enum Packet { HANDSHAKE = 1, ACK, HEARTBEAT, DATA, KICK }
enum Type { REQUEST, NOTIFY, RESPONSE, PUSH }

const COMPRESSED := 0x10
const ERROR := 0x20

var port := 0
## The answer to a handshake.
var handshake := {"code": 200, "sys": {"dict": {}, "serializer": "json"}}
## What the client wrote in its last handshake.
var client_handshake := {}
## In the order of their arrival: type (Type), route, body.
var messages: Array[Dictionary] = []
## The routes that the server refuses, and the bytes of the error.
var errors: Dictionary[String, PackedByteArray] = {}
## False: a request gets no answer.
var is_answering := true

var _listener := TCPServer.new()
var _tls_options: TLSOptions = null
var _tcp: StreamPeerTCP = null
# TLS over _tcp. null: the connection has none.
var _tls: StreamPeerTLS = null
var _buffer := PackedByteArray()


func _init(tls_options: TLSOptions = null) -> void:
	_tls_options = tls_options
	start()


func start() -> void:
	_listener.listen(port, "127.0.0.1")
	port = _listener.get_local_port()


## Nobody listens at the port.
func stop() -> void:
	drop()
	_listener.stop()


## Ends the connection.
func drop() -> void:
	if _tcp != null:
		_tcp.disconnect_from_host()
	_tcp = null
	_tls = null
	_buffer.clear()


func poll() -> void:
	if _tcp != null and _tcp.poll() == OK and _tcp.get_status() != StreamPeerTCP.STATUS_CONNECTED:
		drop()
	if _tcp == null:
		if not _listener.is_connection_available():
			return
		_tcp = _listener.take_connection()
		if _tls_options != null:
			_tls = StreamPeerTLS.new()
			_tls.accept_stream(_tcp, _tls_options)
	if not _can_read():
		return
	var size := _stream().get_available_bytes()
	while size > 0:
		_buffer.append_array(_stream().get_data(size)[1])
		size = _stream().get_available_bytes()
	_read_packets()


func push(route: String, body: PackedByteArray) -> void:
	send(Packet.DATA, PackedByteArray([Type.PUSH << 1, route.length()]) + route.to_utf8_buffer() + body)


func kick() -> void:
	send(Packet.KICK, PackedByteArray())


func send(packet: Packet, body: PackedByteArray) -> void:
	_stream().put_data(PackedByteArray([packet, body.size() >> 16 & 0xFF, body.size() >> 8 & 0xFF, body.size() & 0xFF]) + body)


func _stream() -> StreamPeer:
	return _tcp if _tls == null else _tls


func _can_read() -> bool:
	if _tls == null:
		return true
	if _tls.get_status() in [StreamPeerTLS.STATUS_HANDSHAKING, StreamPeerTLS.STATUS_CONNECTED]:
		_tls.poll()
	return _tls.get_status() == StreamPeerTLS.STATUS_CONNECTED


# A packet: its type, 3 bytes for the size of the body, and the body. It can come in more than one part.
func _read_packets() -> void:
	while _buffer.size() >= 4:
		var end := 4 + (_buffer[1] << 16 | _buffer[2] << 8 | _buffer[3])
		if _buffer.size() < end:
			return
		var packet := _buffer[0]
		var body := _buffer.slice(4, end)
		_buffer = _buffer.slice(end)
		match packet:
			Packet.HANDSHAKE:
				client_handshake = JSON.parse_string(body.get_string_from_utf8())
				send(Packet.HANDSHAKE, JSON.stringify(handshake).to_utf8_buffer())
			Packet.HEARTBEAT:
				send(Packet.HEARTBEAT, PackedByteArray())
			Packet.DATA:
				_read_message(body)


# A message: its flags, the number of a request with 7 bits in each byte, the size of the route in one byte, the route, and the body.
func _read_message(data: PackedByteArray) -> void:
	var type := data[0] >> 1 & 7
	var at := 1
	var number := PackedByteArray()
	if type == Type.REQUEST:
		while data[at] & 0x80 != 0:
			at += 1
		at += 1
		number = data.slice(1, at)
	var route_end := at + 1 + data[at]
	var route := data.slice(at + 1, route_end).get_string_from_utf8()
	var body := data.slice(route_end)
	if data[0] & COMPRESSED != 0:
		body = body.decompress_dynamic(-1, FileAccess.COMPRESSION_DEFLATE)
	messages.append({"type": type, "route": route, "body": body})
	if type != Type.REQUEST or not is_answering:
		return
	if errors.has(route):
		send(Packet.DATA, PackedByteArray([Type.RESPONSE << 1 | ERROR]) + number + errors[route])
	else:
		send(Packet.DATA, PackedByteArray([Type.RESPONSE << 1]) + number + body)
