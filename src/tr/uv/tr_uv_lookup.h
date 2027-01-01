#ifndef TR_UV_LOOKUP_H
#define TR_UV_LOOKUP_H

#include <uv.h>

/*
 * The search for the address of a host.
 *
 * getaddrinfo() can wait for many seconds, and nothing can stop it. So each search has a thread of
 * its own: the loop goes on, and a client can close while its search still waits for the network.
 *
 * Call all these functions from the thread of the loop.
 */
typedef struct tr_uv_lookup_s tr_uv_lookup_t;

/* `done` tells the loop that the search ended. Returns NULL if the search can not start. */
tr_uv_lookup_t* tr_uv_lookup_start(const char* host, uv_async_t* done);

/*
 * Returns 0 if the search still goes on. Returns 1 if it ended: this frees `lookup`, and gives the
 * result of getaddrinfo(). Free `*addresses` with freeaddrinfo(), it is NULL after an error.
 */
int tr_uv_lookup_finish(tr_uv_lookup_t* lookup, int* error, struct addrinfo** addresses);

/* Nobody needs the result any more. `done` gets no call after this. */
void tr_uv_lookup_cancel(tr_uv_lookup_t* lookup);

#endif
