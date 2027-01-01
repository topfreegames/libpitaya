#pragma once

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/string.hpp>

// Why a request or a notify failed: the class PitayaError of the client for Unity.
class PitayaError : public godot::RefCounted {
	GDCLASS(PitayaError, godot::RefCounted)

	godot::String code;
	godot::String msg;
	godot::Dictionary metadata;
	bool not_sent = false;

protected:
	static void _bind_methods();

public:
	static godot::Ref<PitayaError> create(const godot::String &p_code, const godot::String &p_msg, bool p_not_sent);
	// The error that the server wrote, in the serializer of the connection.
	static godot::Ref<PitayaError> decode(const godot::PackedByteArray &p_body, bool p_is_json);

	godot::String get_code() const { return code; }
	godot::String get_msg() const { return msg; }
	godot::Dictionary get_metadata() const { return metadata; }
	bool is_not_sent() const { return not_sent; }
};

// Why the connection failed: the class NetworkError of the client for Unity.
class PitayaNetworkError : public godot::RefCounted {
	GDCLASS(PitayaNetworkError, godot::RefCounted)

	godot::String error;
	godot::String description;

protected:
	static void _bind_methods();

public:
	static godot::Ref<PitayaNetworkError> create(const godot::String &p_error, const godot::String &p_description);

	godot::String get_error() const { return error; }
	godot::String get_description() const { return description; }
};
