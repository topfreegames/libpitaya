extends "test_case.gd"
## Tests what PitayaClient does with the bytes of a message: JSON, and the error of a server. It needs no server.


func run() -> void:
	_test_back_again()
	_test_numbers()
	_test_texts()
	_test_order()
	_test_encode()
	_test_wrong_json()
	_test_depth()
	_test_error_in_json()
	_test_error_in_protobuf()


## Each text is the same after it was read and written.
func _test_back_again() -> void:
	for text: String in [
		"null", "true", "false", "0", "-1", '""', "[]", "{}", "[1,2.5,\"a\",null,[true,{}]]",
		"9007199254740993", "9223372036854775807", "-9223372036854775808",
		"0.1", "-0.3", "1.0", "2.5", "0.30000000000000004", "123456789.12345679", "1e+20", "1.5e-07", "5e-324", "1.7976931348623157e+308",
		'{"b":1,"a":{"d":2,"c":[3]},"0":false}', '"a \\"quote\\", a \\\\ and a \\n"', '"Zoë 日本 😀"',
	]:
		var value: Variant = _decode(text)
		check("back again: %s" % text, _encode(value), text)


func _test_numbers() -> void:
	check("a whole number", _decode("7"), 7)
	check("more than 53 bits", _decode('{"id":9007199254740993}'), {"id": 9007199254740993})
	check("the smallest int", _decode("-9223372036854775808"), -9223372036854775807 - 1)
	check("no place in an int", _decode("9223372036854775808"), 9223372036854775808.0)
	check("a long number", _decode("123456789012345678901234567890"), 123456789012345678901234567890.0)
	check("a point makes a float", _decode("7.0"), 7.0)
	check("an exponent makes a float", _decode("7E2"), 700.0)
	check("the shortest digits", _encode(_decode("1.50")), "1.5")
	check("minus zero", _decode("-0"), 0)
	check("too large for a float", _decode("[1e999,-1e999]"), [INF, -INF])
	var random := RandomNumberGenerator.new()
	random.seed = 1
	for number in 2000:
		var value := PackedInt64Array([random.randi() << 32 | random.randi()]).to_byte_array().decode_double(0)
		if is_finite(value):
			check("each float comes back", _decode(_encode(value)), value)


func _test_texts() -> void:
	check("each escape", _decode('"\\"\\\\\\/\\b\\f\\n\\r\\t\\u0041"'), "\"\\/\b\f\n\r\tA")
	check("two halves of a letter", _decode('"\\ud83d\\uDE00"'), "😀")
	check("half of a letter", _decode('"\\ud83d-"'), "\uFFFD-")
	check("the letter zero", _decode('"a\\u0000b"'), "a\uFFFDb")
	check("a control letter", _encode("\u0001\u001f"), '"\\u0001\\u001f"')
	check("space around each value", _decode(" { \"a\" :\t[ 1 ,\r\n2 ] } "), {"a": [1, 2]})


func _test_order() -> void:
	var keys: Array[String] = []
	for number in 100:
		keys.append(str(number * 37 % 100))
	var from := {}
	for key in keys:
		from[key] = key
	check("the keys keep their order", (_decode(_encode(from)) as Dictionary).keys(), Array(keys, TYPE_NIL, &"", null))
	check("the last one of two equal keys", _decode('{"a":1,"b":2,"a":3}'), {"a": 3, "b": 2})


func _test_encode() -> void:
	check("a key that is no text", _encode({1: 2, &"name": 3}), '{"1":2,"name":3}')
	check("packed arrays", _encode([PackedInt64Array([1, 2]), PackedStringArray(["a"]), PackedFloat64Array([0.5])]), '[[1,2],["a"],[0.5]]')
	check("no number", _encode([NAN, INF, -INF]), '["NaN","Infinity","-Infinity"]')


