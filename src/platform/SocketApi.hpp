#pragma once

#include "Socket.hpp"

// The OS's BSD socket API (bind, setsockopt, sendto, inet_pton, …), which is
// the same on every platform once its headers are in. Include it in .cpp
// files only: on Windows it brings in winsock2.h. Opening and closing a
// socket differs, so that's Socket's job.

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>

#pragma comment(lib, "ws2_32.lib")

using NativeSocket = SOCKET;
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>

using NativeSocket = int;
#endif

inline NativeSocket Native(const Socket& socket) { return static_cast<NativeSocket>(socket.Handle()); }
