// EosSyncLib (0c4453b to d5170d7) trusts what a packet says about itself: a blob's length, and that text has an end. A
// damaged packet makes it read outside the packet, which can crash the app. So packets are checked here before EosSyncLib
// parses them.
#pragma once
#include <cstdint>
#include <string>

namespace eossynckit {

// False if OSCArgument::GetArgs, or using what it returns, would read outside the packet. This takes the same steps as
// GetArgs. Other damage, such as a missing value, is left to it: it stops there safely.
inline bool isSafeToParse(const std::string& packet)
{
  const size_t size = packet.size();
  const size_t comma = packet.find(',');
  if (comma == std::string::npos)
    return true;  // no values
  const size_t end = packet.find('\0', comma);
  if (end == std::string::npos)
    return true;  // its list of types never ends, so there is nothing after it to read
  size_t at = comma + (end - comma + 4) / 4 * 4;
  for (size_t i = comma + 1; i < end; i++)
  {
    const size_t left = at < size ? size - at : 0;
    size_t used = 0;
    switch (packet[i])
    {
      case 'c': case 'i': case 'f': case 'r': case 'm': used = 4; break;
      case 'h': case 'd': case 't': used = 8; break;
      case 'T': case 'F': case 'N': case 'I': break;
      case 's':
      {
        if (left < 4)
          return true;
        const size_t zero = packet.find('\0', at);
        if (zero == std::string::npos)
          return false;
        used = (zero - at + 4) / 4 * 4;
        break;
      }
      case 'b':
      {
        if (left < 4)
          return true;
        uint32_t length = 0;
        for (size_t k = 0; k < 4; k++)
          length = length << 8 | static_cast<unsigned char>(packet[at + k]);
        if (length > left - 4 || (length + 3) / 4 * 4 > left - 4)
          return false;
        used = 4 + (length + 3) / 4 * 4;
        break;
      }
      default: return true;  // GetArgs stops at a type it doesn't know
    }
    if (used > left)
      return true;  // and at a value that is cut short
    at += used;
  }
  return true;
}

}  // namespace eossynckit
