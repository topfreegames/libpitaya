#ifdef __linux__
#define _GNU_SOURCE /* RTLD_NEXT */
#endif

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <pc_assert.h>
#include <pitaya.h>

#include "flag.h"
#include "test_common.h"

/*
 * What the callbacks of one client told: one line for each event, answer and error, in the order in
 * which they came.
 */
typedef struct {
    pc_client_t *client;
    pc_mutex_t mutex;
    char told[1024];
} session_t;

static void
tell(session_t *session, const char *what, const char *detail)
{
    pc_mutex_lock(&session->mutex);
    size_t length = strlen(session->told);
    snprintf(session->told + length, sizeof(session->told) - length, "%s %s\n", what, detail ? detail : "-");
    pc_mutex_unlock(&session->mutex);
}

static bool
was_told(session_t *session, const char *line)
{
    pc_mutex_lock(&session->mutex);
    bool found = strstr(session->told, line) != NULL;
    pc_mutex_unlock(&session->mutex);
    return found;
}

static void
sleep_ms(int ms)
{
#ifdef _WIN32
    Sleep(ms);
#else
    usleep(ms * 1000);
#endif
}

/* The microseconds of a clock that never goes back. */
static int64_t
now_us(void)
{
#ifdef _WIN32
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    return (int64_t)((double)now.QuadPart * 1000000.0 / (double)frequency.QuadPart);
#else
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * 1000000 + now.tv_nsec / 1000;
#endif
}

static int64_t
now_ms(void)
{
    return now_us() / 1000;
}

/* Returns how many milliseconds it took until a callback told `line`. */
static int
wait_for(session_t *session, const char *line, int limit_ms)
{
    int64_t start = now_ms();
    while (!was_told(session, line)) {
        if ((int)(now_ms() - start) > limit_ms) {
            munit_errorf("No \"%s\" in %d ms. The client told:\n%s", line, limit_ms, session->told);
        }
        sleep_ms(5);
    }
    return (int)(now_ms() - start);
}

static void
event_cb(pc_client_t *client, int ev_type, void *ex_data, const char *arg1, const char *arg2)
{
    Unused(client); Unused(arg2);
    tell((session_t*)ex_data, pc_client_ev_str(ev_type), arg1);
}

static void
answer_cb(const pc_request_t *req, const pc_buf_t *resp)
{
    session_t *session = (session_t*)pc_client_ex_data(pc_request_client(req));
    char text[64];
    /* A short answer as it is, and only the length of a long one. */
    if (resp->len < 20) {
        snprintf(text, sizeof(text), "%s %.*s", pc_request_route(req), (int)resp->len, (const char*)resp->base);
    } else {
        snprintf(text, sizeof(text), "%s %d bytes", pc_request_route(req), (int)resp->len);
    }
    tell(session, "answer", text);
}

static void
tell_error(session_t *session, const char *route, const pc_error_t *error)
{
    char text[128];
    snprintf(text, sizeof(text), "%s %s%s", route, pc_client_rc_str(error->code), error->not_sent ? " not_sent" : "");
    tell(session, "error", text);
}

static void
request_error_cb(const pc_request_t *req, const pc_error_t *error)
{
    tell_error((session_t*)pc_client_ex_data(pc_request_client(req)), pc_request_route(req), error);
}

static void
notify_error_cb(const pc_notify_t *notify, const pc_error_t *error)
{
    if (error) {
        tell_error((session_t*)pc_client_ex_data(pc_notify_client(notify)), pc_notify_route(notify), error);
    }
}

static void
open_session_with(session_t *session, const pc_client_config_t *config)
{
    memset(session, 0, sizeof(session_t));
    pc_mutex_init(&session->mutex);

    assert_int(tr_uv_tls_set_ca_file(CRT, NULL), ==, PC_RC_OK);

    pc_client_init_result_t res = pc_client_init(session, config);
    assert_int(res.rc, ==, PC_RC_OK);
    session->client = res.client;
    assert_int(pc_client_add_ev_handler(session->client, event_cb, session, NULL), !=, PC_EV_INVALID_HANDLER_ID);
}

