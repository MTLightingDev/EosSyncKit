// Put in front of each EosSyncLib file on Linux, so that its Mac code builds there unchanged. Only EosSyncLib sees this file.
#pragma once
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>

// Writing to a connection that the other end closed raises SIGPIPE, which ends the program. On a Mac, EosSyncLib turns that
// off for each socket with SO_NOSIGPIPE. Linux has no such option, only a flag for each send(). Ignoring the signal instead
// would change it for the whole app.
#ifndef SO_NOSIGPIPE
#define SO_NOSIGPIPE 0x10220  // not an option of Linux: it never gets there

inline int eossynckit_setsockopt(int s, int level, int name, const void* value, socklen_t size)
{
  return name == SO_NOSIGPIPE ? 0 : ::setsockopt(s, level, name, value, size);
}
inline ssize_t eossynckit_send(int s, const void* data, size_t size, int flags) { return ::send(s, data, size, flags | MSG_NOSIGNAL); }

#define setsockopt eossynckit_setsockopt
#define send eossynckit_send
#endif
