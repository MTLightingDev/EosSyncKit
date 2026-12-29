// Eos splits a reply over 512 bytes into packets named .../list/<from>/<total>. This makes one packet of them again,
// named .../list/0/<total>, keeping every value's OSC type.
#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace eossynckit {

class PacketJoiner
{
public:
  // Far more than Eos needs, as it answers in order. They stop another host from using up the memory.
  static constexpr size_t kMaxOpen = 64;
  static constexpr size_t kMaxBytes = 4 * 1024 * 1024;  // of all unfinished replies together

  // The whole packet, or nullopt while more of it is to come. Anything but a split reply passes through unchanged.
  // A reply that is dropped, by a limit or because a part is wrong, gets no answer: whoever asked for it asks again.
  std::optional<std::string> add(const std::string& packet);
  void clear();

private:
  struct Open
  {
    std::vector<std::string> packets;
    size_t values = 0;
    size_t bytes = 0;
    uint64_t order = 0;  // lower is older
  };
  using Replies = std::map<std::string, Open>;  // by path, without the position
  void drop(Replies::iterator o);
  void dropOldest();

  Replies m_Open;
  size_t m_Bytes = 0;  // of all in m_Open
  uint64_t m_Next = 0;
};

}  // namespace eossynckit
