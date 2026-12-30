#include "check.h"
#include "console_match.h"

#include <eossynckit/change_tracker.h>
#include <eossynckit/commander.h>
#include <eossynckit/console_check.h>
#include <eossynckit/live_show.h>
#include <eossynckit/reader.h>
#include <eossynckit/testing/fake_console.h>
#include <eossynckit/write_access.h>

#include <stdexcept>

using namespace eossynckit;
using eossynckit::testing::FakeConsole;
using End = ReadResult::End;
constexpr auto CUE = EosTarget::EOS_TARGET_CUE;

static SessionOptions quick(FakeConsole& c)
{
  SessionOptions o;
  o.port = c.start();
  o.replyMs = 300;
  o.connectMs = 1000;
  o.retryMs = {50};
  return o;
}

static void reading()
{
  FakeConsole console;
  console.loseEvery = 40;
  console.knowsEvents = false;
  Session s(quick(console));
  CHECK(s.connect() && s.version() == "3.3.11.29");
  int last = 0;
  const auto r = Reader(s).read(CUE, 1, [&](int done, int) { last = done; });
  CHECK(r.ok() && r.rows.size() == 250 && last == 250);
  for (size_t i = 0; i < r.rows.size(); i++)
  {
    const Row& row = r.rows[i];
    CHECK(row.index == int(i) && row.number == Number::whole(int64_t(i) + 1) && row.uid() == "cue-" + std::to_string(i));
    CHECK(row.fields.size() == 31 && row.groups.size() == 3 && row.text(27) == (i % 10 ? "" : console.longText));
  }
  CHECK(console.maxWaiting > 1 && console.maxWaiting <= 100);
  CHECK(Reader(s).read(EosTarget::EOS_TARGET_EVENT, 1).end == End::NoAnswer);

  // A change during the read is noticed; one to another list doesn't matter.
  console.say(Message("/eos/out/notify/cue/2/list/0/2", {1, 5}));
  CHECK(!Reader(s).read(CUE, 1).changed);
  console.say(Message("/eos/out/notify/cue/1/list/0/2", {2, 5}));
  CHECK(Reader(s).read(CUE, 1).changed);

  // Nothing but requests for data gets out.
  const size_t before = console.received().size();
  CHECK(!s.send(Message("/eos/cue/1/1/fire")));
  CHECK(!s.send({Message("/eos/get/version"), Message("/eos/newcmd", {"Go"})}));
  s.request("/eos/get/version");
  CHECK(console.received().size() == before + 1);
  for (const auto& m : console.received())
    CHECK(isReadRequest(m.path));
}

static void carefulReading()
{
  FakeConsole console;
  console.cues = 8;
  console.version = "3.3.9.1";
  console.loseAlways = 3;
  Session s(quick(console));
  CHECK(s.connect());
  const auto r = Reader(s).read(CUE, 1);
  CHECK(r.end == End::Partial && r.rows.size() == 7 && r.missing == std::vector<int>{3});
  CHECK(console.maxWaiting == 1);  // one at a time before 3.3.10
}

static void lostCount()
{
  FakeConsole console;
  console.cues = 8;
  console.loseCueCounts = 1;
  Session s(quick(console));
  CHECK(s.connect());
  CHECK(Reader(s).read(CUE, 1).ok());  // asked again
  console.loseCueCounts = 1;
  CHECK(Reader(s).count(CUE, 1) == 8);
  console.loseCueCounts = 9;
  CHECK(!Reader(s).count(CUE, 1));
}

static void anotherShow()
{
  FakeConsole console;
  console.loadAt = 20;
  console.replyDelay = 2;
  Session s(quick(console));
  CHECK(s.connect() && s.showName() == "Main");
  const auto r = Reader(s).read(CUE, 1);
  CHECK(r.end == End::OtherShow && !r.ok() && r.changed && r.rows.empty() && s.showName() == "Other");
  size_t asked = 0;
  for (const auto& m : console.received())
    asked += m.path.find("/index/") != std::string::npos;
  CHECK(asked < 250);  // it stopped early
  // Nothing about the old show is still on its way.
  int late = 0;
  const int id = s.addHandler([&](const Message& m) { late += m.path.rfind("/eos/out/get/", 0) == 0; });
  for (const auto end = Clock::now() + std::chrono::milliseconds(200); Clock::now() < end;)
    s.tick(5);
  s.removeHandler(id);
  CHECK(late == 0);
  CHECK(Reader(s).read(CUE, 1).ok());
}

