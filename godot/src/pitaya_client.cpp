#include "pitaya_client.h"

#include "pitaya_error.h"
#include "pitaya_json.h"

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <cstring>

using namespace godot;

namespace {

Dictionary no_answer(uint32_t p_id, const char *p_code) {
	Dictionary event;
	event["kind"] = "no_answer";
	event["id"] = p_id;
	event["code"] = p_code;
	return event;
}

Dictionary not_sent(const String &p_route, const char *p_code) {
	Dictionary event;
	event["kind"] = "not_sent";
	event["route"] = p_route;
	event["code"] = p_code;
	return event;
}

} // namespace

PitayaClient::~PitayaClient() {
	if (line != nullptr) {
		pitaya_line_free(line);
	}
}

void PitayaClient::set_app(const String &p_platform, const String &p_version, const String &p_build_number) {
	pitaya_line_set_app(p_platform.utf8().get_data(), p_version.utf8().get_data(), p_build_number.utf8().get_data());
}

String PitayaClient::open(const Dictionary &p_options) {
	ERR_FAIL_COND_V_MSG(line != nullptr, "open", "This object has its connection already.");
	const Variant host = p_options.get("host", Variant());
	const Variant port = p_options.get("port", Variant());
	const Variant roots_file = p_options.get("roots_file", Variant());
	const Variant connect_timeout = p_options.get("connect_timeout", 30);
	const Variant user = p_options.get("user", Dictionary());
	const Variant reconnect = p_options.get("reconnect", false);
	if (host.get_type() != Variant::STRING || String(host).is_empty()) {
		return "host";
	}
	if (port.get_type() != Variant::INT || int64_t(port) < 1 || int64_t(port) > 65535) {
		return "port";
	}
	if (roots_file.get_type() != Variant::STRING) {
		return "roots_file";
	}
	if (connect_timeout.get_type() != Variant::INT || int64_t(connect_timeout) < 1 || int64_t(connect_timeout) > 1000000) {
		return "connect_timeout";
	}
	if (user.get_type() != Variant::DICTIONARY) {
		return "user";
	}
	if (reconnect.get_type() != Variant::BOOL) {
		return "reconnect";
	}

	const CharString host_text = String(host).utf8();
	const CharString roots_text = ProjectSettings::get_singleton()->globalize_path(roots_file).utf8();
	const CharString user_text = JSON::stringify(user).utf8();
	pitaya_line_options options = {};
	options.host = host_text.get_data();
	options.port = int(port);
	options.roots_file = String(roots_file).is_empty() ? nullptr : roots_text.get_data();
	options.connect_timeout = int(connect_timeout);
	options.user = Dictionary(user).is_empty() ? nullptr : user_text.get_data();
	options.reconnect = bool(reconnect);
	const char *error = "";
	line = pitaya_line_open(&options, &error);
	return error;
}

void PitayaClient::request(uint32_t p_id, const String &p_route, const PackedByteArray &p_body, int32_t p_timeout) {
	if (line == nullptr) {
		refused.push_back(no_answer(p_id, "PC_RC_INVALID_STATE"));
		return;
	}
	pitaya_line_request(line, p_id, p_route.utf8().get_data(), p_body.ptr(), size_t(p_body.size()), p_timeout);
}

void PitayaClient::notify(const String &p_route, const PackedByteArray &p_body, int32_t p_timeout) {
	if (line == nullptr) {
		refused.push_back(not_sent(p_route, "PC_RC_INVALID_STATE"));
		return;
	}
	pitaya_line_notify(line, p_route.utf8().get_data(), p_body.ptr(), size_t(p_body.size()), p_timeout);
}

