#include "pitaya_json.h"

#include <godot_cpp/core/error_macros.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <locale>
#include <sstream>
#include <string>

using namespace godot;

namespace {

constexpr int MAX_DEPTH = 500;

// The app can have a language with a comma in its numbers: the streams have the classic one.
double read_float(const std::string &p_text) {
	std::istringstream stream(p_text);
	stream.imbue(std::locale::classic());
	double value = 0.0;
	stream >> value;
	// Some libraries give the largest number for one that has no place.
	if (stream.fail() && std::fabs(value) == std::numeric_limits<double>::max()) {
		return std::copysign(std::numeric_limits<double>::infinity(), value);
	}
	return value;
}

std::string write_float(double p_value) {
	if (std::isnan(p_value)) {
		return "\"NaN\"";
	}
	if (std::isinf(p_value)) {
		return p_value > 0.0 ? "\"Infinity\"" : "\"-Infinity\"";
	}
	std::string text;
	for (int digits = 1; digits <= std::numeric_limits<double>::max_digits10; digits++) {
		std::ostringstream stream;
		stream.imbue(std::locale::classic());
		stream.precision(digits);
		stream << p_value;
		text = stream.str();
		if (read_float(text) == p_value) {
			break;
		}
	}
	return text.find_first_of(".e") == std::string::npos ? text + ".0" : text;
}

void write_text(const String &p_text, std::string &r_json) {
	static const char *const hex = "0123456789abcdef";
	const CharString text = p_text.utf8();
	r_json += '"';
	for (int64_t index = 0; index < text.length(); index++) {
		const char letter = text[index];
		switch (letter) {
			case '"':
			case '\\':
				r_json += '\\';
				r_json += letter;
				break;
			case '\b':
				r_json += "\\b";
				break;
			case '\f':
				r_json += "\\f";
				break;
			case '\n':
				r_json += "\\n";
				break;
			case '\r':
				r_json += "\\r";
				break;
			case '\t':
				r_json += "\\t";
				break;
			default:
				if (static_cast<unsigned char>(letter) < 0x20) {
					r_json += "\\u00";
					r_json += hex[letter >> 4];
					r_json += hex[letter & 15];
				} else {
					r_json += letter;
				}
		}
	}
	r_json += '"';
}

bool write(const Variant &p_value, int p_depth, std::string &r_json) {
	ERR_FAIL_COND_V_MSG(p_depth > MAX_DEPTH, false, "JSON: too many arrays and dictionaries in each other.");
	switch (p_value.get_type()) {
		case Variant::NIL:
			r_json += "null";
			return true;
		case Variant::BOOL:
			r_json += bool(p_value) ? "true" : "false";
			return true;
		case Variant::INT:
			r_json += std::to_string(int64_t(p_value));
			return true;
		case Variant::FLOAT:
			r_json += write_float(p_value);
			return true;
		case Variant::STRING:
		case Variant::STRING_NAME:
		case Variant::NODE_PATH:
			write_text(p_value, r_json);
			return true;
		case Variant::DICTIONARY: {
			const Dictionary dictionary = p_value;
			const Array keys = dictionary.keys();
			r_json += '{';
			for (int64_t index = 0; index < keys.size(); index++) {
				if (index > 0) {
					r_json += ',';
				}
				write_text(keys[index].stringify(), r_json);
				r_json += ':';
				if (!write(dictionary[keys[index]], p_depth + 1, r_json)) {
					return false;
				}
			}
			r_json += '}';
			return true;
		}
		case Variant::ARRAY:
		case Variant::PACKED_BYTE_ARRAY:
		case Variant::PACKED_INT32_ARRAY:
		case Variant::PACKED_INT64_ARRAY:
		case Variant::PACKED_FLOAT32_ARRAY:
		case Variant::PACKED_FLOAT64_ARRAY:
		case Variant::PACKED_STRING_ARRAY: {
			const Array array = p_value;
			r_json += '[';
			for (int64_t index = 0; index < array.size(); index++) {
				if (index > 0) {
					r_json += ',';
				}
				if (!write(array[index], p_depth + 1, r_json)) {
					return false;
				}
			}
			r_json += ']';
			return true;
		}
		default:
			ERR_FAIL_V_MSG(false, "JSON has no form for the type " + Variant::get_type_name(p_value.get_type()) + ".");
	}
}

void append_utf8(uint32_t p_letter, std::string &r_text) {
	if (p_letter < 0x80) {
		r_text += char(p_letter);
	} else if (p_letter < 0x800) {
		r_text += char(0xC0 | p_letter >> 6);
		r_text += char(0x80 | (p_letter & 0x3F));
	} else if (p_letter < 0x10000) {
		r_text += char(0xE0 | p_letter >> 12);
		r_text += char(0x80 | (p_letter >> 6 & 0x3F));
		r_text += char(0x80 | (p_letter & 0x3F));
	} else {
		r_text += char(0xF0 | p_letter >> 18);
		r_text += char(0x80 | (p_letter >> 12 & 0x3F));
		r_text += char(0x80 | (p_letter >> 6 & 0x3F));
		r_text += char(0x80 | (p_letter & 0x3F));
	}
}

class Reader {
	const char *at;
	const char *const end;

