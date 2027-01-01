#pragma once

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include <map>
#include <memory>

// The class PitayaClient of the client for Unity, for Godot. Each function calls the one of libpitaya, and what libpitaya tells on its own thread waits for
// poll(), which gives it to the game. There is no other rule in here.
class PitayaClient : public godot::RefCounted {
	GDCLASS(PitayaClient, godot::RefCounted)

public:
	enum State {
		STATE_INITED,
		STATE_CONNECTING,
		STATE_CONNECTED,
		STATE_DISCONNECTING,
		STATE_UNKNOWN,
	};

	enum NetworkState {
		NETWORK_STATE_CLOSED,
		NETWORK_STATE_CONNECTING,
		NETWORK_STATE_FAIL_TO_CONNECT,
		NETWORK_STATE_CONNECTED,
		NETWORK_STATE_DISCONNECTED,
		NETWORK_STATE_TIMEOUT,
		NETWORK_STATE_ERROR,
		NETWORK_STATE_KICKED,
	};

	enum LogLevel {
		LOG_LEVEL_DEBUG,
		LOG_LEVEL_INFO,
		LOG_LEVEL_WARN,
		LOG_LEVEL_ERROR,
		LOG_LEVEL_DISABLE,
	};

private:
	struct Callbacks {
		godot::Callable action;
		godot::Callable error_action;
	};

	struct Event;
	struct Queue;

	// The callbacks of libpitaya write into it, and it lives until the thread of libpitaya ends.
	std::shared_ptr<Queue> queue;
	uint32_t last_request = 0;
	std::map<uint32_t, Callbacks> requests;
	// The name of a route, and an Array with its functions.
	godot::Dictionary routes;
	bool is_polling = false;

	bool enable_tls = false;
	bool enable_reconnect = false;
	int connection_timeout = 30;
	int reconnect_max_retry = -1;
	int reconnect_delay = 2;
	int reconnect_delay_max = 30;
	bool reconnect_exponential_backoff = true;
	bool disable_compression = false;
	bool auto_poll = true;

	bool create_client();
	bool can_change() const;
	void start_auto_poll();
	void deliver(const Event &p_event);
	void deliver_network_event(const Event &p_event);

protected:
	static void _bind_methods();

public:
	PitayaClient();
	~PitayaClient();
	// Waits for the threads that close a connection, but not for ever.
	static void stop();

	void set_enable_tls(bool p_enable);
	bool is_tls_enabled() const { return enable_tls; }
	void set_enable_reconnect(bool p_enable);
	bool is_reconnect_enabled() const { return enable_reconnect; }
	void set_connection_timeout(int p_seconds);
	int get_connection_timeout() const { return connection_timeout; }
	void set_reconnect_max_retry(int p_count);
	int get_reconnect_max_retry() const { return reconnect_max_retry; }
	void set_reconnect_delay(int p_seconds);
	int get_reconnect_delay() const { return reconnect_delay; }
	void set_reconnect_delay_max(int p_seconds);
	int get_reconnect_delay_max() const { return reconnect_delay_max; }
	void set_reconnect_exponential_backoff(bool p_enable);
	bool is_reconnect_exponential_backoff() const { return reconnect_exponential_backoff; }
	void set_disable_compression(bool p_disable);
	bool is_compression_disabled() const { return disable_compression; }
	void set_auto_poll(bool p_enable);
	bool is_auto_poll() const { return auto_poll; }

	godot::Error set_certificate_path(const godot::String &p_path, const godot::String &p_folder);
	godot::Error connect_to_host(const godot::String &p_host, int p_port, const godot::Dictionary &p_handshake_opts);
	void disconnect_from_host();
	void request(const godot::String &p_route, const godot::PackedByteArray &p_msg, const godot::Callable &p_action, const godot::Callable &p_error_action, int p_timeout);
	void notify(const godot::String &p_route, const godot::PackedByteArray &p_msg, int p_timeout);
	void on_route(const godot::String &p_route, const godot::Callable &p_action);
	void off_route(const godot::String &p_route);
	void remove_all_on_route_events();
	void clear_all_callbacks();
	void poll();

	State get_state() const;
	int get_quality() const;
	godot::String get_serializer() const;

	static godot::Error add_pinned_public_key_from_certificate_string(const godot::String &p_certificate);
	static godot::Error add_pinned_public_key_from_certificate_file(const godot::String &p_path);
	static void skip_key_pin_check(bool p_skip);
	static void clear_pinned_public_keys();
	static void set_log_level(LogLevel p_level);
	static void set_log_function(const godot::Callable &p_function);
	static void update_client_info(const godot::String &p_platform, const godot::String &p_build_number, const godot::String &p_version);
	static godot::String get_lib_version();
};

VARIANT_ENUM_CAST(PitayaClient::State);
VARIANT_ENUM_CAST(PitayaClient::NetworkState);
VARIANT_ENUM_CAST(PitayaClient::LogLevel);
