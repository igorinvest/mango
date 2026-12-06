#include "Socket.hpp"

#include "SocketApi.hpp"

Socket::Socket(int type, int protocol)
{
    // Counted by Windows: each socket starts it and cleans it up once.
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
    {
        return;
    }
    const SOCKET handle = socket(AF_INET, type, protocol);
    if (handle == INVALID_SOCKET)
    {
        WSACleanup();
        return;
    }
    m_handle = static_cast<std::intptr_t>(handle);
}

Socket::~Socket()
{
    if (IsOpen())
    {
        closesocket(static_cast<SOCKET>(m_handle));
        WSACleanup();
    }
}