func _test_wrong_json() -> void:
	for text: String in [
		"", " ", "nul", "{", "}", "[1,]", "[1 2]", "{\"a\"}", "{\"a\":}", "{a:1}", "{\"a\":1,}", "01", "-", "+1", ".5", "1.", "1e", "'a'", '"a', '"\\x"',
		'"\\u12"', "\"a\nb\"", "1 1", "true false", "NaN",
	]:
		check("no JSON: %s" % text, _decode(text), null)


func _test_depth() -> void:
	check("500 arrays in each other", _encode(_decode("[".repeat(500) + "]".repeat(500))), "[".repeat(500) + "]".repeat(500))
	check("far too many", _decode("[".repeat(100000)), null)


func _test_error_in_json() -> void:
	var body := '{"code":"PIT-404","msg":"no such room","metadata":{"room":"7","left":2}}'
	var error := {"code": "PIT-404", "msg": "no such room", "metadata": {"room": "7", "left": "2"}}
	check("an error in JSON", call_static(&"decode_error", body.to_utf8_buffer(), "json"), error)
	error = {"code": "PIT-500", "msg": "", "metadata": {}}
	check("only the code", call_static(&"decode_error", '{"code":"PIT-500"}'.to_utf8_buffer(), "json"), error)
	for wrong: String in ["", "[]", "{}", '{"msg":"a"}', "PIT-500"]:
		check("no error in JSON: %s" % wrong, call_static(&"decode_error", wrong.to_utf8_buffer(), "json"), {})


func _test_error_in_protobuf() -> void:
	var entry := _field(1, "room") + _field(2, "7")
	var body := _field(1, "PIT-404") + _field(2, "no such room") + _field(3, entry) + _field(3, _field(1, "left"))
	var error := {"code": "PIT-404", "msg": "no such room", "metadata": {"room": "7", "left": ""}}
	check("an error in Protobuf", call_static(&"decode_error", body, "protobuf"), error)
	# A number, 8 bytes, 4 bytes and a text with field numbers that the message does not have.
	var unknown := PackedByteArray([0x20, 0x96, 0x01, 0x29, 0, 0, 0, 0, 0, 0, 0, 0, 0x35, 0, 0, 0, 0]) + _field(7, "new")
	check("fields of a newer server", call_static(&"decode_error", unknown + body, "protobuf"), error)
	check("no field", call_static(&"decode_error", PackedByteArray(), "protobuf"), {"code": "", "msg": "", "metadata": {}})
	var long := "x".repeat(300)
	check("a long text", call_static(&"decode_error", _field(1, long), "protobuf"), {"code": long, "msg": "", "metadata": {}})
	for size in range(1, body.size()):
		var short: Dictionary = call_static(&"decode_error", body.slice(0, size), "protobuf")
		if not short.is_empty() and short["code"] != "PIT-404":
			check("%d bytes of the error" % size, short, {})
	# The size of its text is 2^64 - 11, and the field itself has 11 bytes.
	var back := PackedByteArray([0x22, 0xF5, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x01])
	check("a size that goes back", call_static(&"decode_error", back, "protobuf"), {})
	check("no error in Protobuf", call_static(&"decode_error", '{"code":"PIT-500"}'.to_utf8_buffer(), "protobuf"), {})


## A field of Protocol Buffers with a text or with bytes.
func _field(number: int, value: Variant) -> PackedByteArray:
	var bytes: PackedByteArray = value if value is PackedByteArray else (value as String).to_utf8_buffer()
	var size := PackedByteArray([bytes.size()]) if bytes.size() < 0x80 else PackedByteArray([bytes.size() & 0x7F | 0x80, bytes.size() >> 7])
	return PackedByteArray([number << 3 | 2]) + size + bytes


func _encode(value: Variant) -> String:
	return (call_static(&"encode_json", value) as PackedByteArray).get_string_from_utf8()


func _decode(text: String) -> Variant:
	return call_static(&"decode_json", text.to_utf8_buffer())
