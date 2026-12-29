#include "pitaya_client.h"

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

	const CharString host_text = String(host).utf8();
	const CharString roots_text = ProjectSettings::get_singleton()->globalize_path(roots_file).utf8();
	const CharString user_text = JSON::stringify(user).utf8();
	pitaya_line_options options = {};
	options.host = host_text.get_data();
	options.port = int(port);
	options.roots_file = String(roots_file).is_empty() ? nullptr : roots_text.get_data();
	options.connect_timeout = int(connect_timeout);
	options.user = Dictionary(user).is_empty() ? nullptr : user_text.get_data();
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

TypedArray<Dictionary> PitayaClient::poll() {
	static const char *const kinds[] = { "connected", "answer", "refused", "no_answer", "push", "closed", "not_sent" };
	static const char *const reasons[] = { "failed", "lost", "kicked", "closed" };
	TypedArray<Dictionary> events = refused;
	refused = TypedArray<Dictionary>();
	pitaya_line_event from;
	while (line != nullptr && pitaya_line_poll(line, &from)) {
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
				event["reason"] = reasons[from.reason];
				event["error"] = String::utf8(from.error);
				event["description"] = String::utf8(from.description);
				break;
			case PITAYA_LINE_NOT_SENT:
				event = not_sent(String::utf8(from.route), from.error);
				break;
		}
		events.push_back(event);
	}
	return events;
}

void PitayaClient::close() {
	if (line != nullptr) {
		pitaya_line_close(line);
	}
}

void PitayaClient::_bind_methods() {
	ClassDB::bind_static_method("PitayaClient", D_METHOD("set_app", "platform", "version", "build_number"), &PitayaClient::set_app);
	ClassDB::bind_method(D_METHOD("open", "options"), &PitayaClient::open);
	ClassDB::bind_method(D_METHOD("request", "id", "route", "body", "timeout"), &PitayaClient::request, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("notify", "route", "body", "timeout"), &PitayaClient::notify, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("poll"), &PitayaClient::poll);
	ClassDB::bind_method(D_METHOD("close"), &PitayaClient::close);
}
