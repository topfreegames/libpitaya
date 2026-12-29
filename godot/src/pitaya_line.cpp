#include "pitaya_line.h"

#include <pc_assert.h>
#include <pitaya.h>

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>

#ifndef _WIN32
#include <signal.h>
#endif

namespace {

struct Event {
	pitaya_line_event_kind kind = PITAYA_LINE_CONNECTED;
	uint32_t id = 0;
	std::string route;
	std::string body;
	pitaya_line_reason reason = PITAYA_LINE_FAILED;
	std::string error;
	std::string description;
};

// A request or a notify that waits for the end of the handshake.
struct Waiting {
	// 0: a notify. The numbers of the requests begin at 1.
	uint64_t number = 0;
	std::string route;
	std::string body;
	int timeout = 0;
};

// What the callbacks see. It lives until pc_client_cleanup() is ready.
struct Line {
	pc_client_t *client = nullptr;

	// Never call libpitaya with this lock: it calls the callbacks with locks of its own, which its functions need too.
	std::mutex mutex;
	std::deque<Event> events;
	// The id of each request with no event, by the number of the request.
	std::map<uint64_t, uint32_t> open;
	uint64_t last_number = 0;
	// Only until the server accepted the handshake. libpitaya can keep such messages itself, but it refuses one that comes before its thread
	// begins to connect.
	std::deque<Waiting> waiting;
	bool is_connected = false;
	// PITAYA_LINE_CLOSED is in the queue. The client can still say that it is connecting: after PC_EV_PROTO_ERROR it does so for ever.
	bool is_closed = false;

	// Only the thread of the caller uses it.
	bool is_cleaning = false;
};

// libpitaya calls exactly one of the two callbacks of a request that it took, at the latest in pc_client_cleanup().
struct Request {
	Line *line;
	uint64_t number;
};

// Never destroyed: a thread can still use them at the end of the process.
std::mutex &lines_mutex = *new std::mutex;
std::condition_variable &lines_changed = *new std::condition_variable;
// Each line whose client is not cleaned up.
std::set<std::shared_ptr<Line>> &lines = *new std::set<std::shared_ptr<Line>>;

struct App {
	std::string platform = "desktop";
	std::string version = "0.1";
	std::string build_number = "1";