bool PitayaClient::take(bool p_has_states, Dictionary &r_event) {
	static const char *const kinds[] = { "connected", "answer", "refused", "no_answer", "push", "closed", "not_sent", "broken" };
	static const char *const reasons[] = { "failed", "lost", "kicked", "closed" };
	if (!refused.is_empty()) {
		r_event = refused.pop_front();
		return true;
	}
	pitaya_line_event from;
	if (line == nullptr || !pitaya_line_poll(line, &from)) {
		return false;
	}
	Dictionary event;
	event["kind"] = kinds[from.kind];
	switch (from.kind) {
		case PITAYA_LINE_CONNECTED:
			break;
		case PITAYA_LINE_ANSWER:
		case PITAYA_LINE_REFUSED:
		case PITAYA_LINE_PUSH: {
			PackedByteArray body;
			body.resize(int64_t(from.body_size));
			if (from.body_size > 0) {
				memcpy(body.ptrw(), from.body, from.body_size);
			}
			if (from.kind != PITAYA_LINE_PUSH) {
				event["id"] = from.id;
			}
			event["route"] = String::utf8(from.route);
			event["body"] = body;
			break;
		}
		case PITAYA_LINE_NO_ANSWER:
			event = no_answer(from.id, from.error);
			break;
		case PITAYA_LINE_CLOSED:
		case PITAYA_LINE_BROKEN:
			event["reason"] = reasons[from.reason];
			event["error"] = String::utf8(from.error);
			event["description"] = String::utf8(from.description);
			break;
		case PITAYA_LINE_NOT_SENT:
			event = not_sent(String::utf8(from.route), from.error);
			break;
	}
	if (p_has_states && (from.kind == PITAYA_LINE_CONNECTED || from.kind == PITAYA_LINE_BROKEN || from.kind == PITAYA_LINE_CLOSED)) {
		event["network_state"] = from.network_state;
		event["state"] = from.state;
	}
	r_event = event;
	return true;
}

TypedArray<Dictionary> PitayaClient::poll() {
	TypedArray<Dictionary> events;
	Dictionary event;
	while (take(false, event)) {
		events.push_back(event);
	}
	return events;
}

void PitayaClient::dispatch(const Callable &p_on_event) {
	ERR_FAIL_COND_MSG(is_dispatching, "dispatch() works already: a function that it calls cannot call it.");
	// A function can forget the last reference to this object.
	const Ref<PitayaClient> self(this);
	is_dispatching = true;
	int64_t count = refused.size() + (line != nullptr ? int64_t(pitaya_line_count(line)) : 0);
	Dictionary event;
	for (; count > 0 && take(true, event); count--) {
		if (event["kind"] != Variant("push")) {
			p_on_event.callv(Array::make(event));
			continue;
		}
		// A listener can change the list.
		const Array called = Array(listeners.get(event["route"], Array())).duplicate();
		for (int64_t index = 0; index < called.size(); index++) {
			Callable(called[index]).callv(Array::make(event["body"]));
		}
	}
	is_dispatching = false;
}

void PitayaClient::on_route(const String &p_route, const Callable &p_listener) {
	ERR_FAIL_COND_MSG(!p_listener.is_valid(), "The listener is no function.");
	Array called = listeners.get(p_route, Array());
	called.push_back(p_listener);
	listeners[p_route] = called;
}

void PitayaClient::off_route(const String &p_route) {
	listeners.erase(p_route);
}

void PitayaClient::off_all_routes() {
	listeners.clear();
}

PitayaClient::State PitayaClient::get_state() const {
	return line == nullptr ? STATE_INITED : State(pitaya_line_state(line));
}

int PitayaClient::get_quality() const {
	return line == nullptr ? -1 : pitaya_line_quality(line);
}

String PitayaClient::get_serializer() const {
	return line == nullptr ? String() : String::utf8(pitaya_line_serializer(line));
}

void PitayaClient::close() {
	if (line != nullptr) {
		pitaya_line_close(line);
	}
}

PackedByteArray PitayaClient::encode_json(const Variant &p_value) {
	return pitaya_json::encode(p_value);
}

Variant PitayaClient::decode_json(const PackedByteArray &p_body) {
	return pitaya_json::decode(p_body);
}

Dictionary PitayaClient::decode_error(const PackedByteArray &p_body, const String &p_serializer) {
	return pitaya_decode_error(p_body, p_serializer == "json");
}

String PitayaClient::add_pinned_key(const String &p_certificate) {
	return pitaya_line_add_pinned_key(p_certificate.utf8().get_data());
}

String PitayaClient::add_pinned_key_file(const String &p_path) {
	return FileAccess::file_exists(p_path) ? add_pinned_key(FileAccess::get_file_as_string(p_path)) : String("PC_RC_NO_SUCH_FILE");
}

void PitayaClient::clear_pinned_keys() {
	pitaya_line_clear_pinned_keys();
}

void PitayaClient::skip_key_check(bool p_skip) {
	pitaya_line_skip_key_check(p_skip);
}

void PitayaClient::set_log_level(LogLevel p_level) {
	pitaya_line_set_log_level(p_level);
}

