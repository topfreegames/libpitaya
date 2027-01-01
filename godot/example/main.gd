extends Control
## A client of Pitaya. At the start, it talks to the small server of server.gd in this same app. For a different server, write its host and port.

const Server := preload("server.gd")

var _client := PitayaClient.new()
var _server := Server.new()

@onready var _host: LineEdit = %Host
@onready var _port: LineEdit = %Port
@onready var _route: LineEdit = %Route
@onready var _body: LineEdit = %Body
@onready var _log: RichTextLabel = %Log


func _ready() -> void:
	_port.text = str(_server.port)
	_client.connection_timeout = 10
	_client.network_state_changed.connect(_on_network_state_changed)
	_client.notify_failed.connect(func(route: String, error: PitayaError) -> void: _write("notify %s: %s %s" % [route, error.code, error.msg]))
	_client.on_route("room.chat", func(body: PackedByteArray) -> void: _write("push room.chat: %s" % body.get_string_from_utf8()))
	_write("libpitaya %s" % PitayaClient.get_lib_version())
	_on_connect_pressed()


func _process(_delta: float) -> void:
	_server.poll()


func _on_network_state_changed(state: PitayaClient.NetworkState, error: PitayaNetworkError) -> void:
	match state:
		PitayaClient.NETWORK_STATE_CONNECTED:
			_write("connected, with the serializer %s" % _client.serializer)
		PitayaClient.NETWORK_STATE_KICKED:
			_write("the server removed this client")
		PitayaClient.NETWORK_STATE_DISCONNECTED:
			_write("disconnected" if error == null else "disconnected: %s %s" % [error.error, error.description])
		_:
			_write("%s: %s" % [error.error, error.description])


func _on_connect_pressed() -> void:
	var error := _client.connect_to_host(_host.text, _port.text.to_int())
	if error != OK:
		_write("connect_to_host(): %s" % error_string(error))


func _on_disconnect_pressed() -> void:
	_client.disconnect_from_host()


func _on_request_pressed() -> void:
	_client.request(_route.text, _body.text.to_utf8_buffer(), func(body: PackedByteArray) -> void: _write("answer: %s" % body.get_string_from_utf8()),
			func(error: PitayaError) -> void: _write("error: %s %s" % [error.code, error.msg]), 15)


func _on_notify_pressed() -> void:
	_client.notify(_route.text, _body.text.to_utf8_buffer())


## Only the server of this app does it: a different server sends its messages when it wants.
func _on_push_pressed() -> void:
	_server.push("room.chat", _body.text.to_utf8_buffer())


func _write(line: String) -> void:
	print(line)
	_log.add_text("%s  %s\n" % [Time.get_time_string_from_system(), line])
