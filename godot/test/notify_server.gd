extends RefCounted
## A Pitaya server for one client, for test_pitaya_client.gd: it keeps each message that it gets, and answers each request with an empty body. The
## mock servers of libpitaya do not tell what they got. Call poll() in each frame.

enum Packet { HANDSHAKE = 1, HEARTBEAT = 3, DATA = 4 }
enum Type { REQUEST, NOTIFY, RESPONSE }

const COMPRESSED := 0x10
const HANDSHAKE_ANSWER := '{"code":200,"sys":{"dict":{},"serializer":"json"}}'

var port := 0
## In the order of their arrival: type (Type), route, body.
var messages: Array[Dictionary] = []
## False: it does nothing. The bytes of the client stay in the socket, and when this is full, in the client.
var is_reading := true

var _listener := TCPServer.new()
var _tls_options: TLSOptions = null
var _tcp: StreamPeerTCP = null
# TLS over _tcp. null: the connection has none.
var _tls: StreamPeerTLS = null
var _buffer := PackedByteArray()


func _init(has_tls: bool) -> void:
	if has_tls:
		var key := CryptoKey.new()
		key.load("res://../fixtures/server/pitaya.key")
		var certificate := X509Certificate.new()
		certificate.load("res://../fixtures/server/pitaya.crt")
		_tls_options = TLSOptions.server(key, certificate)
	_listener.listen(0, "127.0.0.1")
	port = _listener.get_local_port()


func poll() -> void:
	if not is_reading:
		return
	if _tcp == null and _listener.is_connection_available():
		_tcp = _listener.take_connection()
		if _tls_options != null:
			_tls = StreamPeerTLS.new()
			_tls.accept_stream(_tcp, _tls_options)
	if not _is_connected():
		return
	var size := _stream().get_available_bytes()
	while size > 0:
		_buffer.append_array(_stream().get_data(size)[1])
		size = _stream().get_available_bytes()
	_read_packets()


func _stream() -> StreamPeer:
	return _tcp if _tls == null else _tls


func _is_connected() -> bool:
	if _tcp == null:
		return false
	_tcp.poll()
	if _tcp.get_status() != StreamPeerTCP.STATUS_CONNECTED:
		return false
	if _tls == null:
		return true
	if _tls.get_status() in [StreamPeerTLS.STATUS_HANDSHAKING, StreamPeerTLS.STATUS_CONNECTED]:
		_tls.poll()
	return _tls.get_status() == StreamPeerTLS.STATUS_CONNECTED


# A packet: its type, 3 bytes for the size of the body, and the body. It can come in more than one part.
func _read_packets() -> void:
	var at := 0
	while _buffer.size() - at >= 4:
		var size := _buffer[at + 1] << 16 | _buffer[at + 2] << 8 | _buffer[at + 3]
		if _buffer.size() - at - 4 < size:
			break
		var body := _buffer.slice(at + 4, at + 4 + size)
		match _buffer[at]:
			Packet.HANDSHAKE:
				_send(Packet.HANDSHAKE, HANDSHAKE_ANSWER.to_utf8_buffer())
			Packet.HEARTBEAT:
				_send(Packet.HEARTBEAT, PackedByteArray())
			Packet.DATA:
				_read_message(body)
		at += 4 + size
	if at > 0:
		_buffer = _buffer.slice(at)


# A message: its flags, the id of a request with 7 bits in each byte, the size of the route in one byte, the route, and the body.
func _read_message(data: PackedByteArray) -> void:
	var type := data[0] >> 1 & 7
	var at := 1
	var id := PackedByteArray()
	if type == Type.REQUEST:
		while data[at] & 0x80 != 0:
			at += 1
		at += 1
		id = data.slice(1, at)
	var route_end := at + 1 + data[at]
	var body := data.slice(route_end)
	if data[0] & COMPRESSED != 0:
		body = body.decompress_dynamic(-1, FileAccess.COMPRESSION_DEFLATE)
	messages.append({"type": type, "route": data.slice(at + 1, route_end).get_string_from_utf8(), "body": body})
	if type == Type.REQUEST:
		_send(Packet.DATA, PackedByteArray([Type.RESPONSE << 1]) + id)


func _send(packet: Packet, body: PackedByteArray) -> void:
	_stream().put_data(PackedByteArray([packet, body.size() >> 16 & 0xFF, body.size() >> 8 & 0xFF, body.size() & 0xFF]) + body)
