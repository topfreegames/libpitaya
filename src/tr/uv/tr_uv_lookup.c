#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#endif

#include <string.h>

#include <pitaya.h>
#include <pc_lib.h>

#include "tr_uv_lookup.h"

struct tr_uv_lookup_s {
    char* host;
    uv_async_t* done; /* NULL: canceled, the thread frees this object */
    int is_done;
    int error;
    struct addrinfo* addresses;
};

/*
 * One mutex for all searches, and it lives for ever: the thread of a canceled search can end after
 * its client is gone.
 */
static uv_once_t lookup_once = UV_ONCE_INIT;
static uv_mutex_t lookup_mutex;

static void lookup__init_mutex(void)
{
    uv_mutex_init(&lookup_mutex);
}

static void lookup__free(tr_uv_lookup_t* lookup)
{
    pc_lib_free(lookup->host);
    pc_lib_free(lookup);
}

/* This thread writes no log: the function of the log can be gone after the client is closed. */
static void lookup__thread_fn(void* arg)
{
    tr_uv_lookup_t* lookup = (tr_uv_lookup_t*)arg;
    struct addrinfo hints;
    struct addrinfo* addresses = NULL;
    int error;
    int is_canceled;

    memset(&hints, 0, sizeof(struct addrinfo));
    hints.ai_family = AF_UNSPEC;
    hints.ai_flags = AI_ADDRCONFIG;
    hints.ai_socktype = SOCK_STREAM;

    error = getaddrinfo(lookup->host, NULL, &hints, &addresses);
    if (error) {
        addresses = NULL;
    }

    uv_mutex_lock(&lookup_mutex);
    is_canceled = lookup->done == NULL;
    if (!is_canceled) {
        lookup->error = error;
        lookup->addresses = addresses;
        lookup->is_done = 1;
        uv_async_send(lookup->done);
    }
    uv_mutex_unlock(&lookup_mutex);

    if (is_canceled) {
        if (addresses) {
            freeaddrinfo(addresses);
        }
        lookup__free(lookup);
    }
}

tr_uv_lookup_t* tr_uv_lookup_start(const char* host, uv_async_t* done)
{
    uv_thread_t thread;
    tr_uv_lookup_t* lookup = (tr_uv_lookup_t*)pc_lib_malloc(sizeof(tr_uv_lookup_t));

    uv_once(&lookup_once, lookup__init_mutex);

    memset(lookup, 0, sizeof(tr_uv_lookup_t));
    lookup->host = (char*)pc_lib_strdup(host);
    lookup->done = done;

    if (uv_thread_create(&thread, lookup__thread_fn, lookup)) {
        lookup__free(lookup);
        return NULL;
    }

    /* Nobody waits for the end of this thread. */
#ifdef _WIN32
    CloseHandle(thread);
#else
    pthread_detach(thread);
#endif
    return lookup;
}

int tr_uv_lookup_finish(tr_uv_lookup_t* lookup, int* error, struct addrinfo** addresses)
{
    int is_done;

    uv_mutex_lock(&lookup_mutex);
    is_done = lookup->is_done;
    uv_mutex_unlock(&lookup_mutex);

    if (is_done) {
        *error = lookup->error;
        *addresses = lookup->addresses;
        lookup__free(lookup);
    }
    return is_done;
}

void tr_uv_lookup_cancel(tr_uv_lookup_t* lookup)
{
    int is_done;

    uv_mutex_lock(&lookup_mutex);
    is_done = lookup->is_done;
    lookup->done = NULL;
    uv_mutex_unlock(&lookup_mutex);

    /* If it is not done, its thread frees it. */
    if (is_done) {
        if (lookup->addresses) {
            freeaddrinfo(lookup->addresses);
        }
        lookup__free(lookup);
    }
}