static void
open_session(session_t *session, int transport, int conn_timeout)
{
    pc_client_config_t config = PC_CLIENT_CONFIG_TEST;
    config.transport_name = transport;
    config.conn_timeout = conn_timeout;
    open_session_with(session, &config);
}

static void
connect_to(session_t *session, const char *host, const char *handshake_opts)
{
    bool is_tls = pc_client_config(session->client)->transport_name == PC_TR_NAME_UV_TLS;
    int port = is_tls ? g_connection_mock_server.tls_port : g_connection_mock_server.tcp_port;
    assert_int(pc_client_connect(session->client, host, port, handshake_opts), ==, PC_RC_OK);
}

/* An app closes a client on its main thread, so the close must be fast at each moment. */
static void
close_session(session_t *session)
{
    int64_t start = now_ms();
    assert_int(pc_client_cleanup(session->client), ==, PC_RC_OK);
    assert_int((int)(now_ms() - start), <, 300);
    pc_mutex_destroy(&session->mutex);
}

/* After pc_client_connect, the client refuses a message until its thread started the connection. */
static int
try_request(session_t *session, const char *route, int timeout)
{
    int rc = PC_RC_INVALID_STATE;
    while (rc == PC_RC_INVALID_STATE && pc_client_state(session->client) != PC_ST_INITED) {
        rc = pc_string_request_with_timeout(session->client, route, "{}", NULL, timeout, answer_cb, request_error_cb);
        if (rc == PC_RC_INVALID_STATE) {
            sleep_ms(1);
        }
    }
    return rc;
}

static void
request(session_t *session, const char *route, int timeout)
{
    assert_int(try_request(session, route, timeout), ==, PC_RC_OK);
}

static const int TRANSPORTS[] = {PC_TR_NAME_UV_TCP, PC_TR_NAME_UV_TLS};

/* All clients run at the same time, because each one needs many seconds. */
static MunitResult
test_heartbeat_timeout(const MunitParameter params[], void *data)
{
    Unused(params); Unused(data);
    session_t slow[ArrayCount(TRANSPORTS)];
    session_t silent[ArrayCount(TRANSPORTS)];

    for (size_t i = 0; i < ArrayCount(TRANSPORTS); i++) {
        open_session(&slow[i], TRANSPORTS[i], 30);
        connect_to(&slow[i], LOCALHOST, NULL);
        request(&slow[i], "slow.answer", 30);

        open_session(&silent[i], TRANSPORTS[i], 30);
        connect_to(&silent[i], LOCALHOST, NULL);
        request(&silent[i], "silence", 30);
    }

    for (size_t i = 0; i < ArrayCount(TRANSPORTS); i++) {
        /* The server still sends: the client keeps the connection, also if one message takes 9 seconds. */
        wait_for(&slow[i], "answer slow.answer 30000 bytes\n", 15000);
        assert_string_equal(slow[i].told, "PC_EV_CONNECTED -\nanswer slow.answer 30000 bytes\n");

        /* The server sends nothing. */
        wait_for(&silent[i], "error silence PC_RC_RESET\n", 15000);
        assert_string_equal(silent[i].told, "PC_EV_CONNECTED -\nPC_EV_UNEXPECTED_DISCONNECT HB Timeout\nerror silence PC_RC_RESET\n");

        close_session(&slow[i]);
        close_session(&silent[i]);
    }
    return MUNIT_OK;
}

