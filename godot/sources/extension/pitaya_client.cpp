#include "pitaya_client.h"

#include "library.h"
#include "pitaya_error.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/scene_tree.hpp>

#include <pitaya.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <csignal>
#endif

using namespace godot;

// What one callback of libpitaya told, with no type of Godot: a callback runs on the thread of libpitaya.
struct PitayaClient::Event {
	enum Kind {
		ANSWER,
		REQUEST_ERROR,
		NOTIFY_ERROR,
		PUSH,
		NETWORK,
	};

	Kind kind;
	// The number of a request, or PC_EV_* of an event of the network.
	uint32_t id = 0;
	// PC_RC_* of an error.
	int code = PC_RC_OK;
	// libpitaya did not take the message: no callback told the error.
	bool is_refused = false;
	bool is_json = false;
	// The body of an answer, of a push, or of an error of the server.
	std::string body;
	// The route of a push or of a notify, or the error of an event of the network.
	std::string text;
	std::string description;
};

struct PitayaClient::Queue {
	pc_client_t *client = nullptr;
	// Nobody calls libpitaya with this lock: libpitaya has its own locks while it calls a callback.
	std::mutex mutex;
	std::vector<Event> events;

	void add(Event &&p_event) {
		std::lock_guard<std::mutex> lock(mutex);
		events.push_back(std::move(p_event));
	}

	static Queue &of(const pc_client_t *p_client) { return *static_cast<Queue *>(pc_client_ex_data(p_client)); }

	static std::string copy(const pc_buf_t *p_body) {
		return p_body != nullptr && p_body->base != nullptr && p_body->len > 0 ? std::string(reinterpret_cast<const char *>(p_body->base), size_t(p_body->len)) : std::string();
	}

	// The data of a request is its number.
	static uint32_t number_of(const pc_request_t *p_request) { return uint32_t(reinterpret_cast<uintptr_t>(pc_request_ex_data(p_request))); }

	static void on_answer(const pc_request_t *p_request, const pc_buf_t *p_body) {
		Event event{ Event::ANSWER, number_of(p_request) };
		event.body = copy(p_body);
		of(pc_request_client(p_request)).add(std::move(event));
	}

	static void on_request_error(const pc_request_t *p_request, const pc_error_t *p_error) {
		pc_client_t *client = pc_request_client(p_request);
		Event event{ Event::REQUEST_ERROR, number_of(p_request), p_error->code };
		if (p_error->code == PC_RC_SERVER_ERROR) {
			event.body = copy(&p_error->payload);
			event.is_json = serializer_of(client) == "json";
		}
		of(client).add(std::move(event));
	}

	static void on_notify_error(const pc_notify_t *p_notify, const pc_error_t *p_error) {
		Event event{ Event::NOTIFY_ERROR, 0, p_error->code };
		event.text = pc_notify_route(p_notify);
		of(pc_notify_client(p_notify)).add(std::move(event));
	}

	static void on_push(pc_client_t *p_client, const char *p_route, const pc_buf_t *p_body) {
		Event event{ Event::PUSH };
		event.text = p_route;
		event.body = copy(p_body);
		of(p_client).add(std::move(event));
	}

	static void on_network_event(pc_client_t *p_client, int p_type, void *, const char *p_error, const char *p_description) {
		Event event{ Event::NETWORK, uint32_t(p_type) };
		event.text = p_error != nullptr ? p_error : "";
		event.description = p_description != nullptr ? p_description : "";
		of(p_client).add(std::move(event));
	}

	static std::string serializer_of(pc_client_t *p_client) {
		const char *name = pc_client_serializer(p_client);
		const std::string copy = name != nullptr ? name : "";
		pc_client_free_serializer(name);
		return copy;
	}
};

