#include "Socket.hpp"

#include <sys/socket.h>
#include <unistd.h>

#include <netinet/in.h>

Socket::Socket(int type, int protocol)
{
    const int fd = socket(AF_INET, type, protocol);
    if (fd >= 0)
    {
        m_handle = fd;
    }
}

Socket::~Socket()
{
    if (IsOpen())
    {
        close(static_cast<int>(m_handle));
    }
}
