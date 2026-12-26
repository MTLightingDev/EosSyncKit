// EosSyncLib's own live copy of the show, fed by a Session.
//
// Easy to use, but EosSyncLib reads one target after another, so a large show takes minutes. After a change, the lists that
// ChangeTracker names are read again as a whole, because EosSyncLib's own copy would miss part of it. Use Reader for
// speed, or to check something. A Session can do both at once.
#pragma once
#include "session.h"

#include <EosSyncLib.h>

#include <memory>

namespace eossynckit {

class LiveShow
{
public:
  LiveShow(Session& session, const EosTarget::TYPE_LIST& types);  // must not outlive the session
  ~LiveShow();
  LiveShow(const LiveShow&) = delete;
  LiveShow& operator=(const LiveShow&) = delete;

  // Call after each Session::tick(). It starts over by itself after a lost connection.
  void tick();
  bool synchronized() const;
  int quietMs() const;  // since its last reply. Long and not synchronized: a reply was lost, so restart()
  void restart();
  const EosSyncData& data() const;
  void clearDirty();

private:
  struct Impl;
  std::unique_ptr<Impl> m;
};

}  // namespace eossynckit
