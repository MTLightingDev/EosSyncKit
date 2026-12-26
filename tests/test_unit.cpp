#include "check.h"
#include "pacer.h"
#include "packet_check.h"
#include "packet_joiner.h"

#include <eossynckit/changes.h>
#include <eossynckit/commander.h>
#include <eossynckit/discovery.h>
#include <eossynckit/number.h>

#include <OSCParser.h>

#include <cstring>
#include <memory>
#include <random>

#ifndef _WIN32
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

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

static void consoleSearch()
{
  const std::string q = slpRequest(1, 0x4553, "service:acn.esta", true);
  CHECK(q.size() == 16 + 10 + 16 + 11 && q[0] == 2 && q[1] == 1 && size_t(static_cast<unsigned char>(q[4])) == q.size() && q[5] == 0x20);
  auto reply = [](int fn, const std::string& body) {
    return std::string("\x02", 1) + char(fn) + std::string("\0\0\0\0\0\0\0\0", 8) + std::string("\x12\x34\0\x02" "en", 6) + body;
  };
  const std::string sv = reply(2, std::string("\0\0\0\x01\0\0\x0a\0\x05" "a:b/c\0", 15));
  CHECK(slpServices(sv, 0x1234) == std::vector<std::string>{"a:b/c"} && slpServices(sv, 1).empty() && slpServices(sv.substr(0, 24), 0x1234).empty());
  CHECK(slpAttributes(reply(7, std::string("\0\0\0\x05(a=b)", 9)), 0x1234) == "(a=b)" && slpAttributes(reply(7, std::string("\0\0\0\xff(a", 6)), 0x1234).empty());
  auto found = consolesFrom({"(acn-fctn=ETC - ION Console),(acn-uacn=Desk),(csl-esta.dmp=esta.sdt/10.0.0.9:5568;x),(version=3.3.10.28)",
                             "(acn-fctn=ETC - ION Host),(acn-uacn=Desk _1 : Easter\\2c 2026_),(csl-esta.dmp=esta.sdt/10.0.0.9:5568)",
                             "(acn-fctn=ETC - RFR Client),(acn-uacn=R),(csl-esta.dmp=esta.sdt/10.0.0.8:1)", "junk"});
  CHECK(found.size() == 1 && found[0].name == "Desk" && found[0].model == "ION" && found[0].ip == "10.0.0.9" && found[0].show == "Easter, 2026");
  found = consolesFrom({"(acn-fctn=ETC - EOS Console),(acn-uacn=Desk),(csl-esta.dmp=esta.sdt/10.0.0.9:1;esta.dmp/cd:A,esta.sdt/10.1.0.9:2;esta.dmp/cd:A),(version=3.3.11.29)"});
  CHECK(found.size() == 1 && found[0].ip == "10.0.0.9" && found[0].ips == std::vector<std::string>({"10.0.0.9", "10.1.0.9"}));
  // The entry with the show lists the addresses in the other order. Another console's entry at the same address isn't taken.
  found = consolesFrom({"(acn-fctn=ETC - EOS Console),(acn-uacn=Desk),(csl-esta.dmp=esta.sdt/10.0.0.9:1,esta.sdt/10.1.0.9:2)",
                        "(acn-fctn=ETC - EOS Host),(acn-uacn=Desk _1 : Easter_),(csl-esta.dmp=esta.sdt/10.1.0.9:2,esta.sdt/10.0.0.9:1)",
                        "(acn-fctn=ETC - EOS Host),(acn-uacn=RPU _1 : Other_),(csl-esta.dmp=esta.sdt/10.0.0.9:1)",
                        "(acn-fctn=ETC - EOS Host),(acn-uacn=Desk _1 : Elsewhere_),(csl-esta.dmp=esta.sdt/10.9.0.9:1)"});
  CHECK(found.size() == 1 && found[0].show == "Easter");
  CHECK(searchNote(true, true, true).empty());
  CHECK(searchNote(false, false, false).find("not connected") != std::string::npos);
  CHECK(searchNote(true, false, false).find("Could not search") == 0 && searchNote(true, true, false).find("No other computer") == 0);
#ifndef _WIN32
  // A console with two addresses, only the second of which works from here (192.0.2.1 is never in use).
  {
    const int l = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof a;
    CHECK(bind(l, reinterpret_cast<sockaddr*>(&a), size) == 0 && listen(l, 8) == 0 && getsockname(l, reinterpret_cast<sockaddr*>(&a), &size) == 0);
    CHECK(firstReachable({"192.0.2.1", "127.0.0.1"}, ntohs(a.sin_port), 1000) == "127.0.0.1");
    // Nomad after a network change: it gives only its old address, but answers from the new one.
    auto moved = consolesFrom({"(acn-fctn=ETC - ETCnomad Console),(acn-uacn=Mac),(csl-esta.dmp=esta.sdt/192.0.2.1:1)"}, {"127.0.0.1"});
    CHECK(moved.size() == 1 && moved[0].ip == "192.0.2.1" && moved[0].from == "127.0.0.1");
    CHECK(addressFor(moved.at(0), ntohs(a.sin_port), 300) == "127.0.0.1");
    moved[0].from = "192.0.2.2";
    CHECK(addressFor(moved[0], ntohs(a.sin_port), 100) == "192.0.2.1");  // neither works: the one it gave
    moved[0].from = moved[0].ip;
    CHECK(addressFor(moved[0], ntohs(a.sin_port), 100) == "192.0.2.1");
    close(l);
    CHECK(firstReachable({"127.0.0.1", "junk"}, ntohs(a.sin_port), 300).empty());
  }
#endif
}

int main()
{
  damaged();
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
  consoleSearch();
  return finish("unit");
}
