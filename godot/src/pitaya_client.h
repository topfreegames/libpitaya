#ifndef PITAYA_CLIENT_H
#define PITAYA_CLIENT_H

#include "pitaya_line.h"

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>

// One connection to a Pitaya server for a script. A new try is a new object, and the connection ends when the object goes away. It gives and
// takes bytes: the caller knows the serializer. Use one object only from one thread.
class PitayaClient : public godot::RefCounted {
	GDCLASS(PitayaClient, godot::RefCounted)

public:
	~PitayaClient();

	// The app, for the handshake of each connection that opens after it.
	static void set_app(const godot::String &p_platform, const godot::String &p_version, const godot::String &p_build_number);

	// Starts the connection: poll() gives its result. Gives "", or the name of the option that is missing or wrong.
	// - host: String, port: int.
	// - roots_file: String, a file (also user://) with the certificates (PEM) of the issuers that the client trusts. "" is a connection with no
	//   TLS, for a server on the own computer.
	// - verify_host: bool, false if it is missing. True: the certificate of the server must be for this host too, not only from one of the
	//   issuers. Use it if the file has issuers that give certificates to everybody.
	// - connect_timeout: int, seconds. 30 if it is missing.
	// - user: Dictionary, the player for the handshake. It can be missing.
	godot::String open(const godot::Dictionary &p_options);

	// Asks the server. poll() gives one "answer", "refused" or "no_answer" with this id: a new one for each request of this object. A request
	// before "connected" waits. p_timeout: seconds, 0 for no limit.
	void request(uint32_t p_id, const godot::String &p_route, const godot::PackedByteArray &p_body, int32_t p_timeout);

	// Gives all events since the last call, in their order. The key "kind" has one of these texts:
	// - "connected".
	// - "answer", and "refused" for an answer with an error of the server: id, route, body.
	// - "no_answer": id, code (for example "PC_RC_TIMEOUT").
	// - "push": route, body.
	// - "closed", one time: reason is "failed" (it was never connected), "lost", "kicked" or "closed" (after close()). error and description
	//   are the texts of libpitaya.
	godot::TypedArray<godot::Dictionary> poll();

	// Ends the connection. "closed" comes if there was none.
	void close();

protected:
	static void _bind_methods();

private:
	pitaya_line *line = nullptr;
	// The requests before open(), which nobody can ask.
	godot::PackedInt64Array refused;
};

#endif
