#include "check.h"
#include "pacer.h"
#include "packet_joiner.h"

#include <eossynckit/changes.h>
#include <eossynckit/commander.h>
#include <eossynckit/discovery.h>
#include <eossynckit/number.h>

using namespace eossynckit;

static void u16(std::string& s, size_t v) { s += char(v >> 8), s += char(v & 255); }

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

int main()
{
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

  CHECK(isAtLeast("3.3.10.28", "3.3.10") && isAtLeast("4.0", "3.3.10") && isAtLeast("3.3.10", "3.3.10"));
  CHECK(!isAtLeast("3.3.9.1", "3.3.10") && !isAtLeast("", "3.3.10"));
  CHECK(spaceSlashes("Cue 1/5 Move_To Cue 2 / 7") == "Cue 1 / 5 Move_To Cue 2 / 7");

  // Console search: a made-up console and its show
  const std::string dmp = "(csl-esta.dmp=esta.sdt/192.0.2.10:5568;esta.dmp)";
  const auto found = consolesFrom({"(acn-fctn=ETC - Ion Console),(acn-uacn=Desk),(version=3.3.11)," + dmp,
                                   "(acn-fctn=ETC - Ion Host),(acn-uacn=Desk _1 : My\\2c show_)," + dmp});
  CHECK(found.size() == 1 && found[0].name == "Desk" && found[0].model == "Ion" && found[0].ip == "192.0.2.10" && found[0].show == "My, show");
  std::string reply = std::string("\2\2\0\0\0\0\0\0\0\0", 10);
  u16(reply, 5), u16(reply, 2), reply += "en", u16(reply, 0), u16(reply, 1), reply += '\0', u16(reply, 60), u16(reply, 3), reply += "a:b", reply += '\0';
  CHECK(slpServices(reply, 5) == std::vector<std::string>{"a:b"});
  for (size_t i = 0; i < reply.size(); i++)
    slpServices(reply.substr(0, i), 5);  // cut short: must not crash
  return finish("unit");
}