static void manyLists()
{
  constexpr auto EVENT = EosTarget::EOS_TARGET_EVENT;
  FakeConsole console;
  console.loseCount = 9;
  SessionOptions o = quick(console);
  Session s(o);
  CHECK(s.connect());
  std::vector<int> lists{30, 30};  // asked for once
  for (int n = 1; n <= 60; n++)
    lists.push_back(n);
  int done = 0, total = 0;
  const auto all = Reader(s).readLists(EVENT, lists, [&](int d, int t) { done = d, total = t; });
  CHECK(all.size() == 60 && done == 630 && total == 630);
  for (const auto& [n, r] : all)
  {
    CHECK(r.ok() && r.rows.size() == size_t(n % 3 ? 0 : n));
    for (size_t i = 0; i < r.rows.size(); i++)
      CHECK(r.rows[i].uid() == "event-" + std::to_string(n) + "-" + std::to_string(i));
  }
  CHECK(console.maxWaiting > 1 && console.maxWaiting <= 100);
  CHECK(Reader(s).counts(EVENT, {3, 4}) == (std::map<int, int>{{3, 3}, {4, 0}}));
  CHECK(Reader(s).readLists(EVENT, {}).empty());

  // An Eos that doesn't answer for events must not take one time limit per list.
  FakeConsole old;
  old.knowsEvents = false;
  old.version = "3.3.5.1";
  Session t(quick(old));
  CHECK(t.connect());
  const auto began = Clock::now();
  const auto none = Reader(t).readLists(EVENT, lists);
  CHECK(none.size() == 60 && none.at(5).end == End::NoAnswer);
  CHECK(Clock::now() - began < 3 * std::chrono::milliseconds(t.options().replyMs));
}

static void throttling()
{
  FakeConsole console;
  console.cues = 20;
  SessionOptions o = quick(console);
  o.maxPerSecond = 40;
  o.replyMs = 100;  // waiting in the queue must not count as silence
  Session s(o);
  CHECK(s.connect());
  const size_t before = console.received().size();
  auto began = Clock::now();
  CHECK(Reader(s).read(CUE, 1).ok());
  CHECK(Clock::now() - began > std::chrono::milliseconds(400));
  CHECK(console.received().size() == before + 21);  // the count and 20 cues, none asked for twice
  s.setMaxPerSecond(5);
  Commander c(s);
  c.run("Cue 1 Enter");
  began = Clock::now();
  for (int i = 0; i < 3; i++)
    CHECK(c.run("Cue 1 Enter").end == CommandResult::End::Accepted);
  CHECK(Clock::now() - began > std::chrono::milliseconds(550));
  s.setMaxPerSecond(0);
  CHECK(Reader(s).read(CUE, 1).ok());
}

static void slowConsole()
{
  FakeConsole console;
  console.cues = 60;
  SessionOptions o = quick(console);
  o.replyMs = 200;
  Session s(o);
  CHECK(s.connect() && s.load() == Load::Normal);
  console.replyDelay = 25;
  const size_t before = console.received().size();
  CHECK(Reader(s).read(CUE, 1).ok());
  CHECK(s.pingMs() > s.usualPingMs());
  size_t asked = 0;
  const auto all = console.received();
  for (size_t i = before; i < all.size(); i++)
    asked += all[i].path.find("/index/") != std::string::npos;
  CHECK(asked == 60);  // slow isn't lost: nothing is asked for twice
  console.silent = true;
  for (const auto end = Clock::now() + std::chrono::milliseconds(1800); Clock::now() < end;)
  {
    s.send(Message("/eos/get/version"));
    s.tick(20);
  }
  CHECK(s.load() == Load::Overloaded && s.suggestedWindow() == 0);
}

// A pause much longer than replyMs is not a lost reply, with or without pings during the read.
static void pausingConsole()
{
  for (const bool adaptive : {true, false})
    for (const int at : {1, 20})  // the count, and a cue
    {
      FakeConsole console;
      console.cues = 60;
      SessionOptions o = quick(console);
      o.replyMs = 150;
      o.adaptive = adaptive;
      Session s(o);
      CHECK(s.connect());
      const size_t before = console.received().size();
      console.stallMs = 700;
      console.stallAt = at;
      CHECK(Reader(s).read(CUE, 1).ok());
      CHECK(console.received().size() == before + 61);
    }
}