namespace {

// How many connections close now, each on a thread of its own. Never destroyed: such a thread can live longer than the engine.
std::mutex &closing_mutex = *new std::mutex;
std::condition_variable &closing_changed = *new std::condition_variable;
int closing = 0;

// A write to a connection that the server closed gives the signal SIGPIPE, which ends the app on Linux. A thread that starts while this object lives does not
// get it.
class NoPipeSignal {
#ifndef _WIN32
	sigset_t before;

public:
	NoPipeSignal() {
		sigset_t pipe;
		sigemptyset(&pipe);
		sigaddset(&pipe, SIGPIPE);
		pthread_sigmask(SIG_BLOCK, &pipe, &before);
	}
	~NoPipeSignal() { pthread_sigmask(SIG_SETMASK, &before, nullptr); }
#endif
};

Error to_error(int p_code) {
	switch (p_code) {
		case PC_RC_OK:
			return OK;
		case PC_RC_INVALID_ARG:
		case PC_RC_INVALID_JSON:
			return ERR_INVALID_PARAMETER;
		case PC_RC_INVALID_STATE:
			return ERR_BUSY;
		default:
			return FAILED;
	}
}

PackedByteArray to_bytes(const std::string &p_body) {
	PackedByteArray bytes;
	bytes.resize(int64_t(p_body.size()));
	if (!p_body.empty()) {
		memcpy(bytes.ptrw(), p_body.data(), p_body.size());
	}
	return bytes;
}

} // namespace

PitayaClient::PitayaClient() :
		queue(std::make_shared<Queue>()) {}

// pc_client_cleanup() waits for the thread of libpitaya, which can look for the address of the host for many seconds. So the game does not wait for it.
PitayaClient::~PitayaClient() {
	if (queue->client == nullptr) {
		return;
	}
	{
		std::lock_guard<std::mutex> lock(closing_mutex);
		closing++;
	}
	std::thread([queue = queue] {
		pc_client_cleanup(queue->client);
		std::lock_guard<std::mutex> lock(closing_mutex);
		closing--;
		closing_changed.notify_all();
	}).detach();
}

void PitayaClient::stop() {
	std::unique_lock<std::mutex> lock(closing_mutex);
	closing_changed.wait_for(lock, std::chrono::seconds(1), [] { return closing == 0; });
}

// libpitaya reads its options one time, when it makes the client.
bool PitayaClient::can_change() const {
	ERR_FAIL_COND_V_MSG(queue->client != nullptr, false, "Set this option before the first connect_to_host().");
	return true;
}

void PitayaClient::set_enable_tls(bool p_enable) {
	if (can_change()) {
		enable_tls = p_enable;
	}
}

void PitayaClient::set_enable_reconnect(bool p_enable) {
	if (can_change()) {
		enable_reconnect = p_enable;
	}
}

void PitayaClient::set_connection_timeout(int p_seconds) {
	ERR_FAIL_COND_MSG(p_seconds != PC_WITHOUT_TIMEOUT && p_seconds < 1, "The time is 1 second or more, or -1 for no limit.");
	if (can_change()) {
		connection_timeout = p_seconds;
	}
}

void PitayaClient::set_reconnect_max_retry(int p_count) {
	ERR_FAIL_COND_MSG(p_count < PC_ALWAYS_RETRY, "The number is 0 or more, or -1 for no limit.");
	if (can_change()) {
		reconnect_max_retry = p_count;
	}
}

// libpitaya divides by the time.
void PitayaClient::set_reconnect_delay(int p_seconds) {
	ERR_FAIL_COND_MSG(p_seconds < 1, "The time is 1 second or more.");
	if (can_change()) {
		reconnect_delay = p_seconds;
	}
}

void PitayaClient::set_reconnect_delay_max(int p_seconds) {
	ERR_FAIL_COND_MSG(p_seconds < 1, "The time is 1 second or more.");
	if (can_change()) {
		reconnect_delay_max = p_seconds;
	}
}

void PitayaClient::set_reconnect_exponential_backoff(bool p_enable) {
	if (can_change()) {
		reconnect_exponential_backoff = p_enable;
	}
}

void PitayaClient::set_disable_compression(bool p_disable) {
	if (can_change()) {
		disable_compression = p_disable;
	}
}

