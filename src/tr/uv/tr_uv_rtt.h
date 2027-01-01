#ifndef TR_UV_RTT_H
#define TR_UV_RTT_H

#include <uv.h>

/*
 * The round-trip time of a connection in milliseconds, as the system measures it. Returns -1 if the
 * system does not tell it.
 *
 * The heartbeats can not tell it: the server does not answer one, it sends its own ones.
 */
int tr_uv_rtt(const uv_tcp_t* socket);

#endif