static MunitResult
test_not_sent(const MunitParameter params[], void *data)
{
    Unused(params); Unused(data);

    for (size_t i = 0; i < ArrayCount(TRANSPORTS); i++) {
        session_t waits, connected;

        /* The server does not answer this handshake, so the messages stay in the client. */
        open_session(&waits, TRANSPORTS[i], 30);
        connect_to(&waits, LOCALHOST, "{\"answer\": false}");
        request(&waits, "with.limit", 1);
        request(&waits, "no.limit", PC_WITHOUT_TIMEOUT);
        assert_int(pc_string_notify_with_timeout(waits.client, "a.notify", "{}", NULL, PC_WITHOUT_TIMEOUT, notify_error_cb), ==, PC_RC_OK);

        /* The server has these messages, but it does not answer. */
        open_session(&connected, TRANSPORTS[i], 30);
        connect_to(&connected, LOCALHOST, NULL);
        wait_for(&connected, "PC_EV_CONNECTED -\n", 5000);
        request(&connected, "with.limit", 1);
        request(&connected, "no.limit", PC_WITHOUT_TIMEOUT);

        wait_for(&waits, "error with.limit PC_RC_TIMEOUT not_sent\n", 6000);
        wait_for(&connected, "error with.limit PC_RC_TIMEOUT\n", 6000);

        assert_int(pc_client_disconnect(waits.client), ==, PC_RC_OK);
        assert_int(pc_client_disconnect(connected.client), ==, PC_RC_OK);
        wait_for(&waits, "error no.limit PC_RC_RESET not_sent\n", 1000);
        wait_for(&waits, "error a.notify PC_RC_RESET not_sent\n", 1000);
        wait_for(&connected, "error no.limit PC_RC_RESET\n", 1000);

        close_session(&waits);
        close_session(&connected);
    }
    return MUNIT_OK;
}

static MunitResult
test_quality(const MunitParameter params[], void *data)
{
    Unused(params); Unused(data);

    for (size_t i = 0; i < ArrayCount(TRANSPORTS); i++) {
        session_t session;
        open_session(&session, TRANSPORTS[i], 30);
        assert_int(pc_client_conn_quality(session.client), ==, -1);

        connect_to(&session, LOCALHOST, NULL);
        wait_for(&session, "PC_EV_CONNECTED -\n", 5000);
        /* Also after a heartbeat of the server. */
        for (int j = 0; j < 2; j++) {
            int quality = pc_client_conn_quality(session.client);
#ifndef _WIN32 /* An old Windows does not tell it. */
            assert_int(quality, >=, 0);
#endif
            assert_int(quality, <, 1000);
            sleep_ms(1500);
        }

        assert_int(pc_client_disconnect(session.client), ==, PC_RC_OK);
        wait_for(&session, "PC_EV_DISCONNECT -\n", 1000);
        assert_int(pc_client_conn_quality(session.client), ==, -1);
        close_session(&session);
    }
    return MUNIT_OK;
}

/* The app sends on its own thread while the thread of the client writes: no message gets lost. */
static MunitResult
test_many_messages(const MunitParameter params[], void *data)
{
    Unused(params); Unused(data);

    for (size_t i = 0; i < ArrayCount(TRANSPORTS); i++) {
        session_t session;
        open_session(&session, TRANSPORTS[i], 30);
        connect_to(&session, LOCALHOST, NULL);
        wait_for(&session, "PC_EV_CONNECTED -\n", 5000);
        /* The log takes longer than the messages, and would leave nothing to find. */
        int log_level = pc_lib_get_default_log_level();
        pc_lib_set_default_log_level(PC_LOG_DISABLE);
        for (int j = 0; j < 20000; j++) {
            assert_int(pc_string_notify_with_timeout(session.client, "many", "{}", NULL, PC_WITHOUT_TIMEOUT, notify_error_cb), ==, PC_RC_OK);
            /* Short pauses of different lengths: the client often takes the last message while this thread adds the next one. */
            for (volatile int k = j % 1000; k > 0; k--) {}
        }
        pc_lib_set_default_log_level(log_level);
        request(&session, "many.count", 10);
        wait_for(&session, "answer many.count 20000\n", 5000);
        close_session(&session);
    }
    return MUNIT_OK;
}

static void
count_answer_cb(const pc_request_t *req, const pc_buf_t *resp)
{
    Unused(resp);
    flag_set((flag_t*)pc_request_ex_data(req));
}

