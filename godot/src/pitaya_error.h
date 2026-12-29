#ifndef PITAYA_ERROR_H
#define PITAYA_ERROR_H

#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>

// The error that a Pitaya server sends as its answer, as the class PitayaError of the client for Unity: code, msg, and metadata, a Dictionary with
// texts. All of them are what the server wrote. Empty for a body that is no such error.
godot::Dictionary pitaya_decode_error(const godot::PackedByteArray &p_body, bool p_is_json);

#endif
