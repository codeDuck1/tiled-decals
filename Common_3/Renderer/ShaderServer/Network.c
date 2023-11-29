/*
* Copyright (c) 2017-2023 The Forge Interactive Inc.
*
* This file is part of The-Forge
* (see https://github.com/ConfettiFX/The-Forge).
*
* Licensed to the Apache Software Foundation (ASF) under one
* or more contributor license agreements.  See the NOTICE file
* distributed with this work for additional information
* regarding copyright ownership.  The ASF licenses this file
* to you under the Apache License, Version 2.0 (the
* "License"); you may not use this file except in compliance
* with the License.  You may obtain a copy of the License at
*
*   http://www.apache.org/licenses/LICENSE-2.0
*
* Unless required by applicable law or agreed to in writing,
* software distributed under the License is distributed on an
* "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY
* KIND, either express or implied.  See the License for the
* specific language governing permissions and limitations
* under the License.
*/

#include "Network.h"
#include "../../Utilities/Interfaces/ILog.h"

#define ENETWORKUNINITALIZED    INT_MAX


#if defined(_WINDOWS) || defined(XBOX)
/// Windows sockets (WinSock2)

#include <WinSock2.h>
#include <WS2tcpip.h> // inet_pton/inet_ntop
#pragma comment(lib,"ws2_32.lib")

// NOTE: Only SOME windows posix errors have the correct value, others do not
// Here we ensure manually that they all have the correct value.
// Why pretend to have Posix functions if they return Windows errors?
// Nobody knows...
#undef  ENETWORKUNINITALIZED
#define ENETWORKUNINITALIZED  WSANOTINITIALISED
#undef  ENAMETOOLONG
#define ENAMETOOLONG          WSAENAMETOOLONG
#undef  EADDRINUSE
#define EADDRINUSE            WSAEADDRINUSE
#undef  EADDRNOTAVAIL
#define EADDRNOTAVAIL         WSAEADDRNOTAVAIL
#undef  ECONNABORTED
#define ECONNABORTED          WSAECONNABORTED
#undef  ECONNREFUSED
#define ECONNREFUSED          WSAECONNREFUSED
#undef  ECONNRESET
#define ECONNRESET            WSAECONNRESET
#undef  ENOTCONN
#define ENOTCONN              WSAENOTCONN
#undef  EISCONN
#define EISCONN               WSAEISCONN
#undef  EDESTADDRREQ
#define EDESTADDRREQ          WSAEDESTADDRREQ
#undef  EINVAL
#define EINVAL                WSAEINVAL
#undef  EINTR
#define EINTR                 WSAEINTR
#undef  EOPNOTSUPP
#define EOPNOTSUPP            WSAEOPNOTSUPP
#undef  EFAULT
#define EFAULT                WSAEFAULT
#undef  EACCES
#define EACCES                WSAEACCES
#undef  ENOTSOCK
#define ENOTSOCK              WSAENOTSOCK
#undef  EBADF
#define EBADF                 WSAEBADF
#undef  EAFNOSUPPORT
#define EAFNOSUPPORT          WSAEAFNOSUPPORT
#undef  EPROTONOSUPPORT
#define EPROTONOSUPPORT       WSAEPROTONOSUPPORT
#undef  ENOBUFS
#define ENOBUFS               WSAENOBUFS
#undef  ENOMEM
#define ENOMEM                WSA_NOT_ENOUGH_MEMORY
#undef  EMFILE
#define EMFILE                WSAEMFILE
#undef  EAGAIN
#define EAGAIN                WSATRY_AGAIN
#undef  EWOULDBLOCK
#define EWOULDBLOCK           WSAEWOULDBLOCK
#undef  EMSGSIZE
#define EMSGSIZE              WSAEMSGSIZE
#undef  EPIPE
#define EPIPE                 0x7ffffffe
#undef  EIO
#define EIO                   0x7ffffffd
#undef  EPERM
#define EPERM                 0x7ffffffc
#undef  ENFILE
#define ENFILE                0x7ffffffb

typedef int socklen_t;

#define INVALID_SOCKET_HANDLE INVALID_SOCKET

#define close closesocket

#define socketLastError WSAGetLastError

#else
/// Unix BSD-style sockets

#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define INVALID_SOCKET_HANDLE -1

#define socketLastError() errno

#endif

// WinSock2 requires calling init/exit functions
#if defined(_WINDOWS )|| defined(XBOX)

static bool gInitialized = false;

bool initNetwork(void)
{
    if (gInitialized)
        return true;

    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
    {
        LOGF(eERROR, "Failed to initialize Network");
        return false;
    }

    return true;
}

void exitNetwork(void)
{
    if (gInitialized)
        gInitialized = WSACleanup() == 0;
}

#elif defined(NX64)

extern bool initNetwork(void);
extern void exitNetwork(void);

#else

bool initNetwork(void) { return true; }
void exitNetwork(void) {}

#endif