static void tracking()
{
  FakeConsole console;
  Session s(quick(console));
  ChangeTracker t(s);
  CHECK(s.connect() && !t.take(0));
  CHECK(Reader(s).read(EosTarget::EOS_TARGET_CUELIST).ok());  // teaches it that cue list 1 uses event list 6
  auto after = [&](const Message& m) {
    console.say(m);
    for (const auto end = Clock::now() + std::chrono::milliseconds(100); Clock::now() < end;)
      s.tick(5);
    return t.take(0).value_or(Stale{});
  };
  auto x = after(Message("/eos/out/notify/event/6/list/0/2", {1, 3}));
  CHECK(x.eventLists == std::set<int>{6} && x.cueLists == std::set<int>{1} && !x.everything);
  x = after(Message("/eos/out/notify/event/7/list/0/2", {2, "1-2"}));
  CHECK(x.eventLists == std::set<int>{7} && x.cueLists.empty());
  x = after(Message("/eos/out/notify/eventlist/list/0/2", {3, "981-982"}));
  CHECK((x.eventLists == std::set<int>{981, 982}) && x.types.count(EosTarget::EOS_TARGET_EVENTLIST));
  x = after(Message("/eos/out/notify/cue/5/list/0/2", {4, 2.5}));
  CHECK(x.cueLists == std::set<int>{5} && x.eventLists.empty());
  console.say(Message("/eos/out/notify/macro/list/0/2", {5, 9}));
  for (const auto end = Clock::now() + std::chrono::milliseconds(100); Clock::now() < end;)
    s.tick(5);
  CHECK(t.pending() && !t.take(5000));  // not quiet for long enough
  CHECK(t.take(50)->types.count(EosTarget::EOS_TARGET_MACRO) && !t.pending());
  CHECK(after(Message("/eos/out/event/show/loaded")).everything);
  console.drop = true;
  for (const auto end = Clock::now() + std::chrono::seconds(4); s.connections() < 2 && Clock::now() < end;)
    s.tick(5);
  CHECK(t.pending() && t.take(0)->everything);
}

static void liveShowFollows()
{
  FakeConsole console;
  console.cues = 5;
  Session s(quick(console));
  CHECK(s.connect());
  LiveShow show(s, {EosTarget::EOS_TARGET_CUELIST, EosTarget::EOS_TARGET_CUE});
  auto settle = [&] {
    for (const auto end = Clock::now() + std::chrono::seconds(8); !show.synchronized() && Clock::now() < end;)
      s.tick(2), show.tick();
    return show.synchronized();
  };
  auto timecode = [&] {
    const auto& cue = show.data().GetTargetList(CUE, 1)->GetTargets().begin()->second.list.at(0);
    return cue->GetPropGroups().at("").props.at(25).value;
  };
  CHECK(settle() && timecode() == "01:00:00:00");
  // Eos names only the event, though the cue's timecode changed with it.
  console.timecode = 2;
  console.say(Message("/eos/out/notify/event/6/list/0/2", {1, 1}));
  for (const auto end = Clock::now() + std::chrono::milliseconds(150); Clock::now() < end;)
    s.tick(2), show.tick();
  CHECK(!show.synchronized());
  CHECK(settle() && timecode() == "02:00:00:00");
}

static void connecting()
{
  FakeConsole console;
  Session s(quick(console));
  std::vector<State> states;
  s.onState([&](State x) { states.push_back(x); });
  CHECK(s.connect());
  console.drop = true;
  for (const auto end = Clock::now() + std::chrono::seconds(4); s.connections() < 2 && Clock::now() < end;)
    s.tick(5);
  CHECK(s.connected() && s.connections() == 2 && (states == std::vector<State>{State::Connected, State::Lost, State::Connected}));
  CHECK(Reader(s).count(CUE, 1) == 250);
  s.close();
  CHECK(s.state() == State::Closed && !s.send(Message("/eos/get/version")));
}

// Calls tick(0) until `done`, and counts those that took too long. A busy computer can cause one or two by itself.
template <class F>
static bool tickUntil(Session& s, F done, int timeoutMs = 5000)
{
  int slow = 0;
  double slowest = 0;
  bool ok = done();
  for (const auto end = Clock::now() + std::chrono::milliseconds(timeoutMs); !ok && Clock::now() < end; ok = done())
  {
    const auto began = Clock::now();
    s.tick(0);
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - began).count();
    slow += ms > 20, slowest = std::max(slowest, ms);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  std::printf("  slowest tick(0): %.1f ms\n", slowest);
  CHECK(slow <= 2 && slowest < 250);
  return ok;
}

