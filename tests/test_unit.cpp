#include "check.h"
#include "pacer.h"
#include "packet_check.h"
#include "packet_joiner.h"
#include "show_tracker.h"

#include <eossynckit/changes.h>
#include <eossynckit/commander.h>
#include <eossynckit/console_event.h>
#include <eossynckit/features.h>
#include <eossynckit/number.h>

#include <OSCParser.h>

#include <cstring>
#include <memory>
#include <random>

using namespace eossynckit;

// A console that answers in order, `perSecond` requests a second, `lag` ms late. Returns how many wait once it has settled.
static double settles(Pacer& p, Clock::time_point& t, double perSecond, int lag, double* served = nullptr)
{
  double waiting = 0, sum = 0, done = 0;
  Clock::time_point pong{};
  bool out = false;
  p.answered(t);
  for (int ms = 0; ms < 20000; ms++, t += std::chrono::milliseconds(1))
  {
    if (const int w = p.window(t, 100); waiting < w)
      waiting = w, p.sent(t);
    if (!out && p.pingDue(t, 4000))
      p.pinged(t), out = true, pong = t + std::chrono::milliseconds(lag + int(1000 * waiting / perSecond));
    if (out && t >= pong)
      p.answered(t), out = false;
    const double n = std::min(waiting, perSecond / 1000);
    waiting -= n;
    if (ms >= 10000)
      sum += waiting, done += n;
  }
  if (served)
    *served = done / 10;
  return sum / 10000;
}

static void pacing()
{
  Clock::time_point t = Clock::now();
  Pacer p(0, true);
  p.pinged(t), t += std::chrono::milliseconds(18), p.answered(t);
  CHECK(p.load(t) == Load::Normal && p.window(t, 100) >= 10 && p.window(t, 1) == 1);
  double served = 0;
  const double cues = settles(p, t, 117, 18, &served);
  CHECK(cues > 3 && cues < 20 && served > 110);  // as measured with Nomad: full speed, short line
  const double events = settles(p, t, 470, 18, &served);
  CHECK(events > cues && events < 70 && served > 440);
  const double slow = settles(p, t, 10, 300);
  CHECK(slow < 2 && p.load(t) != Load::Normal);
  settles(p, t, 470, 18, &served);
  CHECK(served > 440 && p.load(t) == Load::Normal);  // recovers
  p.pinged(t);
  t += std::chrono::seconds(2);
  CHECK(p.load(t) == Load::Overloaded && p.window(t, 100) == 0 && !p.pingDue(t, 4000));
  t += std::chrono::seconds(4);
  CHECK(p.pingDue(t, 4000));  // a lost reply is given up
  p.pinged(t);
  CHECK(p.window(t, 100) == 1);

  Pacer limit(10, false);
  int sent = 0;
  for (int ms = 0; ms < 1000; ms++, t += std::chrono::milliseconds(1))
    if (limit.maySend(t))
      limit.sent(t), ++sent;
  CHECK(sent >= 9 && sent <= 11 && limit.window(t, 100) == 100);
}

// Parses a copy with nothing after it, so that AddressSanitizer sees any read past its end.
static void parseAll(const std::string& packet)
{
  std::unique_ptr<char[]> exact(new char[packet.size()]);
  std::memcpy(exact.get(), packet.data(), packet.size());
  size_t count = 0xffffffff;
  std::unique_ptr<OSCArgument[]> args(OSCArgument::GetArgs(exact.get(), packet.size(), count));
  std::string s;
  double d = 0;
  for (size_t i = 0; args && i < count; i++)
    args[i].GetString(s), args[i].GetDouble(d);
  OSCPacketWriter w("/copy");
  w.AddOSCArgList(args.get(), args ? count : 0);
  size_t size = 0;
  std::unique_ptr<char[]> made(w.Create(size));
}

