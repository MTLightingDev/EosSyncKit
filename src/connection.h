// One TCP connection: EosSyncLib's socket and OSC framing, handing over whole packets.
#pragma once
#include "eossynckit/session.h"

#include <EosLog.h>
#include <EosTcp.h>
#include <OSCParser.h>

#include <memory>
#include <string>
#include <vector>

namespace eossynckit {

class Connection
{
public:
  explicit Connection(Framing f);
  ~Connection();

  bool open(const std::string& ip, unsigned short port, int timeoutMs, const std::atomic<bool>* cancel);
  bool isOpen() const;
  // Sends packets together. False once the connection is gone.
  bool send(const std::vector<std::string>& packets);
  // Waits up to `waitMs` for data and returns the packets that are complete.
  std::vector<std::string> receive(int waitMs);
  EosLog& log() { return m_Log; }

private:
  OSCStream::EnumFrameMode m_Mode;
  EosLog m_Log;
  std::unique_ptr<EosTcp> m_Tcp;
  OSCStream m_Stream;
};

}  // namespace eossynckit