void PitayaClient::set_auto_poll(bool p_enable) {
	auto_poll = p_enable;
	if (p_enable) {
		if (queue->client != nullptr) {
			start_auto_poll();
		}
		return;
	}
	SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
	const Callable function(this, "poll");
	if (tree != nullptr && tree->is_connected("process_frame", function)) {
		tree->disconnect("process_frame", function);
	}
}

void PitayaClient::start_auto_poll() {
	if (!auto_poll) {
		return;
	}
	SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
	ERR_FAIL_NULL_MSG(tree, "There is no SceneTree that could call poll(). Set auto_poll to false, and call poll() yourself.");
	const Callable function(this, "poll");
	if (!tree->is_connected("process_frame", function)) {
		tree->connect("process_frame", function);
	}
}

// libpitaya reads only a file of the system. A file in res:// of an app is none, so this makes a copy for the moment of the call.
Error PitayaClient::set_certificate_path(const String &p_path, const String &p_folder) {
	library::start();
	Ref<FileAccess> copy;
	CharString file;
	if (!p_path.is_empty()) {
		const PackedByteArray content = FileAccess::get_file_as_bytes(p_path);
		ERR_FAIL_COND_V_MSG(content.is_empty(), ERR_FILE_CANT_READ, "No certificate in " + p_path);
		copy = FileAccess::create_temp(FileAccess::WRITE, "pitaya", "pem");
		ERR_FAIL_COND_V(copy.is_null(), ERR_FILE_CANT_WRITE);
		copy->store_buffer(content);
		copy->flush();
		file = copy->get_path_absolute().utf8();
	}
	const CharString folder = ProjectSettings::get_singleton()->globalize_path(p_folder).utf8();
	const int code = tr_uv_tls_set_ca_file(p_path.is_empty() ? nullptr : file.get_data(), p_folder.is_empty() ? nullptr : folder.get_data());
	ERR_FAIL_COND_V_MSG(code != PC_RC_OK, ERR_INVALID_DATA, "libpitaya cannot read the certificate " + p_path + p_folder);
	if (queue->client == nullptr) {
		enable_tls = true;
	}
	return OK;
}

bool PitayaClient::create_client() {
	library::start();
	pc_client_config_t config = PC_CLIENT_CONFIG_DEFAULT;
	config.conn_timeout = connection_timeout;
	config.enable_reconn = enable_reconnect;
	config.reconn_max_retry = reconnect_max_retry;
	config.reconn_delay = reconnect_delay;
	config.reconn_delay_max = reconnect_delay_max;
	config.reconn_exp_backoff = reconnect_exponential_backoff;
	config.transport_name = enable_tls ? PC_TR_NAME_UV_TLS : PC_TR_NAME_UV_TCP;
	config.disable_compression = disable_compression;
	NoPipeSignal no_signal;
	const pc_client_init_result_t result = pc_client_init(queue.get(), &config);
	ERR_FAIL_COND_V_MSG(result.rc != PC_RC_OK, false, String("libpitaya cannot make a client: ") + pc_client_rc_str(result.rc));
	queue->client = result.client;
	pc_client_add_ev_handler(queue->client, Queue::on_network_event, nullptr, nullptr);
	pc_client_set_push_handler(queue->client, Queue::on_push);
	return true;
}

Error PitayaClient::connect_to_host(const String &p_host, int p_port, const Dictionary &p_handshake_opts) {
	start_auto_poll();
	if (queue->client == nullptr && !create_client()) {
		return FAILED;
	}
	const CharString opts = JSON::stringify(p_handshake_opts).utf8();
	return to_error(pc_client_connect(queue->client, p_host.utf8().get_data(), p_port, p_handshake_opts.is_empty() ? nullptr : opts.get_data()));
}

void PitayaClient::disconnect_from_host() {
	if (queue->client != nullptr) {
		pc_client_disconnect(queue->client);
	}
}

