#include "eossynckit/message.h"

#include "packet_check.h"

#include <OSCParser.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace eossynckit {

std::string Value::text() const
{
  if (auto s = std::get_if<std::string>(&m_V))
    return *s;
  if (auto i = std::get_if<int64_t>(&m_V))
    return std::to_string(*i);
  if (auto b = std::get_if<bool>(&m_V))
    return *b ? "1" : "0";
  if (auto d = std::get_if<double>(&m_V))
  {
    // The shortest text that is still the same 32-bit float: 5.1, not 5.0999999.
    char buf[64] = "";
    for (int digits = 6; digits <= 9; digits++)
    {
      std::snprintf(buf, sizeof buf, "%.*g", digits, *d);
      if (std::strtof(buf, nullptr) == static_cast<float>(*d))
        break;
    }
    return buf;
  }
  return "";
}

std::optional<double> Value::number() const
{
  if (auto i = std::get_if<int64_t>(&m_V))
    return static_cast<double>(*i);
  if (auto d = std::get_if<double>(&m_V))
    return *d;
  if (auto b = std::get_if<bool>(&m_V))
    return *b ? 1.0 : 0.0;
  if (auto s = std::get_if<std::string>(&m_V); s && !s->empty())
  {
    char* end = nullptr;
    const double d = std::strtod(s->c_str(), &end);
    if (*end == 0)
      return d;
  }
  return std::nullopt;
}

std::optional<int64_t> Value::integer() const
{
  if (auto i = std::get_if<int64_t>(&m_V))
    return *i;
  const auto d = number();
  if (d && std::floor(*d) == *d && std::fabs(*d) < 9e15)
    return static_cast<int64_t>(*d);
  return std::nullopt;
}

bool Value::truthy() const
{
  if (auto s = std::get_if<std::string>(&m_V); s && (*s == "true" || *s == "True" || *s == "TRUE"))
    return true;
  const auto d = number();
  return d && *d != 0;
}

std::string Message::encode() const
{
  OSCPacketWriter w(path);
  for (const Value& v : args)
  {
    if (auto s = std::get_if<std::string>(&v.raw()))
      w.AddString(*s);
    else if (auto i = std::get_if<int64_t>(&v.raw()))
    {
      if (*i >= INT32_MIN && *i <= INT32_MAX)
        w.AddInt32(static_cast<int32_t>(*i));
      else
        w.AddInt64(*i);
    }
    else if (auto d = std::get_if<double>(&v.raw()))
      w.AddFloat32(static_cast<float>(*d));
    else if (auto b = std::get_if<bool>(&v.raw()))
      *b ? w.AddTrue() : w.AddFalse();
    else
      w.AddNull();
  }
  size_t size = 0;
  std::unique_ptr<char[]> buf(w.Create(size));
  return buf ? std::string(buf.get(), size) : std::string();
}

std::optional<Message> Message::decode(const std::string& packet)
{
  const size_t end = packet.find('\0');
  if (packet.empty() || packet[0] != '/' || end == std::string::npos || !isSafeToParse(packet))
    return std::nullopt;
  Message m(packet.substr(0, end));
  if (end + 1 >= packet.size())
    return m;
  std::string copy = packet;  // EosSyncLib wants a buffer it may write to
  size_t count = 0xffffffff;
  std::unique_ptr<OSCArgument[]> found(OSCArgument::GetArgs(copy.data(), copy.size(), count));
  if (!found)
    return m;
  for (size_t i = 0; i < count; i++)
  {
    const OSCArgument& a = found[i];
    switch (a.GetType())
    {
      case OSCArgument::OSC_TYPE_TRUE: m.args.emplace_back(true); break;
      case OSCArgument::OSC_TYPE_FALSE: m.args.emplace_back(false); break;
      case OSCArgument::OSC_TYPE_FLOAT32:
      case OSCArgument::OSC_TYPE_FLOAT64:
      {
        double d = 0;
        a.GetDouble(d);
        m.args.emplace_back(d);
        break;
      }
      case OSCArgument::OSC_TYPE_INT32:
      case OSCArgument::OSC_TYPE_INT64:
      case OSCArgument::OSC_TYPE_TIME:
      {
        int64_t n = 0;
        a.GetInt64(n);
        m.args.emplace_back(n);
        break;
      }
      case OSCArgument::OSC_TYPE_NULL: m.args.emplace_back(); break;
      default:
      {
        std::string s;
        if (a.GetString(s))
          m.args.emplace_back(std::move(s));
        else
          m.args.emplace_back();
      }
    }
  }
  return m;
}

std::vector<std::string> splitPath(const std::string& path)
{
  std::vector<std::string> out;
  for (size_t a = 0; a < path.size();)
  {
    const size_t b = std::min(path.find('/', a), path.size());
    if (b > a)
      out.push_back(path.substr(a, b - a));
    a = b + 1;
  }
  return out;
}

bool isReadRequest(const std::string& path)
{
  if (path == "/eos/ping" || path == "/eos/subscribe")
    return true;
  static const std::string get = "/eos/get/";
  if (path.size() <= get.size() || path.compare(0, get.size(), get) != 0)
    return false;
  for (const char c : path)
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || std::strchr("/_.-", c)) || c == 0)
      return false;
  return true;
}

}  // namespace eossynckit
