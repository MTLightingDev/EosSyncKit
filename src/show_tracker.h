// Follows which show is open from what Eos says, and decides when to ask for its file.
#pragma once
#include "eossynckit/message.h"
#include "eossynckit/show_identity.h"

namespace eossynckit {

std::string fileOf(const std::string& path);    // "C:/Shows/Main.esf3d" -> "Main.esf3d"
std::string fileStem(const std::string& path);  // "C:/Shows/Main.esf3d" -> "Main"

class ShowTracker
{
public:
  static constexpr int kMostAsks = 10;
  static constexpr std::chrono::milliseconds kPause{500};

  void note(const Message& m);
  bool shouldAsk(Clock::time_point now);  // true: send /eos/get/show/path now
  void reset() { *this = ShowTracker(); }
  const ShowIdentity& identity() const { return m_Id; }

private:
  ShowIdentity m_Id;
  bool m_Wanted = false;  // the path
  int m_Asks = 0;
  Clock::time_point m_Next{};
  std::string m_Before;  // the path before a save. Eos may still give it for a moment

  void become(ShowIdentity::State state, const std::string& name);
  void setPath(const std::string& path);
  void want(const std::string& before);
};

}  // namespace eossynckit