static void damaged()
{
  const std::string start("/a\0\0,bf\0", 8), one("\x3f\x80\0\0", 4);
  auto blob = [&](std::string length, const std::string& rest) { return start + length + rest; };
  const std::string good = blob(std::string("\0\0\0\3", 4), std::string("abc\0", 4) + one);
  const auto m = Message::decode(good);
  CHECK(m && m->args.size() == 2 && m->args[1].number() == 1.0);
  CHECK(Message::decode(blob(std::string("\0\0\0\0", 4), one))->args.size() == 2);                // empty
  CHECK(!Message::decode(blob("\xff\xff\xff\xff", "abcd" + one)));                                 // a negative length
  CHECK(!Message::decode(blob("\x7f\xff\xff\xff", "abcd" + one)));
  CHECK(!Message::decode(blob(std::string("\0\0\0\x9", 4), "abcd" + one)));                        // one more than there is
  CHECK(!Message::decode(blob(std::string("\0\0\0\3", 4), "abc")));                               // no room for its padding
  CHECK(!isSafeToParse(std::string("/a\0\0,s\0\0abcd", 12)));                                      // text without an end
  CHECK(isSafeToParse(std::string("/a\0\0,s\0\0abc\0", 12)) && isSafeToParse(std::string("/a\0\0,ii\0\0\0\0\1", 12)));

  std::mt19937 random(1);
  const std::string whole = std::string("/eos/out/get/cue/1/2/0/list/0/9\0,sibfhdTb\0\0\0", 44) + std::string("abc\0\0\0\0\4\0\0\0\3xyz\0", 16) + std::string(20, '\1') + std::string("\0\0\0\2hi\0\0", 8);
  CHECK(isSafeToParse(whole) && Message::decode(whole)->args.size() == 8);
  int parsed = 0, refused = 0;
  for (int i = 0; i < 200000; i++)
  {
    std::string p = whole;
    for (int k = 0; k < 3; k++)
      p[32 + random() % (p.size() - 32)] = static_cast<char>(random());
    if (i % 2)
      p.resize(1 + random() % p.size());
    Message::decode(p);
    isSafeToParse(p) ? (++parsed, parseAll(p)) : void(++refused);
  }
  CHECK(parsed > 10000 && refused > 10000);
}

static void showNames()
{
  CHECK(stripSaveTime("Main 2026-12-21 22-00-00") == "Main");
  CHECK(stripSaveTime("Tour 2026 - Week 2 2026-12-21 22-00-00") == "Tour 2026 - Week 2");
  CHECK(stripSaveTime("Gala 2026-12-31 2026-12-21 22-00-00") == "Gala 2026-12-31");
  CHECK(stripSaveTime("Main 2026-12-21 22-00-00 2026-12-22 09-30-00") == "Main 2026-12-21 22-00-00");  // once
  CHECK(stripSaveTime("F\xc3\xaate 2026-12-21 23-59-59") == "F\xc3\xaate");
  for (const char* whole : {"", "Main", "Tour 2026", "Gala 2026-12-31", "Gala 2026-12-31 20-00", "Main 2026-12-21 22:00:00", "Main 2026-12-21  22-00-00", "Main2026-12-21 22-00-00",
                            "Main 26-12-21 22-00-00", "Main 2026-13-21 22-00-00", "Main 2026-00-21 22-00-00", "Main 2026-12-32 22-00-00", "Main 2026-12-21 24-00-00", "Main 2026-12-21 22-60-00",
                            "Main 2026-12-21 22-00-00 b", "Main 2026-12-21 22-00-00.esf3d", " 2026-12-21 22-00-00", "2026-12-21 22-00-00"})
    CHECK(stripSaveTime(whole) == whole);
}

static void byVersion()
{
  using namespace features;
  const auto is = [](Feature f, Support wanted, std::initializer_list<const char*> versions) {
    for (const char* v : versions)
      if (supports(f, v) != wanted)
        return std::printf("%s\n", v), false;
    return true;
  };
  CHECK(is(Feature::ManyRequests, Support::Yes, {"3.3.10", "3.3.10.28", "3.3.11.29", "3.4.0.1", "4.0"}));
  CHECK(is(Feature::ManyRequests, Support::Unknown, {"3.2.1", "3.3.5.1", "3.3.9.1"}));
  CHECK(is(Feature::ShowPath, Support::Yes, {"3.3.5", "3.3.9.1", "3.3.11.29"}) && is(Feature::ShowPath, Support::Unknown, {"2.9.1", "3.2.1", "3.3.4.9"}));
  CHECK(is(Feature::Events, Support::Yes, {"3.3.10.28", "3.3.11.29"}) && is(Feature::Events, Support::No, {"3.2.1", "3.3.5.1", "3.3.9.1"}));
  CHECK(is(Feature::EventDetails, Support::Yes, {"3.3.11.29", "3.4"}) && is(Feature::EventDetails, Support::No, {"3.3.5.1", "3.3.10.28"}));
  // The table agrees with itself: every version it names gives what was seen there.
  for (size_t i = 0; i < all().size(); i++)
  {
    const Fact& f = all()[i];
    CHECK(f.feature == static_cast<Feature>(i) && !f.works.empty() && *f.source);
    CHECK(is(f.feature, Support::Unknown, {"", "x", "0", ".3", "-1"}));
    for (const char* v : f.works)
      CHECK(supports(f.feature, v) == Support::Yes);
    for (const char* v : f.missing)
      CHECK(supports(f.feature, v) == Support::No);
  }
  CHECK(all().size() == static_cast<size_t>(Feature::EventDetails) + 1);
}

