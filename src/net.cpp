#include "windows_version.h"

#include "net.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

namespace eossynckit {

void startNetwork()
{
#ifdef _WIN32
  static const int started = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d); }();
  (void)started;
#endif
}

std::string resolve(const std::string& host)
{
  startNetwork();
  in_addr numeric{};
  if (inet_pton(AF_INET, host.c_str(), &numeric) == 1)
    return host;
  addrinfo hints{}, *found = nullptr;
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  if (host.empty() || getaddrinfo(host.c_str(), nullptr, &hints, &found) != 0 || !found)
    return "";
  char text[INET_ADDRSTRLEN] = "";
  inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(found->ai_addr)->sin_addr, text, sizeof text);
  freeaddrinfo(found);
  return text;
}

}  // namespace eossynckit
