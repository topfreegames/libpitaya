// The functions of libpitaya on the web. A page cannot open a connection to a TCP port, so pc_client_init() gives no client, connect_to_host() fails, and the
// functions that need a client are never called.
#include <pc_assert.h>
#include <pitaya.h>

pc_client_init_result_t pc_client_init(void *, const pc_client_config_t *) {
	return { nullptr, PC_RC_NO_TRANS };
}

const char *pc_client_rc_str(int p_code) {
	return p_code == PC_RC_NO_TRANS ? "PC_RC_NO_TRANS" : "PC_RC_INVALID_STATE";
}

int pc_lib_add_pinned_public_key_from_certificate_string(const char *) {
	return PC_RC_NO_TRANS;
}

int tr_uv_tls_set_ca_file(const char *, const char *) {
	return PC_RC_NO_TRANS;
}

int pc_lib_get_default_log_level() {
	return PC_LOG_DISABLE;
}

void pc_lib_init(void (*)(int, const char *, ...), void *(*)(size_t), void (*)(void *), void *(*)(void *, size_t), pc_lib_client_info_t) {}
void pc_lib_set_default_log_level(int) {}
void pc_update_client_info(pc_lib_client_info_t) {}
void pc_lib_skip_key_pin_check(bool) {}
void pc_lib_clear_pinned_public_keys() {}
void update_assert(void (*)(const char *, const char *, int)) {}

int pc_client_add_ev_handler(pc_client_t *, pc_event_cb_t, void *, void (*)(void *)) {
	return PC_RC_NO_TRANS;
}

int pc_client_connect(pc_client_t *, const char *, int, const char *) {
	return PC_RC_NO_TRANS;
}

int pc_client_disconnect(pc_client_t *) {
	return PC_RC_NO_TRANS;
}

int pc_client_cleanup(pc_client_t *) {
	return PC_RC_NO_TRANS;
}

int pc_client_state(pc_client_t *) {
	return PC_ST_UNKNOWN;
}

int pc_client_conn_quality(pc_client_t *) {
	return PC_RC_NO_TRANS;
}

int pc_binary_request_with_timeout(pc_client_t *, const char *, uint8_t *, int64_t, void *, int, pc_request_success_cb_t, pc_request_error_cb_t) {
	return PC_RC_NO_TRANS;
}

int pc_binary_notify_with_timeout(pc_client_t *, const char *, uint8_t *, int64_t, void *, int, pc_notify_error_cb_t) {
	return PC_RC_NO_TRANS;
}

void *pc_client_ex_data(const pc_client_t *) {
	return nullptr;
}

const char *pc_client_serializer(pc_client_t *) {
	return nullptr;
}

pc_client_t *pc_request_client(const pc_request_t *) {
	return nullptr;
}

void *pc_request_ex_data(const pc_request_t *) {
	return nullptr;
}

pc_client_t *pc_notify_client(const pc_notify_t *) {
	return nullptr;
}

const char *pc_notify_route(const pc_notify_t *) {
	return "";
}

void pc_client_free_serializer(const char *) {}
void pc_client_set_push_handler(pc_client_t *, pc_push_handler_cb_t) {}
