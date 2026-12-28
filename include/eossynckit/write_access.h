// Sends any message to the console. THIS CAN CHANGE A SHOW AND WHAT IS ON STAGE.
//
// For a library that builds its own kind of writing on a Session. An app that types commands, sets labels or saves should
// use Commander instead, which checks the answers and reports each write for a journal. Nothing here does either.
//
// It is a separate library (EosSyncKit::write_access), so an app that only reads can't do this by accident.
#pragma once
#include "session.h"

#include <vector>

namespace eossynckit {

// Must not outlive its Session. Use it from the same thread.
class WriteAccess
{
public:
  explicit WriteAccess(Session& s) : m_S(s) {}

  // Sends messages in this order, after anything still queued, and keeps to SessionOptions::maxPerSecond. True only means
  // that they were taken: Eos may not have done what they ask. False: there is no connection. If it broke during sending,
  // some may have gone out.
  bool send(const Message& m) { return send(std::vector<Message>{m}); }
  bool send(const std::vector<Message>& messages);

private:
  Session& m_S;
};

inline WriteAccess writeAccess(Session& s) { return WriteAccess(s); }

}  // namespace eossynckit
