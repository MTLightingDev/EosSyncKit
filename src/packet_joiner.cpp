#include "packet_joiner.h"

#include <OSCParser.h>

#include <cstdio>
#include <memory>

namespace eossynckit {
namespace {

struct Args
{
  std::string copy;
  size_t count = 0xffffffff;
  std::unique_ptr<OSCArgument[]> list;
  explicit Args(const std::string& packet) : copy(packet), list(OSCArgument::GetArgs(copy.data(), copy.size(), count))
  {
    if (!list)
      count = 0;
  }
};

}  // namespace

std::optional<std::string> PacketJoiner::add(const std::string& packet)
{
  static const std::string get = "/eos/out/get/";
  if (packet.compare(0, get.size(), get) != 0)
    return packet;
  const std::string path = packet.c_str();
  const size_t p = path.rfind("/list/");
  unsigned long from = 0, total = 0;
  char extra = 0;
  if (p == std::string::npos || std::sscanf(path.c_str() + p, "/list/%lu/%lu%c", &from, &total, &extra) != 2)
    return packet;

  const std::string target = path.substr(0, p);
  const size_t count = Args(packet).count;
  if (from == 0)
  {
    m_Open.erase(target);  // asked again before the first answer was complete
    if (count >= total)
      return packet;
    m_Open[target] = {{packet}, count};
    return std::nullopt;
  }
  const auto o = m_Open.find(target);
  if (o == m_Open.end())
    return std::nullopt;  // its beginning is missing: whoever asked gets no answer, and asks again
  if (o->second.values != from)
  {
    m_Open.erase(o);
    return std::nullopt;
  }
  o->second.packets.push_back(packet);
  o->second.values += count;
  if (o->second.values < total)
    return std::nullopt;

  OSCPacketWriter w(target + "/list/0/" + std::to_string(total));
  for (const std::string& part : o->second.packets)
  {
    const Args a(part);
    w.AddOSCArgList(a.list.get(), a.count);
  }
  m_Open.erase(o);
  size_t size = 0;
  std::unique_ptr<char[]> buf(w.Create(size));
  return buf ? std::optional<std::string>(std::string(buf.get(), size)) : std::nullopt;
}

}  // namespace eossynckit
