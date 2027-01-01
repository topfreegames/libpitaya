#include <stdlib.h>
#include <stdio.h>
#include <pitaya.h>
#include <stdbool.h>

#include "test_common.h"
#include "flag.h"

static int EV_ORDER[] = {
    PC_EV_CONNECTED,
    PC_EV_PROTO_ERROR,
};

static void
event_cb(pc_client_t* client, int ev_type, void* ex_data, const char* arg1, const char* arg2)
{
    Unused(client); Unused(arg2);
    flag_t *flag = (flag_t*)ex_data;
    int num_called = flag_get_num_called(flag);
    assert_int(num_called, <, ArrayCount(EV_ORDER));
    assert_int(ev_type, ==, EV_ORDER[num_called]);
    if (ev_type == PC_EV_PROTO_ERROR) {
        assert_string_equal(arg1, "Decode Error");
    }
    flag_set(flag);
}

static void
push_handler(pc_client_t *client, const char *route, const pc_buf_t *payload)
{
    Unused(client); Unused(route); Unused(payload);
    munit_error("A malformed push should not reach the user");
}

static void
request_cb(const pc_request_t* req, const pc_buf_t *resp)
{
    Unused(req); Unused(resp);
    munit_error("A malformed response should not reach the user");
}

static void
request_error_cb(const pc_request_t* req, const pc_error_t *error)
{
    assert_int(error->code, ==, PC_RC_RESET);
    flag_set((flag_t*)pc_request_ex_data(req));
}

// The mock server answers a request with the malformed message that has the name of its route.
static MunitResult
test_malformed_message(const MunitParameter params[], void *data)
{
    Unused(data);

    const int ports[] = {g_malformed_message_mock_server.tcp_port, g_malformed_message_mock_server.tls_port};
    const int transports[] = {PC_TR_NAME_UV_TCP, PC_TR_NAME_UV_TLS};

    assert_int(tr_uv_tls_set_ca_file(CRT, NULL), ==, PC_RC_OK);

    for (size_t i = 0; i < ArrayCount(ports); i++) {
        flag_t flag_evs = flag_make();
        flag_t flag_req = flag_make();

        pc_client_config_t config = PC_CLIENT_CONFIG_TEST;
        config.transport_name = transports[i];

        pc_client_init_result_t res = pc_client_init(NULL, &config);
        pc_client_t *client = res.client;
        assert_int(res.rc, ==, PC_RC_OK);

        pc_client_set_push_handler(client, push_handler);
        assert_int(pc_client_add_ev_handler(client, event_cb, &flag_evs, NULL), !=, PC_EV_INVALID_HANDLER_ID);

        assert_int(pc_client_connect(client, LOCALHOST, ports[i], NULL), ==, PC_RC_OK);
        assert_int(flag_wait(&flag_evs, 60), ==, FLAG_SET);

        assert_int(pc_string_request_with_timeout(client, munit_parameters_get(params, "message"), "{}", &flag_req,
                                                  REQ_TIMEOUT, request_cb, request_error_cb), ==, PC_RC_OK);
        assert_int(flag_wait(&flag_evs, 60), ==, FLAG_SET);
        assert_int(flag_wait(&flag_req, 60), ==, FLAG_SET);

        assert_int(pc_client_cleanup(client), ==, PC_RC_OK);

        assert_int(flag_get_num_called(&flag_evs), ==, ArrayCount(EV_ORDER));
        assert_int(flag_get_num_called(&flag_req), ==, 1);

        flag_cleanup(&flag_req);
        flag_cleanup(&flag_evs);
    }

    return MUNIT_OK;
}

static char *messages[] = {
    "response.broken_compression",
    "response.cut_compression",
    "push.broken_compression",
    "push.unknown_route_code",
    "push.route_too_long",
    NULL,
};

static MunitParameterEnum params[] = {
    {"message", messages},
    {NULL, NULL},
};

static MunitTest tests[] = {
    {"", test_malformed_message, NULL, NULL, MUNIT_TEST_OPTION_NONE, params},
    {NULL, NULL, NULL, NULL, MUNIT_TEST_OPTION_NONE, NULL},
};

const MunitSuite malformed_message_suite = {
    "/malformed_message", tests, NULL, 1, MUNIT_SUITE_OPTION_NONE
};