// In the order and form that Eos 3.3.11 sends them.
static void whichShow()
{
  using S = ShowIdentity::State;
  const std::string name = "/eos/out/show/name", event = "/eos/out/event/show/", path = "/eos/out/get/show/path";
  const std::string first = "/shows/Tour 2026 2026-12-21 22-00-00.esf3d", second = "/shows/Tour 2026 2026-12-21 22-05-00.esf3d";
  auto now = Clock::now();
  const auto later = [&] { return now += ShowTracker::kPause; };
  const auto is = [](const ShowTracker& t, S state, const std::string& n, const std::string& p) {
    return t.identity().state == state && t.identity().name == n && t.identity().path == p && t.identity().fileName == fileOf(p);
  };
  ShowTracker t;
  CHECK(is(t, S::Unknown, "", "") && !t.shouldAsk(now));
  // Connecting
  t.note(Message(name, {"Tour 2026"}));
  CHECK(is(t, S::Known, "Tour 2026", "") && t.shouldAsk(now) && !t.shouldAsk(now));
  t.note(Message(path, {first}));
  CHECK(is(t, S::Known, "Tour 2026", first) && !t.shouldAsk(later()));
  t.note(Message(name, {"Tour 2026"}));  // the same again
  CHECK(is(t, S::Known, "Tour 2026", first) && !t.shouldAsk(later()));
  // Saving. Eos still gives the old file at first
  t.note(Message(event + "saved", {"/shows/Tour 2026.esf3d"}));
  CHECK(is(t, S::Known, "Tour 2026", "") && t.shouldAsk(now));
  t.note(Message(path, {first}));
  CHECK(is(t, S::Known, "Tour 2026", "") && !t.shouldAsk(now) && t.shouldAsk(later()));
  t.note(Message(path, {second}));
  CHECK(is(t, S::Known, "Tour 2026", second) && !t.shouldAsk(later()));
  // Saving as something else, on Windows. The name can come before or after
  const std::string gala = "D:\\Shows\\Gala 2026-12-31 2026-12-21 22-10-00.esf3d";
  t.note(Message(event + "saved", {"D:\\Shows\\Gala 2026-12-31.esf3d"}));
  t.note(Message(name, {"Gala 2026-12-31"}));
  CHECK(is(t, S::Known, "Gala 2026-12-31", "") && t.shouldAsk(now));
  t.note(Message(path, {gala}));
  CHECK(is(t, S::Known, "Gala 2026-12-31", gala) && t.identity().fileName == "Gala 2026-12-31 2026-12-21 22-10-00.esf3d");
  t.note(Message(name, {"Other"}));
  t.note(Message(path, {gala}));  // too early
  CHECK(is(t, S::Known, "Other", ""));
  // Loading
  t.note(Message(event + "cleared"));
  CHECK(is(t, S::NeverSaved, "", "") && !t.shouldAsk(later()));
  t.note(Message(path, {gala}));  // asked for before
  CHECK(is(t, S::NeverSaved, "", ""));
  t.note(Message(event + "loaded", {first}));
  CHECK(is(t, S::Known, "Tour 2026", first));
  t.note(Message(name, {"Tour 2026"}));
  CHECK(is(t, S::Known, "Tour 2026", first) && !t.shouldAsk(later()));
  t.note(Message(event + "loaded"));
  CHECK(is(t, S::Unknown, "", ""));
  t.note(Message(name, {"(untitled)"}));
  CHECK(is(t, S::NeverSaved, "", "") && !t.shouldAsk(later()));
  // Eos never answers, or keeps giving the same file
  t.note(Message(event + "loaded", {first}));
  t.note(Message(event + "saved", {"/shows/Tour 2026.esf3d"}));
  int asks = 0;
  for (int i = 0; i < 50; i++)
    asks += t.shouldAsk(later());
  CHECK(asks == ShowTracker::kMostAsks && is(t, S::Known, "Tour 2026", ""));
  t.note(Message(path, {""}));
  CHECK(is(t, S::Known, "Tour 2026", ""));
  t.note(Message(path, {first}));
  CHECK(is(t, S::Known, "Tour 2026", first));
  t.reset();
  CHECK(is(t, S::Unknown, "", ""));
}

