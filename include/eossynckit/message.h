// One OSC message, copied out of EosSyncLib's buffers so that it can be kept.
#pragma once
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace eossynckit {

using Clock = std::chrono::steady_clock;

class Value
{
public:
  Value() = default;  // OSC "null"
  Value(bool v) : m_V(v) {}
  Value(int v) : m_V(int64_t(v)) {}
  Value(int64_t v) : m_V(v) {}
  Value(double v) : m_V(v) {}  // sent as a 32-bit float, which is what Eos expects
  Value(std::string v) : m_V(std::move(v)) {}
  Value(const char* v) : m_V(std::string(v)) {}

  // Eos sends the same field as text or as a number depending on its content, so read it by what you need.
  std::string text() const;
  std::optional<int64_t> integer() const;
  std::optional<double> number() const;
  bool truthy() const;  // true, a number other than 0, "1" or "true"

  const std::variant<std::monostate, bool, int64_t, double, std::string>& raw() const { return m_V; }
  bool operator==(const Value& o) const { return m_V == o.m_V; }

private:
  std::variant<std::monostate, bool, int64_t, double, std::string> m_V;
};

struct Message
{
  std::string path;
  std::vector<Value> args;
  Clock::time_point arrived{};  // when its bytes were read from the network

  Message() = default;
  explicit Message(std::string p, std::vector<Value> a = {}) : path(std::move(p)), args(std::move(a)) {}
  std::string text(size_t i) const { return i < args.size() ? args[i].text() : std::string(); }

  std::string encode() const;                                       // an OSC packet, without framing
  static std::optional<Message> decode(const std::string& packet);  // nullopt if it is not a message, or is damaged
};

// "/eos/out/get/cue/1/5" -> {"eos", "out", "get", "cue", "1", "5"}
std::vector<std::string> splitPath(const std::string& path);

// True for the only messages a Session sends by itself or accepts from an app: requests for data, ping and subscribe.
bool isReadRequest(const std::string& path);

}  // namespace eossynckit
