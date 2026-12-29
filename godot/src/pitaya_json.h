#ifndef PITAYA_JSON_H
#define PITAYA_JSON_H

#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/variant.hpp>

// JSON for the bodies of messages. The class JSON of Godot makes a float of each number, and then the id 9007199254740993 becomes a different one.
namespace pitaya_json {

// The text of a value: null, bool, int, float, String, Array and each packed array, and Dictionary, whose keys become texts and keep their order. A
// float gets the shortest digits that give the same number. NaN and the infinite numbers are the texts "NaN", "Infinity" and "-Infinity". Empty, with
// an error message, for a value of a different type, or with more than 500 arrays and dictionaries in each other.
godot::PackedByteArray encode(const godot::Variant &p_value);

// The value of a text. A number with no point and no exponent is an int, or a float if an int has no place for it. The keys keep their order, and the
// last one of two equal keys counts. Null for a text that is not JSON, or with more than 500 arrays and dictionaries in each other.
godot::Variant decode(const godot::PackedByteArray &p_body);

} // namespace pitaya_json

#endif