// Another host can send any number of replies that never end.
static void joinerLimits()
{
  const auto part = [](const std::string& macro, int from, int total, std::vector<Value> v) {
    return Message("/eos/out/get/macro/" + macro + "/list/" + std::to_string(from) + "/" + std::to_string(total), std::move(v)).encode();
  };
  const int max = static_cast<int>(PacketJoiner::kMaxOpen);
  {
    // One more than the limit drops the oldest, which is not the first by name
    PacketJoiner j;
    for (int i = max; i >= 0; i--)
      CHECK(!j.add(part(std::to_string(i), 0, 2, {i})));
    CHECK(!j.add(part(std::to_string(max), 1, 2, {"end"})));
    for (int i = max - 1; i >= 0; i--)
    {
      const auto whole = j.add(part(std::to_string(i), 1, 2, {"end"}));
      const auto m = whole ? Message::decode(*whole) : std::nullopt;
      CHECK(m && m->args.size() == 2 && m->args[0].integer() == i && m->text(1) == "end");
    }
  }
  {
    // Asking again for one that is open doesn't drop another
    PacketJoiner j;
    for (int i = 0; i < max; i++)
      CHECK(!j.add(part(std::to_string(i), 0, 2, {i})));
    CHECK(!j.add(part("5", 0, 2, {5})));
    CHECK(j.add(part("0", 1, 2, {"end"})) && j.add(part("5", 1, 2, {"end"})));
  }
  {
    // A part without values drops its reply, wherever it comes
    PacketJoiner j;
    CHECK(!j.add(part("1", 0, 2, {1})) && !j.add(part("1", 1, 2, {})) && !j.add(part("1", 1, 2, {2})));
    CHECK(!j.add(part("1", 0, 2, {})) && !j.add(part("1", 1, 2, {2})));
    CHECK(j.add(part("2", 0, 0, {})));  // whole, and really empty
  }
  const std::string big(500 * 1024, 'x');
  const int fit = static_cast<int>(PacketJoiner::kMaxBytes / big.size());  // this many parts, and not one more
  const auto fill = [&](PacketJoiner& j, const std::string& macro) {
    for (int i = 0; i < fit; i++)
      CHECK(!j.add(part(macro, i, fit + 1, {big})));
  };
  {
    // Too many bytes in one reply drop it and no other, and all of its bytes are free again
    PacketJoiner j;
    CHECK(!j.add(part("small", 0, 2, {1})));
    for (int round = 0; round < 2; round++)
    {
      fill(j, "big");
      CHECK(!j.add(part("big", fit, fit + 1, {big})));    // too much
      CHECK(!j.add(part("big", fit, fit + 1, {"end"})));  // so it is gone
    }
    fill(j, "big");
    const auto whole = j.add(part("big", fit, fit + 1, {"end"}));
    const auto m = whole ? Message::decode(*whole) : std::nullopt;
    CHECK(m && m->args.size() == static_cast<size_t>(fit) + 1 && m->text(0) == big && m->text(static_cast<size_t>(fit)) == "end");
    fill(j, "big");  // a finished reply frees its bytes too
    CHECK(j.add(part("small", 1, 2, {2})));
  }
  {
    // A new reply that needs the room drops the oldest
    PacketJoiner j;
    fill(j, "old");
    CHECK(!j.add(part("new", 0, 2, {big})));
    CHECK(!j.add(part("old", fit, fit + 1, {"end"})));
    CHECK(j.add(part("new", 1, 2, {"end"})));
  }
  {
    // clear() forgets the replies and their bytes
    PacketJoiner j;
    CHECK(!j.add(part("small", 0, 2, {1})));
    fill(j, "big");
    j.clear();
    CHECK(!j.add(part("small", 1, 2, {2})));
    CHECK(!j.add(part("small", 0, 2, {1})));
    fill(j, "big");  // would drop the older one if the bytes still counted
    CHECK(j.add(part("small", 1, 2, {2})));
  }
}

