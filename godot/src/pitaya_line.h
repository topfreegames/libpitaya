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
	// perhaps some time later, and before it when the caller closed the line.
	PITAYA_LINE_NOT_SENT,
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
} pitaya_line_event;

// The app, for the field "sys" of the handshake. Call it before pitaya_line_open(), and not while a different line is connecting.
void pitaya_line_set_app(const char *platform, const char *version, const char *build_number);

// Starts a line. NULL: error has the name of the option that is wrong.
pitaya_line *pitaya_line_open(const pitaya_line_options *options, const char **error);

// Asks the server. Exactly one PITAYA_LINE_ANSWER, _REFUSED or _NO_ANSWER comes with this id: the caller gives a new one to each request. Before
// PITAYA_LINE_CONNECTED the request waits, and its timeout begins there. timeout: seconds, 0 for no limit. libpitaya looks only each 2 seconds.
void pitaya_line_request(pitaya_line *line, uint32_t id, const char *route, const uint8_t *body, size_t body_size, int timeout);

// Sends a message that gets no answer. Requests and notifies go out in the order of their calls. There is an event only when libpitaya knows that
// it did not send the message: one PITAYA_LINE_NOT_SENT. No event is no proof that the server got it, because what is on its way at the end of the
// line is lost. Before PITAYA_LINE_CONNECTED the notify waits, and its timeout begins there. timeout: seconds, 0 for no limit. It counts while the
// server does not read and the message waits for the socket. libpitaya looks only each 2 seconds, and with TLS the message can arrive after it.
void pitaya_line_notify(pitaya_line *line, const char *route, const uint8_t *body, size_t body_size, int timeout);

// Takes the next event. False: there is none now.
bool pitaya_line_poll(pitaya_line *line, pitaya_line_event *event);

// Ends the line. PITAYA_LINE_CLOSED comes if there was none.
void pitaya_line_close(pitaya_line *line);

// Ends the line, and frees it: a thread of its own waits for the thread of libpitaya.
void pitaya_line_free(pitaya_line *line);

// Before the library goes away: ends each line, and waits at most this time for their threads. A line that nobody freed gives only
// PITAYA_LINE_NO_ANSWER and PITAYA_LINE_NOT_SENT from now on. False: a thread still works.
bool pitaya_line_shutdown(int milliseconds);

#ifdef __cplusplus
}
#endif

#endif
