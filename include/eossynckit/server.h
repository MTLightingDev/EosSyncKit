// A TCP server with EosSyncLib's own interface, for apps that let others connect to them.
#pragma once
#include <EosLog.h>
#include <EosTcp.h>

#include <memory>
#include <string>

namespace eossynckit {

// EosSyncLib's server, or a replacement on systems where that one can't say who connected (compat::kAcceptAddress).
std::unique_ptr<EosTcpServer> makeTcpServer();

struct Client
{
  std::unique_ptr<EosTcp> tcp;  // empty: nobody connected in time
  std::string ip;
  unsigned short port = 0;
};
Client accept(EosTcpServer& server, EosLog& log, unsigned int timeoutMs);

}  // namespace eossynckit