TypedArray<Dictionary> PitayaClient::poll_log() {
	TypedArray<Dictionary> lines;
	pitaya_line_poll_log(
			[](void *p_lines, int p_level, const char *p_text) {
				Dictionary line;
				line["level"] = p_level;
				line["text"] = String::utf8(p_text);
				static_cast<TypedArray<Dictionary> *>(p_lines)->push_back(line);
			},
			&lines);
	return lines;
}

void PitayaClient::_bind_methods() {
	ClassDB::bind_static_method("PitayaClient", D_METHOD("set_app", "platform", "version", "build_number"), &PitayaClient::set_app);
	ClassDB::bind_method(D_METHOD("open", "options"), &PitayaClient::open);
	ClassDB::bind_method(D_METHOD("request", "id", "route", "body", "timeout"), &PitayaClient::request, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("notify", "route", "body", "timeout"), &PitayaClient::notify, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("poll"), &PitayaClient::poll);
	ClassDB::bind_method(D_METHOD("dispatch", "on_event"), &PitayaClient::dispatch);
	ClassDB::bind_method(D_METHOD("on_route", "route", "listener"), &PitayaClient::on_route);
	ClassDB::bind_method(D_METHOD("off_route", "route"), &PitayaClient::off_route);
	ClassDB::bind_method(D_METHOD("off_all_routes"), &PitayaClient::off_all_routes);
	ClassDB::bind_method(D_METHOD("get_state"), &PitayaClient::get_state);
	ClassDB::bind_method(D_METHOD("get_quality"), &PitayaClient::get_quality);
	ClassDB::bind_method(D_METHOD("get_serializer"), &PitayaClient::get_serializer);
	ClassDB::bind_method(D_METHOD("close"), &PitayaClient::close);
	ClassDB::bind_static_method("PitayaClient", D_METHOD("encode_json", "value"), &PitayaClient::encode_json);
	ClassDB::bind_static_method("PitayaClient", D_METHOD("decode_json", "body"), &PitayaClient::decode_json);
	ClassDB::bind_static_method("PitayaClient", D_METHOD("decode_error", "body", "serializer"), &PitayaClient::decode_error);
	ClassDB::bind_static_method("PitayaClient", D_METHOD("add_pinned_key", "certificate"), &PitayaClient::add_pinned_key);
	ClassDB::bind_static_method("PitayaClient", D_METHOD("add_pinned_key_file", "path"), &PitayaClient::add_pinned_key_file);
	ClassDB::bind_static_method("PitayaClient", D_METHOD("clear_pinned_keys"), &PitayaClient::clear_pinned_keys);
	ClassDB::bind_static_method("PitayaClient", D_METHOD("skip_key_check", "skip"), &PitayaClient::skip_key_check);
	ClassDB::bind_static_method("PitayaClient", D_METHOD("set_log_level", "level"), &PitayaClient::set_log_level);
	ClassDB::bind_static_method("PitayaClient", D_METHOD("poll_log"), &PitayaClient::poll_log);

	BIND_ENUM_CONSTANT(STATE_INITED);
	BIND_ENUM_CONSTANT(STATE_CONNECTING);
	BIND_ENUM_CONSTANT(STATE_CONNECTED);
	BIND_ENUM_CONSTANT(STATE_DISCONNECTING);
	BIND_ENUM_CONSTANT(STATE_UNKNOWN);
	BIND_ENUM_CONSTANT(NETWORK_CLOSED);
	BIND_ENUM_CONSTANT(NETWORK_CONNECTING);
	BIND_ENUM_CONSTANT(NETWORK_FAIL_TO_CONNECT);
	BIND_ENUM_CONSTANT(NETWORK_CONNECTED);
	BIND_ENUM_CONSTANT(NETWORK_DISCONNECTED);
	BIND_ENUM_CONSTANT(NETWORK_TIMEOUT);
	BIND_ENUM_CONSTANT(NETWORK_ERROR);
	BIND_ENUM_CONSTANT(NETWORK_KICKED);
	BIND_ENUM_CONSTANT(LOG_DEBUG);
	BIND_ENUM_CONSTANT(LOG_INFO);
	BIND_ENUM_CONSTANT(LOG_WARN);
	BIND_ENUM_CONSTANT(LOG_ERROR);
	BIND_ENUM_CONSTANT(LOG_DISABLE);
}