void PitayaClient::request(const String &p_route, const PackedByteArray &p_msg, const Callable &p_action, const Callable &p_error_action, int p_timeout) {
	start_auto_poll();
	const uint32_t number = ++last_request;
	requests[number] = { p_action, p_error_action };
	const int code = queue->client == nullptr
			? PC_RC_INVALID_STATE
			: pc_binary_request_with_timeout(queue->client, p_route.utf8().get_data(), const_cast<uint8_t *>(p_msg.ptr()), p_msg.size(),
					  reinterpret_cast<void *>(uintptr_t(number)), p_timeout, Queue::on_answer, Queue::on_request_error);
	if (code != PC_RC_OK) {
		queue->add({ Event::REQUEST_ERROR, number, code, true });
	}
}

void PitayaClient::notify(const String &p_route, const PackedByteArray &p_msg, int p_timeout) {
	start_auto_poll();
	const CharString route = p_route.utf8();
	const int code = queue->client == nullptr
			? PC_RC_INVALID_STATE
			: pc_binary_notify_with_timeout(queue->client, route.get_data(), const_cast<uint8_t *>(p_msg.ptr()), p_msg.size(), nullptr, p_timeout, Queue::on_notify_error);
	if (code != PC_RC_OK) {
		Event event{ Event::NOTIFY_ERROR, 0, code, true };
		event.text = route.get_data();
		queue->add(std::move(event));
	}
}

void PitayaClient::on_route(const String &p_route, const Callable &p_action) {
	ERR_FAIL_COND_MSG(!p_action.is_valid(), "The action is no function.");
	Array actions = routes.get(p_route, Array());
	actions.push_back(p_action);
	routes[p_route] = actions;
}

void PitayaClient::off_route(const String &p_route) {
	routes.erase(p_route);
}

void PitayaClient::remove_all_on_route_events() {
	routes.clear();
}

void PitayaClient::clear_all_callbacks() {
	requests.clear();
}

void PitayaClient::poll() {
	ERR_FAIL_COND_MSG(is_polling, "poll() works already: a function that it calls cannot call it.");
	// A function of the game can let the last reference go. Then the rest of the events has no reader.
	const Ref<PitayaClient> self(this);
	is_polling = true;
	library::deliver_log();
	std::vector<Event> events;
	{
		std::lock_guard<std::mutex> lock(queue->mutex);
		events.swap(queue->events);
	}
	for (const Event &event : events) {
		if (get_reference_count() == 1) {
			break;
		}
		deliver(event);
	}
	is_polling = false;
}

void PitayaClient::deliver(const Event &p_event) {
	switch (p_event.kind) {
		case Event::ANSWER:
		case Event::REQUEST_ERROR: {
			const auto found = requests.find(p_event.id);
			if (found == requests.end()) {
				return;
			}
			const Callbacks callbacks = found->second;
			requests.erase(found);
			if (p_event.kind == Event::ANSWER) {
				if (callbacks.action.is_valid()) {
					callbacks.action.call(to_bytes(p_event.body));
				}
			} else if (callbacks.error_action.is_valid()) {
				callbacks.error_action.call(p_event.code == PC_RC_SERVER_ERROR
								? PitayaError::decode(to_bytes(p_event.body), p_event.is_json)
								: PitayaError::create(pc_client_rc_str(p_event.code), p_event.is_refused ? "Failed to send request" : "Internal Pitaya error"));
			}
			break;
		}
		case Event::NOTIFY_ERROR:
			emit_signal("notify_failed", String::utf8(p_event.text.c_str()),
					PitayaError::create(pc_client_rc_str(p_event.code), p_event.is_refused ? "Failed to send notify" : "Internal Pitaya error"));
			break;
		case Event::PUSH: {
			// An action can change the list.
			const Array actions = Array(routes.get(String::utf8(p_event.text.c_str()), Array())).duplicate();
			const PackedByteArray body = to_bytes(p_event.body);
			for (int64_t index = 0; index < actions.size(); index++) {
				const Callable action = actions[index];
				if (action.is_valid()) {
					action.call(body);
				}
			}
			break;
		}
		case Event::NETWORK:
			deliver_network_event(p_event);
			break;
	}
}

