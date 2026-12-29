#ifndef PITAYA_CLIENT_H
#define PITAYA_CLIENT_H

#include "pitaya_line.h"

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/binder_common.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>

// One connection to a Pitaya server for a script. A new try is a new object, and the connection ends when the object goes away. It gives and
// takes bytes: the caller knows the serializer. Use one object only from one thread.
class PitayaClient : public godot::RefCounted {
	GDCLASS(PitayaClient, godot::RefCounted)

public:
	// The numbers of the client for Unity: PitayaClientState, PitayaNetWorkState and PitayaLogLevel.
	enum State {
		STATE_INITED,
		STATE_CONNECTING,
		STATE_CONNECTED,
		STATE_DISCONNECTING,
		STATE_UNKNOWN,
	};
	enum NetworkState {
		NETWORK_CLOSED,
		NETWORK_CONNECTING,
		NETWORK_FAIL_TO_CONNECT,
		NETWORK_CONNECTED,
		NETWORK_DISCONNECTED,
		NETWORK_TIMEOUT,
		NETWORK_ERROR,
		NETWORK_KICKED,
	};
	enum LogLevel {
		LOG_DEBUG,
		LOG_INFO,
		LOG_WARN,
		LOG_ERROR,
		LOG_DISABLE,
	};

	~PitayaClient();

	// The app, for the handshake of each connection that opens after it.
	static void set_app(const godot::String &p_platform, const godot::String &p_version, const godot::String &p_build_number);

	// Starts the connection: poll() gives its result. Gives "", or the name of the option that is missing or wrong.
	// - host: String, port: int.
	// - roots_file: String, a file (also user://) with the certificates (PEM) of the issuers that the client trusts. "" is a connection with no
	//   TLS, for a server on the own computer. libpitaya does not compare the host with the name in the certificate of the server: use a file
	//   with only your own issuer, not with issuers that give certificates to everybody.
	// - connect_timeout: int, seconds. 30 if it is missing.
	// - user: Dictionary, the player for the handshake. It can be missing.
	// - reconnect: bool. True: the client connects again by itself when the connection breaks or does not open, for ever, with 1 to 44 seconds between
	//   two tries. It is false if it is missing.
	godot::String open(const godot::Dictionary &p_options);

	// Asks the server. poll() gives one "answer", "refused" or "no_answer" with this id: a new one for each request of this object. A request
	// before "connected" waits. p_timeout: seconds, 0 for no limit.
	void request(uint32_t p_id, const godot::String &p_route, const godot::PackedByteArray &p_body, int32_t p_timeout);

	// Sends a message that gets no answer. Requests and notifies go out in the order of their calls, and a notify before "connected" waits. poll()
	// gives nothing for one that went out, and one "not_sent" for one that libpitaya could not send. No "not_sent" is no proof that the server got
	// it: what is on its way at the end of the connection is lost. p_timeout: seconds, 0 for no limit. It counts while the server does not read.
	void notify(const godot::String &p_route, const godot::PackedByteArray &p_body, int32_t p_timeout);

	// Gives all events since the last call, in their order. The key "kind" has one of these texts:
	// - "connected".
	// - "answer", and "refused" for an answer with an error of the server: id, route, body.
	// - "no_answer": id, code (for example "PC_RC_TIMEOUT").
	// - "push": route, body.
	// - "not_sent", for a notify that did not go out, or not in time: route, code. At the end it comes after "closed", perhaps only in a later call,
	//   and before it after close(). With the option reconnect it can come after "closed" in both cases.
	// - "closed", one time: reason is "failed" (it was never connected), "lost", "kicked" or "closed" (after close()). error and description
	//   are the texts of libpitaya.
	// - "broken", only with the option reconnect: the connection broke (reason "lost") or did not open ("failed"), and the client tries again by itself.
	//   error and description as for "closed". The open requests get "no_answer" with PC_RC_RESET, also those that wait for the connection when a try
	//   fails. "connected" comes again after a good try. "closed" stays the end: after close(), when the server removed the player, or when the server
	//   or the client refused the handshake.
	godot::TypedArray<godot::Dictionary> poll();