/* As a game: the next requests go out as soon as the last ones have their answers. Each one gets its answer. */
static MunitResult
test_many_requests(const MunitParameter params[], void *data)
{
    Unused(params); Unused(data);

    for (size_t i = 0; i < ArrayCount(TRANSPORTS); i++) {
        session_t session;
        flag_t answers = flag_make();
        open_session(&session, TRANSPORTS[i], 30);
        connect_to(&session, LOCALHOST, NULL);
        wait_for(&session, "PC_EV_CONNECTED -\n", 5000);
        int log_level = pc_lib_get_default_log_level();
        pc_lib_set_default_log_level(PC_LOG_DISABLE);
        for (int sent = 0; sent < 20000;) {
            for (int j = 0; j < 5; j++, sent++) {
                assert_int(pc_string_request_with_timeout(session.client, "echo", "{}", &answers, 10, count_answer_cb, request_error_cb), ==, PC_RC_OK);
            }
            int64_t start = now_ms();
            while (flag_get_num_called(&answers) < sent) {
                if (now_ms() - start > 5000) {
                    munit_errorf("%d of %d requests have an answer. The client told:\n%s", flag_get_num_called(&answers), sent, session.told);
                }
                sleep_ms(0);
            }
        }
        pc_lib_set_default_log_level(log_level);
        assert_string_equal(session.told, "PC_EV_CONNECTED -\n");
        close_session(&session);
        flag_cleanup(&answers);
    }
    return MUNIT_OK;
}

static int failed_assertions = 0;

static void
count_assertion(const char *expression, const char *file, int line)
{
    failed_assertions++;
    munit_logf(MUNIT_LOG_ERROR, "%s:%d: %s", file, line, expression);
}

/* A server can send an error with no body. */
static MunitResult
test_empty_error(const MunitParameter params[], void *data)
{
    Unused(params); Unused(data);

    update_assert(count_assertion);
    for (size_t i = 0; i < ArrayCount(TRANSPORTS); i++) {
        session_t session;
        open_session(&session, TRANSPORTS[i], 30);
        connect_to(&session, LOCALHOST, NULL);
        wait_for(&session, "PC_EV_CONNECTED -\n", 5000);
        request(&session, "empty.error", 10);
        wait_for(&session, "error empty.error PC_RC_SERVER_ERROR\n", 5000);
        close_session(&session);
    }
    update_assert(NULL);
    assert_int(failed_assertions, ==, 0);
    return MUNIT_OK;
}

/* Connects, waits `delay_us` at most for the end of the handshake, and disconnects. Returns the time that it waited. */
static int
connect_and_leave(session_t *session, int delay_us)
{
    session->told[0] = '\0'; /* The client has no connection, thus no callback comes now. */
    int64_t start = now_us();
    connect_to(session, LOCALHOST, NULL);
    /* No sleep: the moment of the disconnect must be exact. */
    while (now_us() - start < delay_us && !was_told(session, "PC_EV_CONNECTED")) {}
    int waited = (int)(now_us() - start);

    assert_int(pc_client_disconnect(session->client), ==, PC_RC_OK);
    wait_for(session, "PC_EV_DISCONNECT -\n", 5000);
    return waited;
}

/* The app disconnects at each moment of the connection. The disconnect is always the last event, and the only end. */
static MunitResult
test_disconnect_at_each_moment(const MunitParameter params[], void *data)
{
    Unused(params); Unused(data);
    const int moments = 300;

    update_assert(count_assertion);
    for (size_t i = 0; i < ArrayCount(TRANSPORTS); i++) {
        session_t session;
        open_session(&session, TRANSPORTS[i], 30);

        int longest = 0;
        for (int j = 0; j < 10; j++) {
            int waited = connect_and_leave(&session, 5000000);
            longest = waited > longest ? waited : longest;
        }
        for (int j = 0; j < moments; j++) {
            connect_and_leave(&session, (int)((int64_t)longest * j / moments));
            if (strcmp(session.told, "PC_EV_DISCONNECT -\n")) {
                assert_string_equal(session.told, "PC_EV_CONNECTED -\nPC_EV_DISCONNECT -\n");
            }
        }
        close_session(&session);
    }
    update_assert(NULL);
    assert_int(failed_assertions, ==, 0);
    return MUNIT_OK;
}

