// One connection to a Pitaya server, as a queue of events. It knows nothing of Godot.
//
// libpitaya calls its callbacks on a thread of its own. Here they only copy the bytes into a queue, and the caller takes them out with
// pitaya_line_poll() on the thread that it wants. All functions of one line belong to one thread. No function waits for the network.
#ifndef PITAYA_LINE_H
#define PITAYA_LINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pitaya_line pitaya_line;

typedef struct {
	const char *host;
	int port;
	// A file with the certificates (PEM) of the issuers that the client trusts. NULL: no TLS. libpitaya keeps the issuers for the process, not for
	// one line. It does not compare the host with the name in the certificate of the server.
	const char *roots_file;
	// Seconds, for TCP, TLS and the handshake together. libpitaya looks for the address of the host before this time begins.
	int connect_timeout;
	// The field "user" of the handshake, a JSON object. NULL: the handshake does not have this field.
	const char *user;
	// The line connects again by itself when it breaks or does not open, for ever, with 1 to 44 seconds between two tries.
	bool reconnect;
} pitaya_line_options;

typedef enum {
	// The server accepted the handshake.
	PITAYA_LINE_CONNECTED,
	// The answer to a request: id, route, body.
	PITAYA_LINE_ANSWER,
	// The server answered a request with an error: id, route, body.
	PITAYA_LINE_REFUSED,
	// A request gets nothing from the server: id, and error has the name of the code, for example "PC_RC_TIMEOUT".
	PITAYA_LINE_NO_ANSWER,
	// A message that nobody asked for: route, body.
	PITAYA_LINE_PUSH,
	// The end of the line, one time: reason, error, description. A PITAYA_LINE_NO_ANSWER for each open request comes directly after it, and
	// directly before it when the caller closed the line.
	PITAYA_LINE_CLOSED,
	// A notify did not go out, or not in time: route, and error has the name of the code. At the end of the line it comes after PITAYA_LINE_CLOSED,
	// perhaps some time later, and before it when the caller closed the line. With the option reconnect it can come after it in both cases.
	PITAYA_LINE_NOT_SENT,
	// Only with the option reconnect: the line broke or did not open, and it tries again by itself: reason, error, description. After it
	// comes PITAYA_LINE_CONNECTED, one more PITAYA_LINE_BROKEN, or PITAYA_LINE_CLOSED. The open requests end with PC_RC_RESET, perhaps some time later.
	PITAYA_LINE_BROKEN,
} pitaya_line_event_kind;

typedef enum {
	// The line was never connected.
	PITAYA_LINE_FAILED,
	// The line was connected, and it broke.
	PITAYA_LINE_LOST,
	// The server removed the player.
	PITAYA_LINE_KICKED,
	// The caller closed the line.
	PITAYA_LINE_ENDED,
} pitaya_line_reason;

// The events of the client for Unity, with its numbers (PitayaNetWorkState). It never sends CLOSED, CONNECTING and TIMEOUT.
typedef enum {
	PITAYA_NETWORK_CLOSED,
	PITAYA_NETWORK_CONNECTING,
	PITAYA_NETWORK_FAIL_TO_CONNECT,
	PITAYA_NETWORK_CONNECTED,
	PITAYA_NETWORK_DISCONNECTED,
	PITAYA_NETWORK_TIMEOUT,
	PITAYA_NETWORK_ERROR,
	PITAYA_NETWORK_KICKED,
} pitaya_network_state;

// No pointer is NULL. They are good until the next pitaya_line_poll() or pitaya_line_free() of the same line.
typedef struct {
	pitaya_line_event_kind kind;
	uint32_t id;
	const char *route;
	const uint8_t *body;
	size_t body_size;
	pitaya_line_reason reason;
	const char *error;
	const char *description;
	// Only for PITAYA_LINE_CONNECTED, _BROKEN and _CLOSED: the state of the line after this event (PC_ST_INITED and the others of pitaya.h). When the
	// caller closed the line before it took the event: the state of the line now.
	int state;
	// Only for the same three: what the client for Unity calls this event.
	pitaya_network_state network_state;
} pitaya_line_event;

