#include "windows_version.h"

#include "eossynckit/server.h"

#include "eossynckit/compat.h"
#include "net.h"
#include "probes.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace eossynckit {

#ifndef _WIN32
namespace {

sockaddr_in address(const char* ip, unsigned short port)
{
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = ip ? inet_addr(ip) : htonl(INADDR_ANY);
  return a;
}

// Like EosTcpServer_Mac, but it gives accept() the room it has for the address.
class TcpServer : public EosTcpServer
{
public:
  ~TcpServer() override { close(); }
  bool Initialize(EosLog& log, unsigned short port) override { return Initialize(log, nullptr, port); }
  bool Initialize(EosLog& log, const char* ip, unsigned short port) override
  {
    if (m_Socket != -1)
      return true;
    m_Socket = ::socket(AF_INET, SOCK_STREAM, 0);
    const int on = 1;
    ::setsockopt(m_Socket, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    const sockaddr_in a = address(ip, port);
    if (m_Socket == -1 || ::bind(m_Socket, reinterpret_cast<const sockaddr*>(&a), sizeof a) == -1 || ::listen(m_Socket, SOMAXCONN) == -1)
    {
      log.AddError(std::string("tcp server could not listen: ") + std::strerror(errno));
      close();
      return false;
    }
    ::fcntl(m_Socket, F_SETFL, O_NONBLOCK);
    m_Listening = true;
    return true;
  }
  void Shutdown() override { close(); }
  EosTcp* Recv(EosLog& log, unsigned int timeoutMs, void* addr, int* addrSize) override
  {
    pollfd p{m_Socket, POLLIN, 0};
    if (m_Socket == -1 || ::poll(&p, 1, static_cast<int>(timeoutMs)) <= 0)
      return nullptr;
    socklen_t size = addr && addrSize ? static_cast<socklen_t>(*addrSize) : 0;
    int s = ::accept(m_Socket, size ? static_cast<sockaddr*>(addr) : nullptr, size ? &size : nullptr);
    if (s == -1)
    {
      log.AddError(std::string("tcp server could not accept: ") + std::strerror(errno));
      return nullptr;
    }
    ::fcntl(s, F_SETFL, ::fcntl(s, F_GETFL, 0) & ~O_NONBLOCK);
#ifdef SO_NOSIGPIPE
    const int on = 1;
    ::setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
    if (addrSize)
      *addrSize = static_cast<int>(size);
    EosTcp* tcp = EosTcp::Create();
    tcp->InitializeAccepted(log, &s);
    return tcp;
  }

private:
  int m_Socket = -1;
  void close()
  {
    if (m_Socket != -1)
      ::close(m_Socket);
    m_Socket = -1;
    m_Listening = false;
  }
};

}  // namespace
#endif

namespace compat {

bool peerAddressHasFallback()
{
#ifdef _WIN32
  return false;  // EosSyncLib's Windows server never had the problem
#else
  return true;
#endif
}

// Connects to EosSyncLib's own server on this computer's loopback address. If the test itself can't run, the fallback
// is used, which is right either way.
bool nativeReportsPeerAddress()
{
#ifdef _WIN32
  return true;
#else
  for (int attempt = 0; attempt < 3; attempt++)  // another program could take the port in between
  {
    sockaddr_in at = address("127.0.0.1", 0);
    socklen_t size = sizeof at;
    const int finder = ::socket(AF_INET, SOCK_STREAM, 0);
    const bool found = finder != -1 && ::bind(finder, reinterpret_cast<sockaddr*>(&at), sizeof at) == 0 &&
                       ::getsockname(finder, reinterpret_cast<sockaddr*>(&at), &size) == 0;
    if (finder != -1)
      ::close(finder);
    if (!found)
      return false;
    EosLog log;
    std::unique_ptr<EosTcpServer> server(EosTcpServer::Create());
    if (!server || !server->Initialize(log, "127.0.0.1", ntohs(at.sin_port)))
      continue;
    const int client = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in mine{}, seen{};
    size = sizeof mine;
    bool ok = client != -1 && ::connect(client, reinterpret_cast<sockaddr*>(&at), sizeof at) == 0 &&
              ::getsockname(client, reinterpret_cast<sockaddr*>(&mine), &size) == 0;
    if (ok)
    {
      int seenSize = sizeof seen;
      std::unique_ptr<EosTcp> tcp(server->Recv(log, 500, &seen, &seenSize));
      ok = tcp && seenSize == static_cast<int>(sizeof seen) && seen.sin_addr.s_addr == mine.sin_addr.s_addr && seen.sin_port == mine.sin_port;
    }
    if (client != -1)
      ::close(client);
    return ok;
  }
  return false;
#endif
}

}  // namespace compat

std::unique_ptr<EosTcpServer> makeTcpServer()
{
  startNetwork();
#ifndef _WIN32
  if (compat::provider(compat::kAcceptAddress) == compat::Provider::Fallback)
    return std::make_unique<TcpServer>();
#endif
  return std::unique_ptr<EosTcpServer>(EosTcpServer::Create());
}

Client accept(EosTcpServer& server, EosLog& log, unsigned int timeoutMs)
{
  Client c;
  sockaddr_in a{};
  int size = sizeof a;
  c.tcp.reset(server.Recv(log, timeoutMs, &a, &size));
  if (c.tcp && size == static_cast<int>(sizeof a))
  {
    char text[INET_ADDRSTRLEN] = "";
    inet_ntop(AF_INET, &a.sin_addr, text, sizeof text);
    c.ip = text;
    c.port = ntohs(a.sin_port);
  }
  return c;
}

}  // namespace eossynckit