/* In hex, because they go to the server in the options of the handshake, which are JSON. */
static const char *BROKEN_HANDSHAKES[] = {
    "5b315d", /* [1] */
    "7b22", /* {" */
    "7b225c", /* {"\ */
    "7b225c7531223a2261616161616161616161616161616161616161616161616161616161616161616161616161616161616161616161616161616161616161616161616161616161227d", /* {"\u1":"aaa..."}: less than 4 digits */
    "7b225c75643830305c7531223a2261616161616161616161616161616161616161616161616161616161616161616161616161616161616161616161616161616161616161616161616161616161227d", /* the same in the second half of a pair */
    "789cab560200011a009e", /* {" with compression */
    "789cab564ace4f4955b2323230d0512aae2c56b2aa56ca484d2c2a494a4d2c51b232acad0500", /* a good answer with compression, and its end is missing */
};

static void
expect_handshake_error(int transport, const char *handshake_opts)
{
    session_t session;
    open_session(&session, transport, 30);
    connect_to(&session, LOCALHOST, handshake_opts);
    wait_for(&session, "PC_EV_CONNECT_FAILED Handshake Error\n", 5000);
    assert_int(pc_client_state(session.client), ==, PC_ST_INITED);
    close_session(&session);
}

/* An answer to the handshake that nobody can read ends the connection, and the client reads nothing behind its end. */
static MunitResult
test_broken_handshake(const MunitParameter params[], void *data)
{
    Unused(params); Unused(data);

    for (size_t i = 0; i < ArrayCount(TRANSPORTS); i++) {
        for (size_t j = 0; j < ArrayCount(BROKEN_HANDSHAKES); j++) {
            char opts[512];
            snprintf(opts, sizeof(opts), "{\"answer\": \"%s\"}", BROKEN_HANDSHAKES[j]);
            expect_handshake_error(TRANSPORTS[i], opts);
        }
        /* One million arrays inside each other. */
        expect_handshake_error(TRANSPORTS[i], "{\"depth\": 1000000}");
    }
    return MUNIT_OK;
}

/* A server can refuse a client with a kick in the place of the answer to the handshake. What comes behind the kick is nothing for the client. */
static MunitResult
test_kick_in_handshake(const MunitParameter params[], void *data)
{
    Unused(params); Unused(data);

    update_assert(count_assertion);
    for (size_t i = 0; i < ArrayCount(TRANSPORTS); i++) {
        session_t session;
        open_session(&session, TRANSPORTS[i], 30);
        connect_to(&session, LOCALHOST, "{\"kicks\": 2}");
        wait_for(&session, "PC_EV_KICKED_BY_SERVER -\n", 5000);
        sleep_ms(100);
        assert_string_equal(session.told, "PC_EV_KICKED_BY_SERVER -\n");
        assert_int(pc_client_state(session.client), ==, PC_ST_INITED);
        close_session(&session);
    }
    update_assert(NULL);
    assert_int(failed_assertions, ==, 0);
    return MUNIT_OK;
}

/* A disconnect ends a connection that is not ready: no other event comes, and the client does not connect again by itself. */
static MunitResult
test_disconnect_while_connecting(const MunitParameter params[], void *data)
{
    Unused(params); Unused(data);

    for (size_t i = 0; i < ArrayCount(TRANSPORTS); i++) {
        pc_client_config_t config = PC_CLIENT_CONFIG_TEST;
        config.transport_name = TRANSPORTS[i];
        config.enable_reconn = true;
        config.reconn_max_retry = PC_ALWAYS_RETRY;
        config.reconn_delay = 1;
        config.reconn_delay_max = 1;

        session_t session;
        open_session_with(&session, &config);
        /* No computer has this address. */
        connect_to(&session, "10.255.255.1", NULL);
        sleep_ms(300);
        if (was_told(&session, "PC_EV_CONNECT_ERROR")) {
            close_session(&session);
            return MUNIT_SKIP; /* This network answers for the address that is not there. */
        }

        assert_int(pc_client_disconnect(session.client), ==, PC_RC_OK);
        wait_for(&session, "PC_EV_DISCONNECT -\n", 1000);
        connect_to(&session, LOCALHOST, NULL);
        wait_for(&session, "PC_EV_CONNECTED -\n", 1000);
        assert_int(pc_client_disconnect(session.client), ==, PC_RC_OK);
        sleep_ms(1800);
        assert_int(pc_client_state(session.client), ==, PC_ST_INITED);
        assert_string_equal(session.told, "PC_EV_DISCONNECT -\nPC_EV_CONNECTED -\nPC_EV_DISCONNECT -\n");
        close_session(&session);
    }
    return MUNIT_OK;
}