// Some consoles don't support IPV6 so we define fake structs here since they will never be used.
#if defined(NX64) || defined(PROSPERO) || defined(ORBIS)

struct in6_addr {
    unsigned char s6_addr[16];
};

struct sockaddr_in6 {
    uint16_t sin6_family;
    uint16_t sin6_port;
    uint32_t sin6_flowinfo;
    struct in6_addr sin6_addr;
    uint32_t sin6_scope_id;
};

static const struct in6_addr in6addr_any;

#endif


// NOTE: These macros have function-like names but SCREAMING_SNAKE_CASE makes the names too long
#define addrPSaFamily(addr)     (&((struct sockaddr*)addr)->sa_family)
#define addrIsIPV6(addr)        (*addrPSaFamily(addr) == AF_INET6)

#define addrLen(addr)           (addrIsIPV6(addr) \
        ? sizeof(struct sockaddr_in6) \
        : sizeof(struct sockaddr_in))

#define addrPSinPort(addr)      (addrIsIPV6(addr) \
        ? &((struct sockaddr_in6*)addr)->sin6_port \
        : &((struct sockaddr_in*)addr)->sin_port)

#define addrPSinAddr(addr)      (addrIsIPV6(addr) \
        ? (void*)&((struct sockaddr_in6*)addr)->sin6_addr \
        : (void*)&((struct sockaddr_in*)addr)->sin_addr)


static const char* socketLastErrorMessage(void)
{
    switch (socketLastError())
    {
    case ENAMETOOLONG: return "Address too long";
    case EADDRINUSE: return "Address is in use";
    case EADDRNOTAVAIL: return "Address unavailable";
    case ECONNABORTED: return "Connection aborted";
    case ECONNREFUSED: return "Connection refused by peer";
    case ECONNRESET: return "Connection reset by peer";
    case EPIPE: return "Connection was shutdown by host";
    case ENOTCONN: return "Socket is not connected";
    case EISCONN: return "Socket is connected but recipient was specified";
    case ENETUNREACH: return "Network is unreachable";
    case EHOSTUNREACH: return "Host is unreachable";
    case EDESTADDRREQ: return "Socket did not set peer address";
    case EIO: return "System I/O error";
    case EINVAL: return "Invalid argument";
    case EINTR: return "Interrupted operation";
    case EOPNOTSUPP: return "Unsupported operation";
    case EFAULT: return "Pointer not in address space of calling process";
    case EPERM:
    case EACCES: return "Insufficient permissions";
    case ENOTSOCK:
    case EBADF: return "Not a socket";
    case EPROTO:
    case EAFNOSUPPORT:
    case EPROTONOSUPPORT: return "Unsupported protocol";
    case ENOBUFS:
    case ENOMEM: return "Out of memory";
    case EMFILE:
    case ENFILE: return "Too many sockets";
    // These technically will never happen for our calls but since I went though and 
    // collected all relevant errors leaving these out seemed like a shame
#if EAGAIN != EWOULDBLOCK
    case EAGAIN:
#endif
    case EWOULDBLOCK: return "Operation is blocking";
    case EMSGSIZE: return "Message too big for atomic send";
    // Custom error for platforms that require initialization
    case ENETWORKUNINITALIZED: return "Network uninitialized: please call `initNetwork()` before calling network functions";
    // Platform specific errors (Orbis/Prospero)
#ifdef EADHOC
    case EADHOC: return "SCE - TCP was attempted in the ad hoc communication mode";
#endif
#ifdef EINACTIVEDISABLED
    case EINACTIVEDISABLED: return "SCE - Network disconnection occurred because of an IP address release";
#endif
#ifdef ERETURN
    case ERETURN: return "SCE - NetCtl library error was returned";
#endif
#ifdef ENETINTR
    case ENETINTR: return "SCE - Interrupted operation";
#endif
    // Unrecognized error (ideally should never happen)
    default: LOGF(eINFO, "CODE %d", socketLastError());  return "Generic Socket Error";
    }
}


static bool socketError(const char* msg, const SocketAddr* addr)
{
    if (addr)
    {
        char host[SOCKET_HOST_MAX_SIZE];
        uint16_t port = 0;
        socketAddrToHostPort(addr, host, sizeof(host), &port);
        LOGF(eERROR, "%s `%s:%u`: %s", msg, host, (uint32_t)port, socketLastErrorMessage());
    }
    else
    {
        LOGF(eERROR, "%s: %s", msg, socketLastErrorMessage());
    }
    return false;
}


