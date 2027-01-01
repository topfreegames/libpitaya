#include "pitaya_error.h"

#include <godot_cpp/classes/json.hpp>

using namespace godot;

namespace {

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

// The message Error of the server: 1 is the code, 2 the msg, and 3 the metadata. An entry of the metadata is a message too: 1 is the key, 2 the value.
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
		if (number == 1 || number == 2) {
			(number == 1 ? r_first : r_second) = String::utf8(reinterpret_cast<const char *>(data), int64_t(size));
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

Ref<PitayaError> PitayaError::create(const String &p_code, const String &p_msg, bool p_not_sent) {
	Ref<PitayaError> error;
	error.instantiate();
	error->code = p_code;
	error->msg = p_msg;
	error->not_sent = p_not_sent;
	return error;
}

Ref<PitayaError> PitayaError::decode(const PackedByteArray &p_body, bool p_is_json) {
	// The name of the library, if nobody can read the body.
	Ref<PitayaError> error = create("PC_RC_SERVER_ERROR", "", false);
	if (p_is_json) {
		// Not JSON::parse_string(): it writes a word of a broken body into the log.
		Ref<JSON> json;
		json.instantiate();
		if (json->parse(p_body.get_string_from_utf8()) == OK && json->get_data().get_type() == Variant::DICTIONARY) {
			const Dictionary from = json->get_data();
			error->code = from.get("code", "");
			error->msg = from.get("msg", "");
			const Variant metadata = from.get("metadata", Variant());
			if (metadata.get_type() == Variant::DICTIONARY) {
				error->metadata = metadata;
			}
		}
	} else {
		read_texts(Fields(p_body.ptr(), uint64_t(p_body.size())), error->code, error->msg, &error->metadata);
	}
	return error;
}

void PitayaError::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_code"), &PitayaError::get_code);
	ClassDB::bind_method(D_METHOD("get_msg"), &PitayaError::get_msg);
	ClassDB::bind_method(D_METHOD("get_metadata"), &PitayaError::get_metadata);
	ClassDB::bind_method(D_METHOD("is_not_sent"), &PitayaError::is_not_sent);
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "code"), "", "get_code");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "msg"), "", "get_msg");
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "metadata"), "", "get_metadata");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "not_sent"), "", "is_not_sent");
}

Ref<PitayaNetworkError> PitayaNetworkError::create(const String &p_error, const String &p_description) {
	Ref<PitayaNetworkError> created;
	created.instantiate();
	created->error = p_error;
	created->description = p_description;
	return created;
}

void PitayaNetworkError::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_error"), &PitayaNetworkError::get_error);
	ClassDB::bind_method(D_METHOD("get_description"), &PitayaNetworkError::get_description);
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "error"), "", "get_error");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "description"), "", "get_description");
}