#ifndef _WIN32

#define LARGE_BODY_SIZE (16 * 1024 * 1024)

typedef struct {
    pc_client_t *client;
    int ms;
} disconnect_t;

static void*
disconnect_after(void *data)
{
    disconnect_t *disconnect = (disconnect_t*)data;
    sleep_ms(disconnect->ms);
    pc_client_disconnect(disconnect->client);
    return NULL;
}

/* The connection ends while the thread of the app encodes a large request: the app gets a refusal or an error. */
static MunitResult
test_disconnect_while_encoding(const MunitParameter params[], void *data)
{
    Unused(params); Unused(data);
    session_t session;
    pthread_t thread;
    char *body = (char*)malloc(LARGE_BODY_SIZE);
    memset(body, 'a', LARGE_BODY_SIZE);
    body[LARGE_BODY_SIZE - 1] = 0;

    /* Nobody knows how long the work takes on this computer, so the time of the disconnect changes. */
    for (int ms = 5; ms <= 100; ms += 5) {
        open_session(&session, PC_TR_NAME_UV_TCP, 30);
        connect_to(&session, LOCALHOST, NULL);
        wait_for(&session, "PC_EV_CONNECTED -\n", 5000);
        disconnect_t disconnect = {session.client, ms};
        assert_int(pthread_create(&thread, NULL, disconnect_after, &disconnect), ==, 0);
        int rc = pc_string_request_with_timeout(session.client, "large", body, NULL, 10, answer_cb, request_error_cb);
        if (rc == PC_RC_OK) {
            wait_for(&session, "error large PC_RC_RESET", 1000);
        } else {
            assert_int(rc, ==, PC_RC_INVALID_STATE);
        }
        pthread_join(thread, NULL);
        close_session(&session);
    }
    free(body);
    return MUNIT_OK;
}

#endif

/* A server with a wrong key gets no message: the handshake of Pitaya can have the login of a player. */
static MunitResult
test_wrong_key_gets_nothing(const MunitParameter params[], void *data)
{
    Unused(params); Unused(data);
    session_t session;
    char before[64];

    open_session(&session, PC_TR_NAME_UV_TLS, 30);
    connect_to(&session, LOCALHOST, NULL);
    request(&session, "handshakes", 10);
    wait_for(&session, "answer handshakes ", 5000);
    int count = atoi(strstr(session.told, "answer handshakes ") + strlen("answer handshakes "));
    close_session(&session);

    assert_int(pc_lib_add_pinned_public_key_from_certificate_file(INCORRECT_CRT), ==, PC_RC_OK);
    pc_lib_skip_key_pin_check(false);
    open_session(&session, PC_TR_NAME_UV_TLS, 30);
    connect_to(&session, LOCALHOST, NULL);
    /* A fast computer finds the wrong key before this request, and refuses it. */
    const char *expected = try_request(&session, "a.request", 10) == PC_RC_OK
        ? "PC_EV_CONNECT_FAILED Public key from server is not pinned.\nerror a.request PC_RC_RESET not_sent\n"
        : "PC_EV_CONNECT_FAILED Public key from server is not pinned.\n";
    wait_for(&session, expected, 5000);
    assert_string_equal(session.told, expected);
    close_session(&session);

    pc_lib_clear_pinned_public_keys();
    pc_lib_skip_key_pin_check(true);
    open_session(&session, PC_TR_NAME_UV_TLS, 30);
    connect_to(&session, LOCALHOST, NULL);
    request(&session, "handshakes", 10);
    snprintf(before, sizeof(before), "answer handshakes %d\n", count + 1);
    wait_for(&session, before, 5000);
    close_session(&session);
    return MUNIT_OK;
}

