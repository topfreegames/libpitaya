#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
/* SIO_TCP_INFO is there since Windows 10, version 1703. An older Windows refuses the call. */
#undef _WIN32_WINNT
#undef NTDDI_VERSION
#define _WIN32_WINNT 0x0A00
#define NTDDI_VERSION 0x0A000003
#endif

#include "tr_uv_rtt.h"

#ifdef _WIN32
#include <mstcpip.h>
#ifndef SIO_TCP_INFO
/* The headers of an old MinGW do not have it. */
#define SIO_TCP_INFO _WSAIORW(IOC_VENDOR, 39)
typedef struct {
    int State;
    ULONG Mss;
    ULONG64 ConnectionTimeMs;
    BOOLEAN TimestampsEnabled;
    ULONG RttUs;
    ULONG MinRttUs;
    ULONG BytesInFlight;
    ULONG Cwnd;
    ULONG SndWnd;
    ULONG RcvWnd;
    ULONG RcvBuf;
    ULONG64 BytesOut;
    ULONG64 BytesIn;
    ULONG BytesReordered;
    ULONG BytesRetrans;
    ULONG FastRetrans;
    ULONG DupAcksIn;
    ULONG TimeoutEpisodes;
    UCHAR SynRetrans;
} TCP_INFO_v0;
#endif
#else
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#endif

int tr_uv_rtt(const uv_tcp_t* socket)
{
    uv_os_fd_t fd;

    if (uv_fileno((const uv_handle_t*)socket, &fd)) {
        return -1;
    }

#if defined(_WIN32)
    {
        DWORD version = 0;
        DWORD size = 0;
        TCP_INFO_v0 info;
        if (!WSAIoctl((SOCKET)fd, SIO_TCP_INFO, &version, sizeof(version), &info, sizeof(info), &size, NULL, NULL)) {
            return (int)(info.RttUs / 1000);
        }
    }
#elif defined(__APPLE__)
    {
        struct tcp_connection_info info;
        socklen_t size = sizeof(info);
        if (!getsockopt(fd, IPPROTO_TCP, TCP_CONNECTION_INFO, &info, &size)) {
            return (int)info.tcpi_srtt;
        }
    }
#elif defined(__linux__)
    {
        struct tcp_info info;
        socklen_t size = sizeof(info);
        if (!getsockopt(fd, IPPROTO_TCP, TCP_INFO, &info, &size)) {
            return (int)(info.tcpi_rtt / 1000);
        }
    }
#endif
    return -1;
}
