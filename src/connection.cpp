#include "connection.h"

#include "net.h"

#include <algorithm>

namespace eossynckit {

static OSCStream::EnumFrameMode mode(Framing f)
{
  return f == Framing::Slip ? OSCStream::FRAME_MODE_1_1 : OSCStream::FRAME_MODE_1_0;
}

Connection::Connection(Framing f) : m_Mode(mode(f)), m_Tcp(EosTcp::Create()), m_Stream(m_Mode) { startNetwork(); }

Connection::~Connection() { m_Tcp->Shutdown(); }

bool Connection::isOpen() const { return m_Tcp->GetConnectState() == EosTcp::CONNECT_CONNECTED; }

bool Connection::open(const std::string& ip, unsigned short port, int timeoutMs, const std::atomic<bool>* cancel)
{
  if (!m_Tcp->Initialize(m_Log, ip.c_str(), port))
    return false;
  const auto end = Clock::now() + std::chrono::milliseconds(timeoutMs);
  while (m_Tcp->GetConnectState() == EosTcp::CONNECT_IN_PROGRESS && Clock::now() < end && !(cancel && *cancel))
    m_Tcp->Tick(m_Log);  // waits a moment by itself
  return isOpen();
}

bool Connection::send(const std::vector<std::string>& packets)
{
  std::string all;
  for (const std::string& p : packets)
  {
    size_t size = p.size();
    std::unique_ptr<char[]> frame(OSCStream::CreateFrame(m_Mode, p.data(), size));
    if (!frame)
      return false;
    all.append(frame.get(), size);
  }
  return isOpen() && (all.empty() || m_Tcp->Send(m_Log, all.data(), all.size()));
}

std::vector<std::string> Connection::receive(int waitMs)
{
  std::vector<std::string> out;
  size_t size = 0;
  // Below a second: EosSyncLib works out longer waits wrongly.
  const char* data = m_Tcp->Recv(m_Log, static_cast<unsigned int>(std::clamp(waitMs, 0, 999)), size);
  if (!data || !size)
    return out;
  m_Stream.Add(data, size);
  while (true)
  {
    std::unique_ptr<char[]> frame(m_Stream.GetNextFrame(size));
    if (!frame)
      return out;
    if (size)
      out.emplace_back(frame.get(), size);
  }
}

}  // namespace eossynckit