int main()
{
  damaged();
  joinerLimits();
  pacing();
  // Numbers
  CHECK(Number::parse("12.5")->thousandths == 12500);
  CHECK(Number::parse(".05")->str() == "0.05");
  CHECK(Number::parse("12.500")->str() == "12.5");
  CHECK(Number::parse("-0.5")->str() == "-0.5");
  CHECK(Number::parse("7")->str() == "7");
  for (const char* bad : {"", ".", "-", "1.2.3", "1a", "1.2345", "99999999999999999999"})
    CHECK(!Number::parse(bad));
  CHECK(*Number::parse("1.9") < *Number::parse("1.95"));

  // Messages keep their values and types
  const Message m("/eos/test", {1, 5.1, "text", true, false, Value(), int64_t(1) << 40});
  const auto back = Message::decode(m.encode());
  CHECK(back && back->path == m.path && back->args.size() == 7);
  CHECK(back->args[0].integer() == 1 && back->text(1) == "5.1" && back->text(2) == "text");
  CHECK(back->args[3].truthy() && !back->args[4].truthy() && back->text(5).empty());
  CHECK(back->args[6].integer() == int64_t(1) << 40);
  CHECK(Message::decode(Message("/eos/none").encode())->args.empty());
  CHECK(!Message::decode("") && !Message::decode("junk") && !Message::decode("/no-end"));
  CHECK(Value("12").integer() == 12 && !Value("12a").integer() && !Value("").number());

  // Only requests for data are safe
  for (const char* ok : {"/eos/ping", "/eos/subscribe", "/eos/get/version", "/eos/get/cue/1/5.5"})
    CHECK(isReadRequest(ok));
  for (const char* bad : {"/eos/newcmd", "/eos/user/1/newcmd", "/eos/cue/1/5/fire", "/eos/get/", "/eos/set/cue/1/1/label", "/eos/get/x y", "", "/eos/key/go_0"})
    CHECK(!isReadRequest(bad));

  // Split replies
  PacketJoiner j;
  const Message a("/eos/out/get/macro/7/list/0/5", {0, "uid", "label"}), b("/eos/out/get/macro/7/list/3/5", {1.5, true});
  CHECK(!j.add(a.encode()));
  CHECK(!j.add(Message("/eos/out/get/macro/8/list/3/5", {"x", "y"}).encode()));  // no beginning
  const auto whole = j.add(b.encode());
  const auto joined = whole ? Message::decode(*whole) : std::nullopt;
  CHECK(joined && joined->path == "/eos/out/get/macro/7/list/0/5" && joined->args.size() == 5);
  CHECK(joined && joined->args.size() == 5 && joined->text(3) == "1.5" && joined->args[4].truthy());
  CHECK(!j.add(a.encode()) && !j.add(Message("/eos/out/get/macro/7/list/4/5", {"gap"}).encode()) && !j.add(b.encode()));
  CHECK(j.add(Message("/eos/out/notify/cue/1/list/2/4", {"x"}).encode()));  // not a reply

  // Changes
  auto c = parseChange(Message("/eos/out/notify/cue/1/list/0/4", {12, 5, "7-9", 2.5}));
  CHECK(c && c->type == EosTarget::EOS_TARGET_CUE && c->list == 1 && c->ranges.size() == 3);
  CHECK(c && c->ranges.size() == 3 && c->ranges[1].first.str() == "7" && c->ranges[1].last.str() == "9" && c->ranges[2].first.str() == "2.5");
  c = parseChange(Message("/eos/out/notify/cuelist/list/0/1", {12}));
  CHECK(c && c->type == EosTarget::EOS_TARGET_CUELIST && c->ranges.empty());
  c = parseChange(Message("/eos/out/notify/macro/list/2/3", {9}));
  CHECK(c && c->ranges.size() == 1);
  CHECK(!parseChange(Message("/eos/out/notify/cue")) && !parseChange(Message("/eos/out/event/show/loaded")));

  // Events. Each goes through bytes, as it would from Eos
  using Type = ConsoleEvent::Type;
  const auto event = [](const std::string& path, std::vector<Value> args = {}) {
    const auto m = Message::decode(Message("/eos/out/event" + path, std::move(args)).encode());
    return m ? parseEvent(*m) : std::nullopt;
  };
  auto e = event("/cue/2/10.5/fire", {"Sunrise"});
  CHECK(e && e->type == Type::CueFired && e->list == 2 && e->number.str() == "10.5" && e->label == "Sunrise");
  e = event("/cue/1/0/fire", {""});  // the top of the list
  CHECK(e && e->type == Type::CueFired && e->list == 1 && e->number == Number() && e->label.empty());
  e = event("/cue/1/5/fire");
  CHECK(e && e->type == Type::CueFired && e->label.empty());
  e = event("/cue/3/0/stop", {""});
  CHECK(e && e->type == Type::CueStopped && e->list == 3 && e->number == Number());
  e = event("/cue/3/0/resume", {""});
  CHECK(e && e->type == Type::CueResumed && e->list == 3 && e->number == Number());
  e = event("/macro/12");
  CHECK(e && e->type == Type::MacroFired && e->number.str() == "12");
  e = event("/sub/4", {1});
  CHECK(e && e->type == Type::SubBump && e->number.str() == "4" && e->on);
  e = event("/sub/4", {0});
  CHECK(e && e->type == Type::SubBump && !e->on);
  for (const int value : {0, 1})
  {
    e = event("/relay/7/2", {value});
    CHECK(e && e->type == Type::Relay && e->number.str() == "7" && e->group == 2 && e->relayValue == value);
  }
  e = event("/show/loaded", {"/shows/Example.esf3d"});
  CHECK(e && e->type == Type::ShowLoaded && e->file == "/shows/Example.esf3d");
  e = event("/show/loaded");
  CHECK(e && e->type == Type::ShowLoaded && e->file.empty());
  e = event("/show/saved", {"C:\\shows\\Example.esf3d"});
  CHECK(e && e->type == Type::ShowSaved && e->file == "C:\\shows\\Example.esf3d");
  e = event("/show/cleared");
  CHECK(e && e->type == Type::ShowCleared);
  e = event("/state", {1});
  CHECK(e && e->type == Type::LiveOrBlind && e->live);
  e = event("/state", {0});
  CHECK(e && e->type == Type::LiveOrBlind && !e->live);

  // Damaged, or not one of these
  for (const char* bad : {"", "/", "/cue", "/cue/1/5", "/cue/1/fire", "/cue/x/5/fire", "/cue/0/5/fire", "/cue/-1/5/fire", "/cue/1.5/5/fire", "/cue/1/x/fire", "/cue/1/-5/fire",
                          "/cue/1/5/fired", "/cue/1/5/1/fire", "/cue/99999999999/5/fire", "/cue/1/9999999999999/fire", "/macro", "/macro/x", "/macro/-1", "/macro/1/2", "/sub", "/sub/x",
                          "/sub/1/2", "/relay/1", "/relay/x/1", "/relay/1/x", "/relay/1/1.5", "/relay/1/2/3", "/show", "/show/other", "/show/saved/1", "/state/1", "/locked", "/other"})
    CHECK(!event(bad, {1}));
  for (const char* path : {"/sub/1", "/relay/1/1", "/state"})
  {
    CHECK(!event(path));
    for (const Value& v : {Value(), Value(2), Value(-1), Value(0.5), Value("text"), Value("")})
      CHECK(!event(path, {v}));
  }
  for (const char* other : {"", "/eos/out", "/eos/event/macro/1", "/eos/out/get/event/1/2", "/eos/out/notify/macro/list/0/2"})
    CHECK(!parseEvent(Message(other, {1})));

  showNames();
  whichShow();
  byVersion();

  CHECK(isAtLeast("3.3.10.28", "3.3.10") && isAtLeast("4.0", "3.3.10") && isAtLeast("3.3.10", "3.3.10"));
  CHECK(!isAtLeast("3.3.9.1", "3.3.10") && !isAtLeast("", "3.3.10"));
  CHECK(spaceSlashes("Cue 1/5 Move_To Cue 2 / 7") == "Cue 1 / 5 Move_To Cue 2 / 7");
  return finish("unit");
}