bool socketAddrFromHostPort(SocketAddr* addr, const char* host, uint16_t port)
{
    ASSERT(addr);
    memset(addr, 0, sizeof(SocketAddr));

    // IPV6 addresses contain `:`, and IPV4 addresses do not
    // If no host is provided, then we default to IPV4
    int hasColon = host && host > SOCKET_HOST_ANY6 && memchr(host, ':', strnlen(host, SOCKET_HOST_MAX_SIZE));
    int family = (host == SOCKET_HOST_ANY6 || hasColon) ? AF_INET6 : AF_INET;
    
    *addrPSaFamily(addr) = family;
    *addrPSinPort(addr) = htons(port);

    // IPV6 requires we initialize wildcard addresses with `in6addr_any`
    if (family == AF_INET6 && host == SOCKET_HOST_ANY6)
    {
        memcpy(addrPSinAddr(addr), &in6addr_any, sizeof(in6addr_any));
    }
    // Since we memset to 0, we only need to set an IPV4 address if one is provided
    else if (host && host[0])
    {
        const char* realHost = (strncmp(host, "localhost", 9) == 0)
            ? "127.0.0.1"
            : host;

        if (!inet_pton(family, realHost, addrPSinAddr(addr)))
        {
            LOGF(eERROR, "Failed to create socket address from `%s:%u`: %s", host, (uint32_t)port, socketLastErrorMessage());
            return false;
        }
    }

    return true;
}

void socketAddrToHostPort(const SocketAddr* addr, char* host, size_t hostSize, uint16_t* port)
{
    ASSERT(addr);
    
    if (host)
        inet_ntop(*addrPSaFamily(addr), addrPSinAddr(addr), host, (socklen_t)hostSize);

    if (port)
        *port = ntohs(*addrPSinPort(addr));
}

bool socketCreateServer(Socket* sock, const SocketAddr* addr, int backlog)
{
    ASSERT(sock);
    *sock = SOCKET_INVALID;

    int family = *addrPSaFamily(addr);
    Socket s = socket(family, SOCK_STREAM, 0);

    if (s == INVALID_SOCKET_HANDLE)
        return socketError("Failed to create socket", NULL);

    // This is just a convenience option so we don't care if it fails
    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const void*)&yes, sizeof(yes));

    socklen_t len = addrLen(addr);
    if (bind(s, (struct sockaddr*)addr->mStorage, len) != 0)
        return socketError("Failed to bind to socket address", addr);

    if (listen(s, backlog) != 0)
        return socketError("Failed to listen on socket at", addr);

    *sock = s;
    return true;
}

bool socketCreateClient(Socket* sock, const SocketAddr* addr)
{
	ASSERT(sock);
    *sock = SOCKET_INVALID;

	int family = *addrPSaFamily(addr);
	Socket s = socket(family, SOCK_STREAM, 0);

	if (s == INVALID_SOCKET_HANDLE)
		return socketError("Failed to create socket", NULL);
	
	socklen_t len = addrLen(addr);
	if (connect(s, (struct sockaddr*)addr->mStorage, len) != 0)
		return socketError("Failed to connect to socket address", addr);

    *sock = s;
	return true;
}

bool socketDestroy(Socket* sock)
{
    ASSERT(sock);
    ASSERT(*sock != SOCKET_INVALID && "Socket has not been initialized");
    #ifndef _WIN32
    shutdown(*sock, SHUT_RDWR);
    #endif
    if (close(*sock) != 0)
        return socketError("Failed to destroy socket", NULL);

    *sock = SOCKET_INVALID;
    return true;
}

bool socketAccept(Socket* sock, Socket* conn, SocketAddr* connAddr)
{
    ASSERT(sock && conn && connAddr);
    ASSERT(*sock != SOCKET_INVALID && "Socket has not been initialized");
    *conn = SOCKET_INVALID;

    socklen_t len = sizeof(struct sockaddr_in6);
    Socket s = accept(*sock, (struct sockaddr*)connAddr->mStorage, &len);

    if (s == INVALID_SOCKET_HANDLE)
    {
        // You can make `socketAccept` exit early by closing the socket, which is not an error
        // AFAIK this is the only way to interrupt a blocking `accept` without platform-specific stuff.
#if defined(__APPLE__) || defined(NX64)
		int inter = ECONNABORTED;
#elif defined(ORBIS) || defined (PROSPERO)
        int inter = ENETINTR;
#else
        int inter = EINTR;
#endif
		if (socketLastError() != inter)
            LOGF(eERROR, "Failed to accept new connection: %s", socketLastErrorMessage());
        return false;
    }

    *conn = s;
    return true;
}

ssize_t socketSend(Socket* sock, const void* data, size_t dataSize)
{
    ASSERT(sock && data);
    ASSERT(*sock != SOCKET_INVALID && "Socket has not been initialized");

    ssize_t r = send(*sock, data, (int)dataSize, 0);
    if (r < 0)
        return socketError("Failed to send data to socket", NULL);

    return r;
}

ssize_t socketRecv(Socket* sock, void* data, size_t dataSize)
{
    ASSERT(sock && data);
    ASSERT(*sock != SOCKET_INVALID && "Socket has not been initialized");

    ssize_t r = recv(*sock, data, (int)dataSize, 0);
    if (r < 0)
        return socketError("Failed to receive data from socket", NULL);

    return r;
}