// The same states and errors as in the client for Unity. Unity does not tell the two events of the option enable_reconnect.
void PitayaClient::deliver_network_event(const Event &p_event) {
	const Ref<PitayaNetworkError> error = PitayaNetworkError::create(String::utf8(p_event.text.c_str()), String::utf8(p_event.description.c_str()));
	switch (p_event.id) {
		case PC_EV_CONNECTED:
			emit_signal("network_state_changed", NETWORK_STATE_CONNECTED, Variant());
			break;
		case PC_EV_CONNECT_ERROR:
		case PC_EV_CONNECT_FAILED:
			emit_signal("network_state_changed", NETWORK_STATE_FAIL_TO_CONNECT, error);
			break;
		case PC_EV_DISCONNECT:
			emit_signal("network_state_changed", NETWORK_STATE_DISCONNECTED, Variant());
			break;
		case PC_EV_KICKED_BY_SERVER:
			emit_signal("network_state_changed", NETWORK_STATE_KICKED, Variant());
			emit_signal("network_state_changed", NETWORK_STATE_DISCONNECTED, Variant());
			break;
		case PC_EV_UNEXPECTED_DISCONNECT:
			emit_signal("network_state_changed", NETWORK_STATE_DISCONNECTED, error);
			break;
		case PC_EV_PROTO_ERROR:
			emit_signal("network_state_changed", NETWORK_STATE_ERROR, error);
			break;
		case PC_EV_RECONNECT_STARTED:
			emit_signal("reconnect_started");
			break;
		case PC_EV_RECONNECT_FAILED:
			emit_signal("reconnect_failed", error);
			break;
	}
}

PitayaClient::State PitayaClient::get_state() const {
	return queue->client == nullptr ? STATE_INITED : State(pc_client_state(queue->client));
}

int PitayaClient::get_quality() const {
	return queue->client == nullptr ? -1 : pc_client_conn_quality(queue->client);
}

String PitayaClient::get_serializer() const {
	return queue->client == nullptr ? String() : String::utf8(Queue::serializer_of(queue->client).c_str());
}

Error PitayaClient::add_pinned_public_key_from_certificate_string(const String &p_certificate) {
	library::start();
	const Error error = to_error(pc_lib_add_pinned_public_key_from_certificate_string(p_certificate.utf8().get_data()));
	if (error == OK) {
		pc_lib_skip_key_pin_check(false);
	}
	return error;
}

Error PitayaClient::add_pinned_public_key_from_certificate_file(const String &p_path) {
	const String certificate = FileAccess::get_file_as_string(p_path);
	ERR_FAIL_COND_V_MSG(certificate.is_empty(), ERR_FILE_CANT_READ, "No certificate in " + p_path);
	return add_pinned_public_key_from_certificate_string(certificate);
}

void PitayaClient::skip_key_pin_check(bool p_skip) {
	library::start();
	pc_lib_skip_key_pin_check(p_skip);
}

void PitayaClient::clear_pinned_public_keys() {
	library::start();
	pc_lib_clear_pinned_public_keys();
}

void PitayaClient::set_log_level(LogLevel p_level) {
	library::set_log_level(p_level);
}

void PitayaClient::set_log_function(const Callable &p_function) {
	library::set_log_function(p_function);
}

void PitayaClient::update_client_info(const String &p_platform, const String &p_build_number, const String &p_version) {
	library::update_client_info(p_platform, p_build_number, p_version);
}

String PitayaClient::get_lib_version() {
	return pc_lib_version_str();
}