	void skip_space() {
		while (at < end && (*at == ' ' || *at == '\t' || *at == '\n' || *at == '\r')) {
			at++;
		}
	}

	bool take(char p_letter) {
		if (at < end && *at == p_letter) {
			at++;
			return true;
		}
		return false;
	}

	bool take_word(const char *p_word) {
		const size_t size = strlen(p_word);
		if (size_t(end - at) < size || memcmp(at, p_word, size) != 0) {
			return false;
		}
		at += size;
		return true;
	}

	// Gives how many digits there were.
	int take_digits() {
		const char *start = at;
		while (at < end && *at >= '0' && *at <= '9') {
			at++;
		}
		return int(at - start);
	}

	bool read_hex(uint32_t &r_value) {
		if (end - at < 4) {
			return false;
		}
		r_value = 0;
		for (int index = 0; index < 4; index++) {
			const char letter = *at++;
			r_value <<= 4;
			if (letter >= '0' && letter <= '9') {
				r_value |= uint32_t(letter - '0');
			} else if ((letter | 0x20) >= 'a' && (letter | 0x20) <= 'f') {
				r_value |= uint32_t((letter | 0x20) - 'a' + 10);
			} else {
				return false;
			}
		}
		return true;
	}

	// The letter after "\u". Two of them can be one letter. A String has no place for the letter 0 and for the half of a letter.
	bool read_unicode(std::string &r_text) {
		uint32_t letter;
		if (!read_hex(letter)) {
			return false;
		}
		if (letter >= 0xD800 && letter < 0xDC00) {
			const char *before = at;
			uint32_t second;
			if (take('\\') && take('u') && read_hex(second) && second >= 0xDC00 && second < 0xE000) {
				append_utf8(0x10000 + ((letter - 0xD800) << 10) + (second - 0xDC00), r_text);
				return true;
			}
			at = before;
		}
		append_utf8(letter == 0 || (letter >= 0xD800 && letter < 0xE000) ? 0xFFFD : letter, r_text);
		return true;
	}

	bool read_text(String &r_text) {
		if (!take('"')) {
			return false;
		}
		std::string text;
		while (at < end) {
			const char letter = *at++;
			if (letter == '"') {
				r_text = String::utf8(text.data(), int64_t(text.size()));
				return true;
			}
			if (static_cast<unsigned char>(letter) < 0x20) {
				return false;
			}
			if (letter != '\\') {
				text += letter;
				continue;
			}
			if (at == end) {
				return false;
			}
			const char escape = *at++;
			switch (escape) {
				case '"':
				case '\\':
				case '/':
					text += escape;
					break;
				case 'b':
					text += '\b';
					break;
				case 'f':
					text += '\f';
					break;
				case 'n':
					text += '\n';
					break;
				case 'r':
					text += '\r';
					break;
				case 't':
					text += '\t';
					break;
				case 'u':
					if (!read_unicode(text)) {
						return false;
					}
					break;
				default:
					return false;
			}
		}
		return false;
	}