static void connectingWithoutWaiting()
{
  using States = std::vector<State>;
  FakeConsole console;
  SessionOptions o = quick(console);
  o.waitWhenReconnecting = false;
  States states;
  {
    Session s(o);
    s.onState([&](State x) { states.push_back(x); });
    s.beginConnect();
    s.beginConnect();  // does nothing
    CHECK(s.state() == State::Connecting && !s.connected() && !s.send(Message("/eos/get/version")));
    CHECK(tickUntil(s, [&] { return s.connected(); }) && s.version() == "3.3.11.29" && s.showName() == "Main" && s.connections() == 1);
    CHECK(Reader(s).read(CUE, 1).ok());
    // Eos goes away and stays silent for a few attempts, then comes back.
    console.silent = true;
    console.drop = true;
    int lost = 0;
    s.onState([&](State x) { states.push_back(x), lost += x == State::Lost; });
    CHECK(tickUntil(s, [&] { return lost == 3; }) && s.connectError() == ConnectError::NotEos);
    console.silent = false;
    CHECK(tickUntil(s, [&] { return s.connected(); }) && s.connections() == 2);
    CHECK((states == States{State::Connecting, State::Connected, State::Lost, State::Connecting, State::Lost, State::Connecting, State::Lost, State::Connecting, State::Connected}));
  }

  // connect() finishes what beginConnect() began.
  Session both(o);
  both.beginConnect();
  CHECK(both.connect() && both.connections() == 1);
  both.close();
  // Closing in the middle, also from a callback.
  both.beginConnect();
  both.close();
  CHECK(both.state() == State::Closed);
  both.addHandler([&](const Message&) { both.close(); });
  both.beginConnect();
  CHECK(tickUntil(both, [&] { return both.state() == State::Closed; }));
  { Session gone(o); gone.beginConnect(); }  // destroyed while its thread is at work

  // Failing. The first attempt isn't repeated, as with connect(). 192.0.2.1 is reserved for documentation: nobody has it.
  o.connectMs = 400;
  auto fails = [&](const std::string& host, unsigned short port) {
    SessionOptions f = o;
    f.host = host, f.port = port;
    Session s(f);
    s.beginConnect();
    CHECK(tickUntil(s, [&] { return s.state() != State::Connecting; }) && s.state() == State::Closed && !s.lastError().empty());
    return s.connectError();
  };
  CHECK(fails("192.0.2.1", 3037) == ConnectError::NoAnswer);
  CHECK(fails("127.0.0.1", 1) == ConnectError::NoAnswer);
  CHECK(fails("eossynckit-test.invalid", 3037) == ConnectError::UnknownHost);
  FakeConsole notEos;
  notEos.isEos = false;
  CHECK(fails("127.0.0.1", notEos.start()) == ConnectError::NotEos);
}

static void deadConnection()
{
  FakeConsole console;
  SessionOptions o = quick(console);
  o.pingMs = 100, o.deadMs = 400, o.retryMs = {};
  Session s(o);
  CHECK(s.connect());
  for (const auto end = Clock::now() + std::chrono::milliseconds(700); Clock::now() < end;)
    s.tick(5);
  CHECK(s.connected());  // idle, but it answers pings
  console.silent = true;
  for (const auto end = Clock::now() + std::chrono::seconds(2); s.connected() && Clock::now() < end;)
    s.tick(5);
  CHECK(s.state() == State::Lost && s.lastError() == "Eos stopped answering.");
}

static void refusing()
{
  FakeConsole notEos;
  notEos.isEos = false;
  SessionOptions o = quick(notEos);
  o.connectMs = 300;
  Session a(o);
  CHECK(!a.connect() && a.lastError().find("isn't Eos") != std::string::npos);
  CHECK(a.connectError() == ConnectError::NotEos);
  o.port = 1;
  Session b(o);
  CHECK(!b.connect() && b.state() == State::Closed);
}

static void damagedMessages()
{
  FakeConsole console;
  Session s(quick(console));
  int warnings = 0, late = 0;
  s.onLog([&](LogLevel l, const std::string& text) { warnings += l == LogLevel::Warning && text == "Ignored a damaged message."; });
  s.addHandler([&](const Message& m) { late += m.path == "/eos/out/event/late"; });
  CHECK(s.connect());
  LiveShow live(s, {EosTarget::EOS_TARGET_MACRO});  // gives packets to EosSyncLib itself
  // A blob that says it is far longer than the packet, then a number after it.
  for (const std::string& path : {std::string("/eos/out/get/macro/7/list/0/4\0\0\0", 32), std::string("/eos/out/event\0\0", 16)})
    console.sayRaw(path + std::string(",bf\0\x10\0\0\0abcd\1\1\1\1", 16));
  console.say(Message("/eos/out/event/late"));
  for (const auto end = Clock::now() + std::chrono::seconds(3); !(late && live.synchronized()) && Clock::now() < end;)
    s.tick(5), live.tick();
  CHECK(warnings == 2 && late == 1 && live.synchronized() && s.connected());
}

