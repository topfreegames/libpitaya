#include "pitaya_error.h"

#include "pitaya_json.h"

#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/string.hpp>

using namespace godot;

namespace {

Dictionary make_error(const String &p_code, const String &p_msg, const Dictionary &p_metadata) {
	Dictionary error;
	error["code"] = p_code;
	error["msg"] = p_msg;
	error["metadata"] = p_metadata;
	return error;
}

Dictionary from_json(const PackedByteArray &p_body) {
	const Variant value = pitaya_json::decode(p_body);
	if (value.get_type() != Variant::DICTIONARY || !Dictionary(value).has("code")) {
		return Dictionary();
	}
	const Dictionary from = value;
	Dictionary metadata;
	if (from.get("metadata", Variant()).get_type() == Variant::DICTIONARY) {
		const Dictionary texts = from["metadata"];
		const Array keys = texts.keys();
		for (int64_t index = 0; index < keys.size(); index++) {
			metadata[keys[index]] = texts[keys[index]].stringify();
		}
	}
	return make_error(from["code"].stringify(), from.get("msg", "").stringify(), metadata);
}

// The fields of a message of Protocol Buffers, one after the other.
class Fields {
	const uint8_t *at;
	const uint8_t *const end;

	bool read_number(uint64_t &r_number) {
		r_number = 0;
		for (int shift = 0; shift < 64 && at < end; shift += 7) {
			const uint8_t byte = *at++;
			r_number |= uint64_t(byte & 0x7F) << shift;
			if (byte < 0x80) {
				return true;
			}
		}
		return false;
	}

	bool skip(uint64_t p_size) {
		if (p_size > uint64_t(end - at)) {
			return false;
		}
		at += p_size;
		return true;
	}

public:
	Fields(const uint8_t *p_data, uint64_t p_size) :
			at(p_data), end(p_data + p_size) {}

	bool is_at_end() const { return at == end; }

	// The next field: its number, and its bytes if it is a text or a message. r_data is null for all other fields. False: the message is broken.
	bool next(uint64_t &r_number, const uint8_t *&r_data, uint64_t &r_size) {
		uint64_t tag;
		if (!read_number(tag)) {
			return false;
		}
		r_number = tag >> 3;
		r_data = nullptr;
		r_size = 0;
		uint64_t number;
		switch (tag & 7) {
			case 0:
				return read_number(number);
			case 1:
				return skip(8);
			case 2:
				if (!read_number(r_size)) {
					return false;
				}
				r_data = at;
				return skip(r_size);
			case 5:
				return skip(4);
			default:
				return false;
		}
	}
};

String make_text(const uint8_t *p_data, uint64_t p_size) {
	return p_size == 0 ? String() : String::utf8(reinterpret_cast<const char *>(p_data), int64_t(p_size));
}

// The two texts of a message, with the numbers 1 and 2: code and msg, or the key and the value of one entry of metadata, whose number is 3.
bool read_texts(Fields p_fields, String &r_first, String &r_second, Dictionary *r_metadata) {
	while (!p_fields.is_at_end()) {
		uint64_t number;
		const uint8_t *data;
		uint64_t size;
		if (!p_fields.next(number, data, size)) {
			return false;
		}
		if (data == nullptr) {
			continue;
		}
		if (number == 1) {
			r_first = make_text(data, size);
		} else if (number == 2) {
			r_second = make_text(data, size);
		} else if (number == 3 && r_metadata != nullptr) {
			String key;
			String value;
			if (!read_texts(Fields(data, size), key, value, nullptr)) {
				return false;
			}
			(*r_metadata)[key] = value;
		}
	}
	return true;
}

} // namespace

Dictionary pitaya_decode_error(const PackedByteArray &p_body, bool p_is_json) {
	if (p_is_json) {
		return from_json(p_body);
	}
	String code;
	String msg;
	Dictionary metadata;
	return read_texts(Fields(p_body.ptr(), uint64_t(p_body.size())), code, msg, &metadata) ? make_error(code, msg, metadata) : Dictionary();
}