	pc_lib_client_info_t info() const { return { platform.c_str(), build_number.c_str(), version.c_str() }; }
};

// It guards what libpitaya has one time for the process.
std::mutex &library_mutex = *new std::mutex;
App &app = *new App;
bool is_library_ready = false;

// The messages of libpitaya can have the body of a handshake.
void write_no_log(int, const char *, ...) {}

void write_assert(const char *expression, const char *file, int line) {
	fprintf(stderr, "libpitaya: %s is false (%s:%d)\n", expression, file, line);
}

void copy(std::string &to, const pc_buf_t *from) {
	if (from != nullptr && from->base != nullptr && from->len > 0) {
		to.assign(reinterpret_cast<const char *>(from->base), size_t(from->len));
	}
}

Event no_answer(uint32_t id, int code) {
	Event event;
	event.kind = PITAYA_LINE_NO_ANSWER;
	event.id = id;
	event.error = pc_client_rc_str(code);
	return event;
}

Event not_sent(const std::string &route, int code) {
	Event event;
	event.kind = PITAYA_LINE_NOT_SENT;
	event.route = route;
	event.error = pc_client_rc_str(code);
	return event;
}

// The end of a request. Nothing, if it has its event already.
void end_request(Line &line, uint64_t number, Event &&event) {
	std::lock_guard<std::mutex> lock(line.mutex);
	const auto found = line.open.find(number);
	if (found != line.open.end()) {
		event.id = found->second;
		line.open.erase(found);
		line.events.push_back(std::move(event));
	}
}

void on_answer(const pc_request_t *of, const pc_buf_t *body) {
	std::unique_ptr<Request> request(static_cast<Request *>(pc_request_ex_data(of)));
	Event event;
	event.kind = PITAYA_LINE_ANSWER;
	event.route = pc_request_route(of);
	copy(event.body, body);
	end_request(*request->line, request->number, std::move(event));
}

void on_request_error(const pc_request_t *of, const pc_error_t *error) {
	std::unique_ptr<Request> request(static_cast<Request *>(pc_request_ex_data(of)));
	Event event = no_answer(0, error->code);
	if (error->code == PC_RC_SERVER_ERROR) {
		event.kind = PITAYA_LINE_REFUSED;
		event.route = pc_request_route(of);
		copy(event.body, &error->payload);
	}
	end_request(*request->line, request->number, std::move(event));
}

// libpitaya calls it only for a notify that it took and could not send, and never for one that went out.
void on_notify_error(const pc_notify_t *of, const pc_error_t *error) {
	Line &line = *static_cast<Line *>(pc_notify_ex_data(of));
	std::lock_guard<std::mutex> lock(line.mutex);
	line.events.push_back(not_sent(pc_notify_route(of), error->code));
}

void on_push(pc_client_t *client, const char *route, const pc_buf_t *body) {
	Line &line = *static_cast<Line *>(pc_client_ex_data(client));
	Event event;
	event.kind = PITAYA_LINE_PUSH;
	event.route = route;
	copy(event.body, body);
	std::lock_guard<std::mutex> lock(line.mutex);
	if (!line.is_closed) {
		line.events.push_back(std::move(event));
	}
}

// Without the lock of the line.
void send(Line &line, uint64_t number, const char *route, const uint8_t *body, size_t body_size, int timeout) {
	std::unique_ptr<Request> request(new Request{ &line, number });
	int code = pc_binary_request_with_timeout(line.client, route, const_cast<uint8_t *>(body), int64_t(body_size), request.get(),
			timeout > 0 ? timeout : PC_WITHOUT_TIMEOUT, on_answer, on_request_error);
	if (code == PC_RC_OK) {
		// The callback frees it, perhaps already now.
		request.release();
	} else {
		end_request(line, number, no_answer(0, code));
	}
}

// Without the lock of the line. A notify has no memory of its own: no callback would free it after a good one.
void send_notify(Line &line, const char *route, const uint8_t *body, size_t body_size, int timeout) {
	const int code = pc_binary_notify_with_timeout(line.client, route, const_cast<uint8_t *>(body), int64_t(body_size), &line,
			timeout > 0 ? timeout : PC_WITHOUT_TIMEOUT, on_notify_error);
	if (code != PC_RC_OK) {
		std::lock_guard<std::mutex> lock(line.mutex);
		line.events.push_back(not_sent(route, code));
	}
}

// The server accepted the handshake. A message that comes while this works waits too: the messages keep their order.
void connect(Line &line) {
	std::unique_lock<std::mutex> lock(line.mutex);
	line.events.emplace_back();
	line.events.back().kind = PITAYA_LINE_CONNECTED;
	while (!line.waiting.empty()) {
		const Waiting next = std::move(line.waiting.front());
		line.waiting.pop_front();
		lock.unlock();
		const uint8_t *body = reinterpret_cast<const uint8_t *>(next.body.data());
		if (next.number == 0) {
			send_notify(line, next.route.c_str(), body, next.body.size(), next.timeout);
		} else {
			send(line, next.number, next.route.c_str(), body, next.body.size(), next.timeout);
		}
		lock.lock();
	}
	line.is_connected = true;
}

// The line gives each open request its event itself. libpitaya does not do so for one that it took while it ended. Of the notifies, the line knows
// only those that still wait for the handshake: libpitaya tells of those that it has.
void end(Line &line, pitaya_line_reason reason, const char *error, const char *description) {
	std::lock_guard<std::mutex> lock(line.mutex);
	// libpitaya can give more than one event for one end, for example when the caller closes a line that is connecting.
	if (line.is_closed) {
		return;
	}
	Event event;
	event.kind = PITAYA_LINE_CLOSED;
	// libpitaya reads each handshake of the server, and it can refuse a second one.
	event.reason = reason == PITAYA_LINE_FAILED && line.is_connected ? PITAYA_LINE_LOST : reason;
	event.error = error != nullptr ? error : "";
	event.description = description != nullptr ? description : "";
	if (reason != PITAYA_LINE_ENDED) {
		line.events.push_back(event);
	}
	for (const auto &request : line.open) {
		line.events.push_back(no_answer(request.second, PC_RC_RESET));
	}
	for (const Waiting &next : line.waiting) {
		if (next.number == 0) {
			line.events.push_back(not_sent(next.route, PC_RC_RESET));
		}
	}
	if (reason == PITAYA_LINE_ENDED) {
		line.events.push_back(event);
	}
	line.open.clear();
	line.waiting.clear();
	line.is_closed = true;
}

void on_event(pc_client_t *, int type, void *of, const char *error, const char *description) {
	Line &line = *static_cast<Line *>(of);
	switch (type) {
		case PC_EV_CONNECTED:
			connect(line);
			break;
		case PC_EV_CONNECT_ERROR:
		case PC_EV_CONNECT_FAILED:
			end(line, PITAYA_LINE_FAILED, error, description);
			break;
		case PC_EV_UNEXPECTED_DISCONNECT:
		case PC_EV_PROTO_ERROR:
			end(line, PITAYA_LINE_LOST, error, description);
			break;
		case PC_EV_KICKED_BY_SERVER:
			end(line, PITAYA_LINE_KICKED, error, description);
			break;
		case PC_EV_DISCONNECT:
			end(line, PITAYA_LINE_ENDED, error, description);
			break;
		default:
			break;
	}
}

// A write to a line that the server closed gives the signal SIGPIPE, which ends the process. libuv does not stop it on Linux, and not each app
// does so. A thread that starts while this object lives never gets the signal.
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

// pc_client_cleanup() waits for the thread of the client, and this thread can look for the address of the host for many seconds.
void clean(const std::shared_ptr<Line> &line) {
	if (line->is_cleaning) {
		return;
	}
	line->is_cleaning = true;
	NoPipeSignal no_signal;
	std::thread([line] {
		pc_client_cleanup(line->client);
		std::lock_guard<std::mutex> lock(lines_mutex);
		lines.erase(line);
		lines_changed.notify_all();
	}).detach();
}

} // namespace