	bool read_number(Variant &r_value) {
		const char *start = at;
		const bool is_negative = take('-');
		const char *digits = at;
		const int count = take_digits();
		if (count == 0 || (count > 1 && *digits == '0')) {
			return false;
		}
		bool is_whole = true;
		if (take('.')) {
			is_whole = false;
			if (take_digits() == 0) {
				return false;
			}
		}
		if (take('e') || take('E')) {
			is_whole = false;
			if (!take('+')) {
				take('-');
			}
			if (take_digits() == 0) {
				return false;
			}
		}
		if (is_whole) {
			const uint64_t limit = uint64_t(std::numeric_limits<int64_t>::max()) + (is_negative ? 1 : 0);
			uint64_t value = 0;
			for (const char *digit = digits; is_whole && digit < digits + count; digit++) {
				const uint64_t next = uint64_t(*digit - '0');
				is_whole = value <= (limit - next) / 10;
				value = value * 10 + next;
			}
			if (is_whole) {
				r_value = int64_t(is_negative ? 0 - value : value);
				return true;
			}
		}
		r_value = read_float(std::string(start, at));
		return true;
	}

	bool read_array(int p_depth, Variant &r_value) {
		Array array;
		skip_space();
		if (!take(']')) {
			do {
				Variant value;
				if (!read_value(p_depth + 1, value)) {
					return false;
				}
				array.push_back(value);
			} while (take(','));
			if (!take(']')) {
				return false;
			}
		}
		r_value = array;
		return true;
	}

	bool read_dictionary(int p_depth, Variant &r_value) {
		Dictionary dictionary;
		skip_space();
		if (!take('}')) {
			do {
				skip_space();
				String key;
				Variant value;
				if (!read_text(key)) {
					return false;
				}
				skip_space();
				if (!take(':') || !read_value(p_depth + 1, value)) {
					return false;
				}
				dictionary[key] = value;
			} while (take(','));
			if (!take('}')) {
				return false;
			}
		}
		r_value = dictionary;
		return true;
	}

	bool read_plain(int p_depth, Variant &r_value) {
		if (at == end) {
			return false;
		}
		switch (*at) {
			case '{':
				at++;
				return read_dictionary(p_depth, r_value);
			case '[':
				at++;
				return read_array(p_depth, r_value);
			case '"': {
				String text;
				if (!read_text(text)) {
					return false;
				}
				r_value = text;
				return true;
			}
			case 't':
				r_value = true;
				return take_word("true");
			case 'f':
				r_value = false;
				return take_word("false");
			case 'n':
				r_value = Variant();
				return take_word("null");
			default:
				return read_number(r_value);
		}
	}

	// The value, and the space around it.
	bool read_value(int p_depth, Variant &r_value) {
		if (p_depth > MAX_DEPTH) {
			return false;
		}
		skip_space();
		if (!read_plain(p_depth, r_value)) {
			return false;
		}
		skip_space();
		return true;
	}

public:
	Reader(const char *p_text, int64_t p_size) :
			at(p_text), end(p_text + p_size) {}

	bool read(Variant &r_value) { return read_value(0, r_value) && at == end; }
};

} // namespace

PackedByteArray pitaya_json::encode(const Variant &p_value) {
	std::string json;
	PackedByteArray body;
	if (write(p_value, 0, json)) {
		body.resize(int64_t(json.size()));
		memcpy(body.ptrw(), json.data(), json.size());
	}
	return body;
}

Variant pitaya_json::decode(const PackedByteArray &p_body) {
	Variant value;
	return Reader(reinterpret_cast<const char *>(p_body.ptr()), p_body.size()).read(value) ? value : Variant();
}