#ifndef _WIN32

#include <dlfcn.h>
#include <netdb.h>

/* These hosts have the address of this computer, but the search takes that time. All other names go to the system. */
#define SLOW_HOST "1-second.test"
#define VERY_SLOW_HOST "3-seconds.test"

int
getaddrinfo(const char *host, const char *service, const struct addrinfo *hints, struct addrinfo **res)
{
    typedef int (*getaddrinfo_t)(const char *, const char *, const struct addrinfo *, struct addrinfo **);
    getaddrinfo_t of_the_system = (getaddrinfo_t)dlsym(RTLD_NEXT, "getaddrinfo");

    if (host && (!strcmp(host, SLOW_HOST) || !strcmp(host, VERY_SLOW_HOST))) {
        sleep_ms(host[0] == '1' ? 1000 : 3000);
        host = LOCALHOST;
    }
    return of_the_system(host, service, hints, res);
}

static MunitResult
test_slow_dns(const MunitParameter params[], void *data)
{
    Unused(params); Unused(data);

    for (size_t i = 0; i < ArrayCount(TRANSPORTS); i++) {
        session_t session;

        /* The search is a part of the limit of the connection. */
        open_session(&session, TRANSPORTS[i], 1);
        connect_to(&session, VERY_SLOW_HOST, NULL);
        request(&session, "a.request", 10);
        assert_int(wait_for(&session, "error a.request PC_RC_RESET not_sent\n", 5000), <, 2000);
        assert_string_equal(session.told, "PC_EV_CONNECT_ERROR Connect Timeout\nerror a.request PC_RC_RESET not_sent\n");

        /* The end of the first search changes nothing for the next connection. */
        connect_to(&session, LOCALHOST, NULL);
        wait_for(&session, "PC_EV_CONNECTED -\n", 1000);
        sleep_ms(2500);
        assert_int(pc_client_state(session.client), ==, PC_ST_CONNECTED);
        close_session(&session);

        /* A search that ends before the limit. */
        open_session(&session, TRANSPORTS[i], 5);
        connect_to(&session, SLOW_HOST, NULL);
        wait_for(&session, "PC_EV_CONNECTED -\n", 4000);
        close_session(&session);

        /* A disconnect and a close do not wait for the search. */
        open_session(&session, TRANSPORTS[i], 30);
        connect_to(&session, VERY_SLOW_HOST, NULL);
        sleep_ms(100);
        assert_int(pc_client_disconnect(session.client), ==, PC_RC_OK);
        assert_int(wait_for(&session, "PC_EV_DISCONNECT -\n", 1000), <, 300);
        connect_to(&session, VERY_SLOW_HOST, NULL);
        sleep_ms(100);
        close_session(&session);
        assert_string_equal(session.told, "PC_EV_DISCONNECT -\n");
    }
    /* The last searches end, and find no client. */
    sleep_ms(3200);
    return MUNIT_OK;
}

#endif

static MunitTest tests[] = {
    {"/heartbeat_timeout", test_heartbeat_timeout, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL},
    {"/not_sent", test_not_sent, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL},
    {"/quality", test_quality, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL},
    {"/many_messages", test_many_messages, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL},
    {"/many_requests", test_many_requests, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL},
    {"/broken_handshake", test_broken_handshake, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL},
    {"/kick_in_handshake", test_kick_in_handshake, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL},
    {"/empty_error", test_empty_error, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL},
    {"/disconnect_at_each_moment", test_disconnect_at_each_moment, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL},
    {"/disconnect_while_connecting", test_disconnect_while_connecting, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL},
#ifndef _WIN32
    {"/disconnect_while_encoding", test_disconnect_while_encoding, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL},
#endif
    {"/wrong_key_gets_nothing", test_wrong_key_gets_nothing, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL},
#ifndef _WIN32
    {"/slow_dns", test_slow_dns, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL},
#endif
    {NULL, NULL, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL},
};

const MunitSuite connection_suite = {
    "/connection", tests, NULL, 1, MUNIT_SUITE_OPTION_NONE
};
