// Eos splits a reply over 512 bytes into packets named .../list/<from>/<total>. This makes one packet of them again,
// named .../list/0/<total>, keeping every value's OSC type.
#pragma once
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace eossynckit {

class PacketJoiner
{
public:
  // The whole packet, or nullopt while more of it is to come. Anything but a split reply passes through unchanged.
  std::optional<std::string> add(const std::string& packet);
  void clear() { m_Open.clear(); }

private:
  struct Open
  {
    std::vector<std::string> packets;
    size_t values = 0;
  };
  std::map<std::string, Open> m_Open;  // by path, without the position
};

}  // namespace eossynckit
