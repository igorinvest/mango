#pragma once

#include <cstdint>

// One IPv4 socket, closed when this goes away. On Windows it also starts the
// socket library for as long as it's open. Its calls go through the BSD API
// in SocketApi.hpp, on Native(socket). Backed by Socket_Posix.cpp and
// Socket_Windows.cpp.
class Socket
{
   public:
    // type: SOCK_STREAM or SOCK_DGRAM; protocol 0 for the type's default.
    // IsOpen() says whether it worked.
    Socket(int type, int protocol = 0);
    ~Socket();

    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    [[nodiscard]] bool IsOpen() const { return m_handle != kClosed; }

    // The OS's handle; Native() in SocketApi.hpp gives it its type.
    [[nodiscard]] std::intptr_t Handle() const { return m_handle; }

   private:
    static constexpr std::intptr_t kClosed = -1;

    // SOCKET on Windows, an fd elsewhere. Kept as an integer, so this
    // header doesn't need the OS's socket headers.
    std::intptr_t m_handle = kClosed;
};