static void oldFraming()
{
  FakeConsole console;
  console.framing = OSCStream::FRAME_MODE_1_0;
  SessionOptions o = quick(console);
  o.framing = Framing::PacketLength;
  o.host = "localhost";
  Session s(o);
  CHECK(s.connect() && Reader(s).read(CUE, 1).ok());
}

static void commands()
{
  FakeConsole console;
  Session s(quick(console));
  CHECK(s.connect());
  Commander c(s);
  using E = CommandResult::End;
  auto r = c.run("Cue 1/5 Label %1 Enter", {"A/B \"quoted\""});
  CHECK(r.end == E::Accepted && r.shown == "LIVE: done #");
  auto sent = console.received().back();
  CHECK(sent.path == "/eos/user/90/newcmd" && sent.text(0) == "Cue 1 / 5 Label %1 Enter" && sent.text(1) == "A/B \"quoted\"");
  CHECK(c.run("Bad Enter").end == E::Rejected);
  s.request("/eos/get/version");
  const auto all = console.received();
  CHECK(all.size() > 1 && all[all.size() - 2].path == "/eos/user/90/newcmd" && all[all.size() - 2].text(0).empty());  // emptied
  console.silent = true;
  CHECK(c.run("Cue 1 Enter", {}, 200).end == E::NoAnswer);
  s.close();
  CHECK(c.run("Cue 1 Enter").end == E::NotSent);
  bool threw = false;
  try { Commander operatorUser(s, 1); } catch (const std::invalid_argument&) { threw = true; }
  CHECK(threw);
}

static void journalAndLabels()
{
  FakeConsole console;
  Session s(quick(console));
  CHECK(s.connect());
  Commander c(s);
  std::vector<std::pair<Write::Stage, std::string>> seen;
  size_t sentBefore = 0;
  c.onWrite([&](const Write& w) {
    if (w.stage == Write::Stage::Sending)
      sentBefore = console.received().size();
    seen.push_back({w.stage, w.text});
  });
  using S = Write::Stage;
  const size_t start = console.received().size();
  c.run("Cue 1/5 Enter");
  CHECK(sentBefore == start);  // told before it went out
  c.run("Bad Enter");
  CHECK(c.setCueLabel(1, *Number::parse("5.5"), "A/B") && c.setCueListLabel(1, "Songs"));
  s.request("/eos/get/version");
  CHECK((seen == decltype(seen){{S::Sending, "Cue 1 / 5 Enter"}, {S::Accepted, "Cue 1 / 5 Enter"}, {S::Sending, "Bad Enter"}, {S::Rejected, "Bad Enter"},
                                {S::Sending, "/eos/set/cue/1/5.5/label"}, {S::Sent, "/eos/set/cue/1/5.5/label"},
                                {S::Sending, "/eos/set/cuelist/1/label"}, {S::Sent, "/eos/set/cuelist/1/label"}}));
  const auto all = console.received();
  CHECK(all.size() > 2 && all[all.size() - 3].path == "/eos/set/cue/1/5.5/label" && all[all.size() - 3].text(0) == "A/B");
  CHECK(!s.send(Message("/eos/set/cue/1/5/label", {"x"})));  // still not through a Session

  // A journal that can't be written stops the command.
  c.onWrite([](const Write&) { throw std::runtime_error("disk full"); });
  const size_t before = console.received().size();
  bool threw = false;
  try { c.run("Cue 1 Enter"); } catch (const std::runtime_error&) { threw = true; }
  s.request("/eos/get/version");
  CHECK(threw && console.received().size() == before + 1);
  c.onWrite({});

  c.setSettleMs(500);
  const auto began = Clock::now();
  CHECK(c.run("Cue 1 Enter").end == CommandResult::End::Accepted && Clock::now() - began >= std::chrono::milliseconds(500));
  s.close();
  CHECK(!c.setCueListLabel(1, "x"));
}

static size_t presses(FakeConsole& console)
{
  size_t n = 0;
  for (const auto& m : console.received())
    n += m.path.find("/key/") != std::string::npos;
  return n;
}