void PitayaClient::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enable_tls", "enable"), &PitayaClient::set_enable_tls);
	ClassDB::bind_method(D_METHOD("is_tls_enabled"), &PitayaClient::is_tls_enabled);
	ClassDB::bind_method(D_METHOD("set_enable_reconnect", "enable"), &PitayaClient::set_enable_reconnect);
	ClassDB::bind_method(D_METHOD("is_reconnect_enabled"), &PitayaClient::is_reconnect_enabled);
	ClassDB::bind_method(D_METHOD("set_connection_timeout", "seconds"), &PitayaClient::set_connection_timeout);
	ClassDB::bind_method(D_METHOD("get_connection_timeout"), &PitayaClient::get_connection_timeout);
	ClassDB::bind_method(D_METHOD("set_reconnect_max_retry", "count"), &PitayaClient::set_reconnect_max_retry);
	ClassDB::bind_method(D_METHOD("get_reconnect_max_retry"), &PitayaClient::get_reconnect_max_retry);
	ClassDB::bind_method(D_METHOD("set_reconnect_delay", "seconds"), &PitayaClient::set_reconnect_delay);
	ClassDB::bind_method(D_METHOD("get_reconnect_delay"), &PitayaClient::get_reconnect_delay);
	ClassDB::bind_method(D_METHOD("set_reconnect_delay_max", "seconds"), &PitayaClient::set_reconnect_delay_max);
	ClassDB::bind_method(D_METHOD("get_reconnect_delay_max"), &PitayaClient::get_reconnect_delay_max);
	ClassDB::bind_method(D_METHOD("set_reconnect_exponential_backoff", "enable"), &PitayaClient::set_reconnect_exponential_backoff);
	ClassDB::bind_method(D_METHOD("is_reconnect_exponential_backoff"), &PitayaClient::is_reconnect_exponential_backoff);
	ClassDB::bind_method(D_METHOD("set_disable_compression", "disable"), &PitayaClient::set_disable_compression);
	ClassDB::bind_method(D_METHOD("is_compression_disabled"), &PitayaClient::is_compression_disabled);
	ClassDB::bind_method(D_METHOD("set_auto_poll", "enable"), &PitayaClient::set_auto_poll);
	ClassDB::bind_method(D_METHOD("is_auto_poll"), &PitayaClient::is_auto_poll);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enable_tls"), "set_enable_tls", "is_tls_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enable_reconnect"), "set_enable_reconnect", "is_reconnect_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "connection_timeout"), "set_connection_timeout", "get_connection_timeout");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "reconnect_max_retry"), "set_reconnect_max_retry", "get_reconnect_max_retry");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "reconnect_delay"), "set_reconnect_delay", "get_reconnect_delay");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "reconnect_delay_max"), "set_reconnect_delay_max", "get_reconnect_delay_max");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "reconnect_exponential_backoff"), "set_reconnect_exponential_backoff", "is_reconnect_exponential_backoff");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "disable_compression"), "set_disable_compression", "is_compression_disabled");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_poll"), "set_auto_poll", "is_auto_poll");

	ClassDB::bind_method(D_METHOD("set_certificate_path", "path", "folder"), &PitayaClient::set_certificate_path, DEFVAL(""));
	ClassDB::bind_method(D_METHOD("connect_to_host", "host", "port", "handshake_opts"), &PitayaClient::connect_to_host, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("disconnect_from_host"), &PitayaClient::disconnect_from_host);
	ClassDB::bind_method(D_METHOD("request", "route", "msg", "action", "error_action", "timeout"), &PitayaClient::request, DEFVAL(Callable()), DEFVAL(PC_WITHOUT_TIMEOUT));
	ClassDB::bind_method(D_METHOD("notify", "route", "msg", "timeout"), &PitayaClient::notify, DEFVAL(PC_WITHOUT_TIMEOUT));
	ClassDB::bind_method(D_METHOD("on_route", "route", "action"), &PitayaClient::on_route);
	ClassDB::bind_method(D_METHOD("off_route", "route"), &PitayaClient::off_route);
	ClassDB::bind_method(D_METHOD("remove_all_on_route_events"), &PitayaClient::remove_all_on_route_events);
	ClassDB::bind_method(D_METHOD("clear_all_callbacks"), &PitayaClient::clear_all_callbacks);
	ClassDB::bind_method(D_METHOD("poll"), &PitayaClient::poll);
	ClassDB::bind_method(D_METHOD("get_state"), &PitayaClient::get_state);
	ClassDB::bind_method(D_METHOD("get_quality"), &PitayaClient::get_quality);
	ClassDB::bind_method(D_METHOD("get_serializer"), &PitayaClient::get_serializer);
	ADD_PROPERTY(PropertyInfo(Variant::INT, "state", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT, "PitayaClient.State"), "", "get_state");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "quality"), "", "get_quality");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "serializer"), "", "get_serializer");

	ClassDB::bind_static_method("PitayaClient", D_METHOD("add_pinned_public_key_from_certificate_string", "certificate"), &PitayaClient::add_pinned_public_key_from_certificate_string);
	ClassDB::bind_static_method("PitayaClient", D_METHOD("add_pinned_public_key_from_certificate_file", "path"), &PitayaClient::add_pinned_public_key_from_certificate_file);
	ClassDB::bind_static_method("PitayaClient", D_METHOD("skip_key_pin_check", "should_skip"), &PitayaClient::skip_key_pin_check);
	ClassDB::bind_static_method("PitayaClient", D_METHOD("clear_pinned_public_keys"), &PitayaClient::clear_pinned_public_keys);
	ClassDB::bind_static_method("PitayaClient", D_METHOD("set_log_level", "level"), &PitayaClient::set_log_level);
	ClassDB::bind_static_method("PitayaClient", D_METHOD("set_log_function", "function"), &PitayaClient::set_log_function);
	ClassDB::bind_static_method("PitayaClient", D_METHOD("update_client_info", "platform", "build_number", "version"), &PitayaClient::update_client_info);
	ClassDB::bind_static_method("PitayaClient", D_METHOD("get_lib_version"), &PitayaClient::get_lib_version);

	const PropertyInfo network_error(Variant::OBJECT, "error", PROPERTY_HINT_RESOURCE_TYPE, "PitayaNetworkError", PROPERTY_USAGE_DEFAULT, "PitayaNetworkError");
	ADD_SIGNAL(MethodInfo("network_state_changed", PropertyInfo(Variant::INT, "state", PROPERTY_HINT_ENUM, "", PROPERTY_USAGE_DEFAULT | PROPERTY_USAGE_CLASS_IS_ENUM, "PitayaClient.NetworkState"), network_error));
	ADD_SIGNAL(MethodInfo("notify_failed", PropertyInfo(Variant::STRING, "route"), PropertyInfo(Variant::OBJECT, "error", PROPERTY_HINT_RESOURCE_TYPE, "PitayaError", PROPERTY_USAGE_DEFAULT, "PitayaError")));
	ADD_SIGNAL(MethodInfo("reconnect_started"));
	ADD_SIGNAL(MethodInfo("reconnect_failed", network_error));

	BIND_ENUM_CONSTANT(STATE_INITED);
	BIND_ENUM_CONSTANT(STATE_CONNECTING);
	BIND_ENUM_CONSTANT(STATE_CONNECTED);
	BIND_ENUM_CONSTANT(STATE_DISCONNECTING);
	BIND_ENUM_CONSTANT(STATE_UNKNOWN);
	BIND_ENUM_CONSTANT(NETWORK_STATE_CLOSED);
	BIND_ENUM_CONSTANT(NETWORK_STATE_CONNECTING);
	BIND_ENUM_CONSTANT(NETWORK_STATE_FAIL_TO_CONNECT);
	BIND_ENUM_CONSTANT(NETWORK_STATE_CONNECTED);
	BIND_ENUM_CONSTANT(NETWORK_STATE_DISCONNECTED);
	BIND_ENUM_CONSTANT(NETWORK_STATE_TIMEOUT);
	BIND_ENUM_CONSTANT(NETWORK_STATE_ERROR);
	BIND_ENUM_CONSTANT(NETWORK_STATE_KICKED);
	BIND_ENUM_CONSTANT(LOG_LEVEL_DEBUG);
	BIND_ENUM_CONSTANT(LOG_LEVEL_INFO);
	BIND_ENUM_CONSTANT(LOG_LEVEL_WARN);
	BIND_ENUM_CONSTANT(LOG_LEVEL_ERROR);
	BIND_ENUM_CONSTANT(LOG_LEVEL_DISABLE);
}