struct pitaya_line {
	std::shared_ptr<Line> line;
	// The event that the caller has now.
	Event event;
};

void pitaya_line_set_app(const char *platform, const char *version, const char *build_number) {
	std::lock_guard<std::mutex> lock(library_mutex);
	app.platform = platform;
	app.version = version;
	app.build_number = build_number;
	if (is_library_ready) {
		pc_update_client_info(app.info());
	}
}

pitaya_line *pitaya_line_open(const pitaya_line_options *options, const char **error) {
	{
		std::lock_guard<std::mutex> lock(library_mutex);
		if (!is_library_ready) {
			is_library_ready = true;
			update_assert(write_assert);
			pc_lib_init(write_no_log, nullptr, nullptr, nullptr, app.info());
			pc_lib_skip_key_pin_check(true);
		}
		if (options->roots_file != nullptr && tr_uv_tls_set_ca_file(options->roots_file, nullptr) != PC_RC_OK) {
			*error = "roots_file";
			return nullptr;
		}
	}
	pc_client_config_t config = PC_CLIENT_CONFIG_DEFAULT;
	config.conn_timeout = options->connect_timeout;
	config.enable_reconn = 0;
	config.transport_name = options->roots_file != nullptr ? PC_TR_NAME_UV_TLS : PC_TR_NAME_UV_TCP;

	std::shared_ptr<Line> line = std::make_shared<Line>();
	pc_client_init_result_t result;
	{
		NoPipeSignal no_signal;
		result = pc_client_init(line.get(), &config);
	}
	if (result.rc != PC_RC_OK) {
		*error = pc_client_rc_str(result.rc);
		return nullptr;
	}
	line->client = result.client;
	{
		std::lock_guard<std::mutex> lock(lines_mutex);
		lines.insert(line);
	}
	pc_client_add_ev_handler(line->client, on_event, line.get(), nullptr);
	pc_client_set_push_handler(line->client, on_push);
	int code = pc_client_connect(line->client, options->host, options->port, options->user);
	if (code != PC_RC_OK) {
		clean(line);
		*error = code == PC_RC_INVALID_JSON ? "user" : code == PC_RC_INVALID_ARG ? "port" : pc_client_rc_str(code);
		return nullptr;
	}
	return new pitaya_line{ line, Event() };
}

void pitaya_line_request(pitaya_line *of, uint32_t id, const char *route, const uint8_t *body, size_t body_size, int timeout) {
	Line &line = *of->line;
	uint64_t number;
	{
		std::lock_guard<std::mutex> lock(line.mutex);
		if (line.is_closed || line.is_cleaning) {
			line.events.push_back(no_answer(id, PC_RC_INVALID_STATE));
			return;
		}
		number = ++line.last_number;
		line.open.emplace(number, id);
		if (!line.is_connected) {
			line.waiting.push_back({ number, route, std::string(reinterpret_cast<const char *>(body), body_size), timeout });
			return;
		}
	}
	send(line, number, route, body, body_size, timeout);
}

void pitaya_line_notify(pitaya_line *of, const char *route, const uint8_t *body, size_t body_size, int timeout) {
	Line &line = *of->line;
	{
		std::lock_guard<std::mutex> lock(line.mutex);
		if (line.is_closed || line.is_cleaning) {
			line.events.push_back(not_sent(route, PC_RC_INVALID_STATE));
			return;
		}
		if (!line.is_connected) {
			line.waiting.push_back({ 0, route, std::string(reinterpret_cast<const char *>(body), body_size), timeout });
			return;
		}
	}
	send_notify(line, route, body, body_size, timeout);
}

bool pitaya_line_poll(pitaya_line *of, pitaya_line_event *event) {
	{
		std::lock_guard<std::mutex> lock(of->line->mutex);
		if (of->line->events.empty()) {
			return false;
		}
		of->event = std::move(of->line->events.front());
		of->line->events.pop_front();
	}
	const Event &from = of->event;
	*event = { from.kind, from.id, from.route.c_str(), reinterpret_cast<const uint8_t *>(from.body.data()), from.body.size(), from.reason,
		from.error.c_str(), from.description.c_str() };
	return true;
}

void pitaya_line_close(pitaya_line *of) {
	Line &line = *of->line;
	if (line.is_cleaning) {
		return;
	}
	{
		std::lock_guard<std::mutex> lock(line.mutex);
		if (line.is_closed) {
			return;
		}
	}
	pc_client_disconnect(line.client);
}

void pitaya_line_free(pitaya_line *of) {
	clean(of->line);
	delete of;
}

bool pitaya_line_shutdown(int milliseconds) {
	std::unique_lock<std::mutex> lock(lines_mutex);
	const std::set<std::shared_ptr<Line>> open = lines;
	lock.unlock();
	for (const std::shared_ptr<Line> &line : open) {
		clean(line);
	}
	lock.lock();
	return lines_changed.wait_for(lock, std::chrono::milliseconds(milliseconds), [] { return lines.empty(); });
}