static void saving()
{
  using E = SaveResult::End;
  FakeConsole console;
  std::atomic<bool> cancel{false};
  SessionOptions o = quick(console);
  o.cancel = &cancel;
  Session s(o);
  CHECK(s.connect());
  Commander c(s);
  const auto r = c.save();
  CHECK(r.end == E::Saved && r.error.empty() && r.path == "/shows/Main 2026-01-01 00-00-01.esf3d" && console.saved == 1 && presses(console) == 4);
  // Eos never confirms, and the app gives up halfway. Shift is let go all the same.
  console.saves = false;
  CHECK(c.save(200).end == E::Unconfirmed);
  c.onWrite([&](const Write&) { cancel = true; });
  CHECK(c.save(200).end == E::Unconfirmed);
  cancel = false;
  CHECK(s.request("/eos/get/version") && presses(console) == 12);
  std::vector<std::string> keys;
  for (const auto& m : console.received())
    if (m.path.find("/key/") != std::string::npos)
      keys.push_back(splitPath(m.path)[4] + (m.args[0].truthy() ? " down" : " up"));
  CHECK((std::vector<std::string>(keys.end() - 4, keys.end()) == std::vector<std::string>{"shift down", "update down", "update up", "shift up"}));
  c.onWrite({});
  // A show that was never saved: no key is pressed.
  console.say(Message("/eos/out/event/show/cleared"));
  for (int i = 0; i < 100 && s.showName() != "(untitled)"; i++)
    s.tick(5);
  CHECK(c.save().end == E::NotSent && presses(console) == 12);

  FakeConsole old;
  old.tellsPath = false;
  Session t(quick(old));
  CHECK(t.connect());
  const auto q = Commander(t).save();
  CHECK(q.end == E::Saved && q.path.empty() && q.error.empty());

  const std::string was = "/a/Show 2026-12-21 22-00-00.esf3d";
  CHECK(savedFileProblem(was, "/a/Show.esf3d", "/a/Show 2026-12-21 22-32-34.esf3d").empty());
  CHECK(!savedFileProblem(was, "/a/Show.esf3d", was).empty() && !savedFileProblem(was, "/a/Show.esf3d", "/a/Other 2026-12-21 22-32-34.esf3d").empty());
}

static void whichShow()
{
  using S = ShowIdentity::State;
  const auto asked = [](FakeConsole& c) {
    int n = 0;
    for (const auto& m : c.received())
      n += m.path == "/eos/get/show/path";
    return n;
  };
  const std::string second = "/shows/Main 2026-01-01 00-00-02.esf3d";
  {
    FakeConsole console;
    console.saved = 1;
    std::atomic<int> replies{0};
    console.addAnswer([&](const Message& m) -> std::optional<std::vector<Message>> {
      if (m.path == "/eos/get/show/path" && ++replies == 2)  // the first after the save: still the old file
        return std::vector<Message>{Message("/eos/out/get/show/path", {"/shows/Main 2026-01-01 00-00-01.esf3d"})};
      return std::nullopt;
    });
    SessionOptions o = quick(console);
    o.askShowFile = true;
    Session s(o);
    const auto& show = s.showIdentity();
    CHECK(show.state == S::Unknown && s.connect());
    CHECK(tickUntil(s, [&] { return !show.path.empty(); }) && show.state == S::Known && show.name == "Main" && show.fileName == "Main 2026-01-01 00-00-01.esf3d");
    console.saved = 2;
    console.say(Message("/eos/out/event/show/saved", {"/shows/Main.esf3d"}));
    CHECK(tickUntil(s, [&] { return show.path.empty(); }) && show.name == "Main");
    CHECK(tickUntil(s, [&] { return show.path == second; }) && asked(console) == 3);
    // It is another connection, so perhaps another show.
    console.drop = true;
    CHECK(tickUntil(s, [&] { return !s.connected(); }));
    console.drop = false;
    CHECK(tickUntil(s, [&] { return s.connections() == 2 && show.path == second; }));
    console.say(Message("/eos/out/event/show/cleared"));
    CHECK(tickUntil(s, [&] { return show.state == S::NeverSaved; }) && show.name.empty() && show.path.empty() && s.showName() == "(untitled)");
  }
  // Without the option nothing is asked, and only a loaded show has a file.
  FakeConsole console;
  Session s(quick(console));
  CHECK(s.connect() && tickUntil(s, [&] { return s.showIdentity().state == S::Known; }));
  console.say(Message("/eos/out/event/show/loaded", {second}));
  CHECK(tickUntil(s, [&] { return s.showIdentity().path == second; }) && s.showIdentity().name == "Main" && asked(console) == 0);
}

static void undoAndBlind()
{
  using E = CommandResult::End;
  FakeConsole console;
  Session s(quick(console));
  CHECK(s.connect());
  Commander c(s);
  CHECK(c.undo().end == E::Accepted);
  CHECK(c.undo().end == E::Rejected);  // nothing left to undo
  CHECK(c.setBlind(true).end == E::Accepted && c.setBlind(false).end == E::Accepted);
  console.silent = true;
  const size_t before = presses(console);
  CHECK(c.undo(200).end == E::NoAnswer);
  CHECK(presses(console) == before + 2);  // Undo, but not Enter
  CHECK(c.setBlind(true, 200).end == E::NoAnswer);
}