	// The second way to take the events, one time in each frame: it calls a function for each event that waits now, in their order. Use poll() or
	// dispatch() for one object, not both. An event that comes while it works waits for the next call.
	// - "push": it calls each listener of the route (on_route()) with the body. With no listener the push goes away.
	// - All others: it calls p_on_event with the event of poll(). "connected", "broken" and "closed" have two more keys: network_state, what the client
	//   for Unity calls this event (NetworkState), and state, the state of the client after this event (State). After close() state is the one of now.
	void dispatch(const godot::Callable &p_on_event);

	// Calls p_listener with the body (PackedByteArray) of each push with this route. One route can have more than one listener. Only dispatch() does it.
	void on_route(const godot::String &p_route, const godot::Callable &p_listener);
	// Takes away all listeners of this route, or all listeners of all routes.
	void off_route(const godot::String &p_route);
	void off_all_routes();

	// The state now. It can be newer than the last event of poll().
	State get_state() const;
	// The number of libpitaya for the quality of the connection. -1: the server sent no heartbeat yet.
	int get_quality() const;
	// What the server named in its last handshake, for example "json" or "protobuf". "" before the first one.
	godot::String get_serializer() const;

	// Ends the connection. "closed" comes if there was none.
	void close();

	// A value as the bytes of a JSON text, and back. An int stays an int, the keys keep their order, and a float gets the shortest digits that give the
	// same number: 1.50 comes back as 1.5. An int with no place in 64 bits becomes a float. Null for bytes that are no JSON.
	static godot::PackedByteArray encode_json(const godot::Variant &p_value);
	static godot::Variant decode_json(const godot::PackedByteArray &p_body);

	// The error in the body of "refused": code, msg and metadata (a Dictionary with texts), as the server wrote them. p_serializer: get_serializer().
	// Empty for a body that is no such error.
	static godot::Dictionary decode_error(const godot::PackedByteArray &p_body, const godot::String &p_serializer);

	// The pinned keys, for each connection with TLS of the app that opens after the call: call it before open().
	// Pins the public key of a certificate (PEM), from its text or from a file (also res:// and user://). At most 10. From the first one on, a server
	// with a different key gets no connection. Gives "", or the name of the code of libpitaya: PC_RC_NO_SUCH_FILE, or PC_RC_ERROR for a text that is no
	// certificate and for one key too many.
	static godot::String add_pinned_key(const godot::String &p_certificate);
	static godot::String add_pinned_key_file(const godot::String &p_path);
	// Forgets all pinned keys. The check stays on: then no server has a good key.
	static void clear_pinned_keys();
	// True leaves the check out, false turns it on.
	static void skip_key_check(bool p_skip);

	// The log of libpitaya, for all connections of the app: the lines from this level on wait for poll_log(). LOG_DISABLE at the start. LOG_DEBUG and
	// LOG_INFO show the handshake with the data of the player: use them only while you work on the game.
	static void set_log_level(LogLevel p_level);
	// Gives the lines since the last call: level (LogLevel) and text. At most 1000 lines wait, and the oldest go away first.
	static godot::TypedArray<godot::Dictionary> poll_log();

protected:
	static void _bind_methods();

private:
	pitaya_line *line = nullptr;
	// The events of the requests and the notifies before open(), which nobody can send.
	godot::TypedArray<godot::Dictionary> refused;
	// An array of Callable for each route.
	godot::Dictionary listeners;
	bool is_dispatching = false;

	// The next event. False: there is none.
	bool take(bool p_has_states, godot::Dictionary &r_event);
};

VARIANT_ENUM_CAST(PitayaClient::State);
VARIANT_ENUM_CAST(PitayaClient::NetworkState);
VARIANT_ENUM_CAST(PitayaClient::LogLevel);

#endif