// The app, for the field "sys" of the handshake. Call it before pitaya_line_open(), and not while a different line is connecting.
void pitaya_line_set_app(const char *platform, const char *version, const char *build_number);

// Starts a line. NULL: error has the name of the option that is wrong.
pitaya_line *pitaya_line_open(const pitaya_line_options *options, const char **error);

// Asks the server. Exactly one PITAYA_LINE_ANSWER, _REFUSED or _NO_ANSWER comes with this id: the caller gives a new one to each request. Before
// PITAYA_LINE_CONNECTED the request waits, and its timeout begins there. timeout: seconds, 0 for no limit. libpitaya looks only each 2 seconds.
// With the option reconnect, a request or a notify that waits has its timeout from the call, and it ends with PC_RC_RESET when a try fails.
void pitaya_line_request(pitaya_line *line, uint32_t id, const char *route, const uint8_t *body, size_t body_size, int timeout);

// Sends a message that gets no answer. Requests and notifies go out in the order of their calls. There is an event only when libpitaya knows that
// it did not send the message: one PITAYA_LINE_NOT_SENT. No event is no proof that the server got it, because what is on its way at the end of the
// line is lost. Before PITAYA_LINE_CONNECTED the notify waits, and its timeout begins there. timeout: seconds, 0 for no limit. It counts while the
// server does not read and the message waits for the socket. libpitaya looks only each 2 seconds, and with TLS the message can arrive after it.
void pitaya_line_notify(pitaya_line *line, const char *route, const uint8_t *body, size_t body_size, int timeout);

// Takes the next event. False: there is none now.
bool pitaya_line_poll(pitaya_line *line, pitaya_line_event *event);

// How many events wait now.
size_t pitaya_line_count(pitaya_line *line);

// The state of the line now: PC_ST_INITED, PC_ST_CONNECTING, PC_ST_CONNECTED or PC_ST_DISCONNECTING of pitaya.h.
int pitaya_line_state(pitaya_line *line);

// The quality of the connection, as pc_client_conn_quality() gives it. -1: the server sent no heartbeat yet.
int pitaya_line_quality(pitaya_line *line);

// The serializer that the server named in its last handshake, for example "json" or "protobuf". "" before the first one. The text is good until the
// next call of this function for the same line.
const char *pitaya_line_serializer(pitaya_line *line);

// Ends the line. PITAYA_LINE_CLOSED comes if there was none.
void pitaya_line_close(pitaya_line *line);

// Ends the line, and frees it: a thread of its own waits for the thread of libpitaya.
void pitaya_line_free(pitaya_line *line);

// Before the library goes away: ends each line, and waits at most this time for their threads. A line that nobody freed gives only
// PITAYA_LINE_NO_ANSWER and PITAYA_LINE_NOT_SENT from now on. False: a thread still works.
bool pitaya_line_shutdown(int milliseconds);

// The pinned keys are for the process: each line with TLS that connects after the call. Pin them before pitaya_line_open().
//
// Pins the public key of a certificate (PEM), at most 10 of them, and turns the check of the keys on: a server with a key that is not pinned gets no
// connection. Gives "", or the name of the code of libpitaya: the text is no certificate, or there is no place for one more key.
const char *pitaya_line_add_pinned_key(const char *certificate);

// Forgets all pinned keys. It does not turn the check off: from now on no server has a good key.
void pitaya_line_clear_pinned_keys(void);

// True turns the check of the keys off, and false turns it on. It is off until the first pinned key.
void pitaya_line_skip_key_check(bool skip);

// The log of libpitaya, for the process. level: from which level on it is kept, PC_LOG_DEBUG to PC_LOG_ERROR, or PC_LOG_DISABLE, as at the start. The
// lines of PC_LOG_DEBUG and PC_LOG_INFO have the handshake with the data of the player in them: they are for the work on the game.
void pitaya_line_set_log_level(int level);

// Calls the function for each line of the log since the last call, on the thread of the caller. At most 1000 lines wait: the oldest go away first.
void pitaya_line_poll_log(void (*take)(void *data, int level, const char *text), void *data);

#ifdef __cplusplus
}
#endif

#endif