static void writing()
{
  FakeConsole console;
  Session s(quick(console));
  CHECK(!writeAccess(s).send(Message("/eos/sub/1", {0.5f})));  // not connected
  CHECK(s.connect());
  const size_t before = console.received().size();
  CHECK(writeAccess(s).send({Message("/eos/sub/1", {0.5f}), Message("/eos/macro/2/fire")}));
  CHECK(!s.send(Message("/eos/macro/2/fire")));  // the Session itself still refuses
  CHECK(s.request("/eos/get/version"));
  const auto all = console.received();
  CHECK(all.size() == before + 3 && all[before].path == "/eos/sub/1" && all[before + 1].path == "/eos/macro/2/fire");

  // It waits its turn like everything else.
  s.setMaxPerSecond(20);
  CHECK(writeAccess(s).send(std::vector<Message>(5, Message("/eos/macro/2/fire"))) && s.queued() > 0);
}

static void taughtConsole()
{
  FakeConsole console;
  std::atomic<int> fired{0};
  console.addAnswer([&](const Message& m) -> std::optional<std::vector<Message>> {
    if (m.path == "/eos/get/sub/count")
      return {{Message("/eos/out/get/sub/count", {1})}};
    if (m.path == "/eos/get/sub/index/0")
      return eossynckit::testing::listReply("/eos/out/get/sub/3", {0, "sub-3", "Front", "", "", ""}, 4);
    if (m.path == "/eos/macro/2/fire")
    {
      ++fired;
      console.say(Message("/eos/out/event/macro/2"));
      return std::vector<Message>{};
    }
    return std::nullopt;
  });
  // The one added last is asked first.
  console.addAnswer([](const Message& m) -> std::optional<std::vector<Message>> {
    if (m.path != "/eos/get/version")
      return std::nullopt;
    return {{Message("/eos/out/get/version", {"3.4.0.1"})}};
  });
  Session s(quick(console));
  CHECK(s.connect() && s.version() == "3.4.0.1");
  const auto subs = Reader(s).read(EosTarget::EOS_TARGET_SUB);
  CHECK(subs.ok() && subs.rows.size() == 1 && subs.rows[0].text(2) == "Front" && subs.rows[0].fields.size() == 6);
  CHECK(Reader(s).read(CUE, 1).ok());  // it still knows what it knew
  int told = 0;
  s.addHandler([&](const Message& m) { told += m.path == "/eos/out/event/macro/2"; });
  CHECK(writeAccess(s).send(Message("/eos/macro/2/fire")));
  for (const auto end = Clock::now() + std::chrono::seconds(2); !told && Clock::now() < end;)
    s.tick(5);
  CHECK(told == 1 && fired == 1);
}

static FoundConsole found(const std::string& name, const std::string& version, const std::string& show, const std::vector<std::string>& ips, AddressCheck check)
{
  FoundConsole c;
  c.name = name, c.version = version, c.show = show, c.ips = c.reachable = ips, c.ip = ips.front(), c.check = check;
  return c;
}

