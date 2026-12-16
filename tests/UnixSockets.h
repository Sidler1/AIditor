#pragma once

#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>

// Some sandboxes, also those of coding agents, refuse Unix sockets with a path.
inline bool mayCreateUnixSockets()
{
    const int descriptor = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (descriptor < 0)
        return errno != EPERM && errno != EACCES;
    ::close(descriptor);
    return true;
}