// Which console is at an address, from what it says
static void matching()
{
  using Check = AddressCheck;
  const auto match = [](std::vector<FoundConsole> all, const std::map<std::string, Identity>& at) {
    matchConsoles(all, at);
    return all;
  };
  const std::map<std::string, Identity> at = {{"a", {"3.3.5.36", "Easter (26-12-16)"}}, {"b", {"3.3.10.28", "Other"}}, {"c", {"3.3.10.28", ""}}, {"d", {"", ""}}};
  // As on a real network: two consoles at one address, of which one is out of date
  auto r = match({found("Chapel", "3.3.5.36", "Easter [26-12-16]", {"a"}, Check::Shared), found("RPU", "3.3.5.69", "Rig", {"a"}, Check::Shared)}, at);
  CHECK(r[0].check == Check::Matches && r[1].check == Check::Differs && !isUncertain(r[0]) && isUncertain(r[1]) && r[1].ip == "a");
  // The best of several addresses
  r = match({found("X", "3.3.5.36", "Easter [26-12-16]", {"b", "d", "a"}, Check::Answers)}, at);
  CHECK(r[0].ip == "a" && r[0].check == Check::Matches);
  r = match({found("X", "3.3.10.28", "Gala", {"a", "d", "b"}, Check::Answers)}, at);
  CHECK(r[0].ip == "b" && r[0].check == Check::OtherShow && isUncertain(r[0]));
  r = match({found("X", "9", "Gala", {"a", "d"}, Check::Answers)}, at);
  CHECK(r[0].ip == "d" && r[0].check == Check::Answers);  // not known is better than wrong
  // Not enough to tell: no show, no version, or no answer in time
  for (const auto& c : {found("X", "3.3.10.28", "Gala", {"c"}, Check::Answers), found("X", "3.3.10.28", "", {"b"}, Check::Answers), found("X", "", "Gala", {"b"}, Check::Answers),
                        found("X", "3.3.10.28", "Gala", {"none"}, Check::Answers)})
    CHECK(match({c}, at)[0].check == Check::Answers && match({c, c}, at)[1].check == Check::Shared);
  // Two that say the same can't be told apart. One with another show doesn't change the one that matches
  const auto same = found("X", "3.3.5.36", "Easter [26-12-16]", {"a"}, Check::Shared), other = found("Y", "3.3.5.36", "Gala", {"a"}, Check::Shared);
  r = match({same, same}, at);
  CHECK(r[0].check == Check::Shared && r[1].check == Check::Shared);
  r = match({same, other}, at);
  CHECK(r[0].check == Check::Matches && r[1].check == Check::OtherShow);
  // A guess stays one unless it is wrong. What wasn't reached isn't asked
  auto guess = found("X", "3.3.5.36", "Easter [26-12-16]", {"x"}, Check::Sender);
  guess.ip = "a", guess.reachable.clear();
  CHECK(match({guess}, at)[0].check == Check::Sender);
  guess.version = "9";
  CHECK(match({guess}, at)[0].check == Check::Differs);
  for (const Check k : {Check::NoAnswer, Check::NotTried})
    CHECK(match({found("X", "9", "", {"a"}, k)}, at)[0].check == k && addressesToAsk(found("X", "9", "", {"a"}, k)).empty());
}

static void checkingConsoles()
{
  FakeConsole console;
  console.showName = "Easter (26-12-16)";
  const unsigned short port = console.start();
  std::vector<FoundConsole> all = {found("Chapel", "3.3.11.29", "Easter [26-12-16]", {"127.0.0.1"}, AddressCheck::Shared),
                                   found("RPU", "3.3.5.69", "Rig", {"127.0.0.1"}, AddressCheck::Shared),
                                   found("Two", "3.3.11.29", "Easter [26-12-16]", {"192.0.2.1", "127.0.0.1"}, AddressCheck::Answers)};
  checkConsoles(all, 1500, port);
  CHECK(all[1].check == AddressCheck::Differs && all[2].ip == "127.0.0.1" && all[0].check == AddressCheck::Shared && all[2].check == AddressCheck::Shared);
  all.pop_back();
  auto began = Clock::now();
  checkConsoles(all, 5000, port);
  CHECK(all[0].check == AddressCheck::Matches && Clock::now() - began < std::chrono::seconds(2) && console.connections == 2);
  for (const auto& m : console.received())
    CHECK(m.path == "/eos/get/version");  // and pings, which it leaves out

  // Many that never answer: in time, and the one that does is still asked
  std::vector<std::string> ips;
  for (int i = 1; i <= 40; i++)
    ips.push_back("192.0.2." + std::to_string(i));
  ips.push_back("127.0.0.1");
  all = {found("Last", "3.3.11.29", "Easter [26-12-16]", ips, AddressCheck::Answers)};
  began = Clock::now();
  checkConsoles(all, 3000, port);
  CHECK(all[0].ip == "127.0.0.1" && all[0].check == AddressCheck::Matches && Clock::now() - began < std::chrono::seconds(5));

  // Cancelled, nothing to ask, or not Eos: as before
  const std::atomic<bool> cancel{true};
  all = {found("X", "9", "", {"127.0.0.1"}, AddressCheck::Answers)};
  checkConsoles(all, 1000, port, &cancel);
  CHECK(all[0].check == AddressCheck::Answers);
  std::vector<FoundConsole> none;
  checkConsoles(none, 1000, port);
  FakeConsole notEos;
  notEos.isEos = false;
  checkConsoles(all, 600, notEos.start());
  CHECK(all[0].check == AddressCheck::Answers);
}

int main()
{
  reading();
  carefulReading();
  lostCount();
  anotherShow();
  manyLists();
  throttling();
  slowConsole();
  pausingConsole();
  tracking();
  liveShowFollows();
  connecting();
  connectingWithoutWaiting();
  deadConnection();
  refusing();
  damagedMessages();
  oldFraming();
  commands();
  journalAndLabels();
  saving();
  whichShow();
  undoAndBlind();
  writing();
  taughtConsole();
  matching();
  checkingConsoles();
  return finish("session");
}
