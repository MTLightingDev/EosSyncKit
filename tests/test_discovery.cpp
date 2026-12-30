// Console search. It must build and pass without EosSyncLib, also on Linux.
#ifdef _WIN32
#define _CRT_SECURE_NO_WARNINGS  // for getenv
#endif
#include "windows_version.h"

#include "check.h"
#include "address_choice.h"
#include "slp_questions.h"

#include <eossynckit/discovery.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <thread>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

using namespace eossynckit;

static void u16(std::string& s, size_t v) { s += char(v >> 8), s += char(v & 255); }

// Anything on the network can answer, with any text.
static void forgedAddresses()
{
  using Ips = std::vector<std::string>;
  const auto from = [](const Ips& ips, const std::string& source) {
    std::string dmp;
    for (const auto& ip : ips)
      dmp += (dmp.empty() ? "esta.sdt/" : ",esta.sdt/") + ip + ":5568;esta.dmp/cd:A";
    const auto found = consolesFrom({"(acn-fctn=ETC - EOS Console),(acn-uacn=Desk),(csl-esta.dmp=" + dmp + ")"}, {source});
    CHECK(found.size() <= 1 && (found.empty() || (found[0].ip == (found[0].ips.empty() ? "" : found[0].ips.front()) && found[0].from == source)));
    return found.empty() ? Ips{"not found"} : found[0].ips;
  };
  const Ips bad = {"", "junk", "10.0.0", "10.0.0.256", "010.0.0.1", "0x0a.0.0.1", "167772161", " 10.0.0.1", "10.0.0.1 ", "10.0.0.1\\00", "::1", "localhost",
                   "0.0.0.0", "0.1.2.3", "224.0.0.1", "239.255.255.253", "240.0.0.1", "255.255.255.255", "127.0.0.1", "127.9.9.9"};
  for (const auto& ip : bad)
  {
    CHECK(from({ip}, "") == Ips{"not found"});
    CHECK(from({ip, "10.0.0.5"}, "10.0.0.7") == Ips{"10.0.0.5"});
    CHECK(from({ip}, "10.0.0.7").empty());  // found, but the sender isn't an address that it gave
  }
  for (const auto& nobody : {from({"junk"}, "junk"), from({"junk"}, "224.0.0.1"), from({}, "10.0.0.7")})
    CHECK(nobody == Ips{"not found"});
  CHECK(from({"1.0.0.1", "126.1.1.1", "128.0.0.1", "169.254.1.1", "223.255.255.254"}, "") ==
        Ips({"1.0.0.1", "126.1.1.1", "128.0.0.1", "169.254.1.1", "223.255.255.254"}));
  // Loopback, only from this computer
  CHECK(from({"127.0.0.1", "10.0.0.5"}, "127.0.0.1") == Ips({"127.0.0.1", "10.0.0.5"}));
  CHECK(from({"127.0.0.1", "10.0.0.5"}, "10.0.0.7") == Ips{"10.0.0.5"});
  // About as many as fit in one answer: each once, and those worth trying first
  Ips many = bad, want;
  many.insert(many.end(), 100, "8.8.8.8");
  for (int i = 0; i < 4000; i++)
    many.push_back("10.1." + std::to_string(i / 250) + "." + std::to_string(i % 250 + 1));
  for (size_t i = 1; i <= kMaxAddresses; i++)
    want.push_back("10.1.0." + std::to_string(i));
  CHECK(from(many, "10.0.0.7") == want);
  // One on this computer's own network is kept even if it comes last. Up to the limit, the order stays
  std::string dmp;
  for (const auto& ip : many)
    dmp += "esta.sdt/" + ip + ":1,";
  const std::vector<Network> own = {{"192.168.5.1", 24}, {"10.9.9.9", 8}};
  const auto kept = consolesFrom({"(acn-fctn=ETC - EOS Console),(acn-uacn=Desk),(csl-esta.dmp=" + dmp + "esta.sdt/192.168.5.7:1)"}, {"10.0.0.7"}, {own[0]});
  CHECK(kept.size() == 1 && kept[0].ips.size() == kMaxAddresses && kept[0].ip == "192.168.5.7" && kept[0].ips[1] == "10.1.0.1");
  // The limit is 32 unless another is given
  CHECK(kMaxAddresses == 32);
  const auto keeps = [&](size_t limit) {
    const auto f = consolesFrom({"(acn-fctn=ETC - EOS Console),(acn-uacn=Desk),(csl-esta.dmp=" + dmp + ")"}, {"10.0.0.7"}, {}, limit);
    return f.size() == 1 ? f[0].ips.size() : 0;
  };
  CHECK(keeps(3) == 3 && keeps(100) == 100 && keeps(0) == 1 && keeps(1000000) == 4001);  // all of them, once each
  const auto few = consolesFrom({"(acn-fctn=ETC - EOS Console),(acn-uacn=Desk),(csl-esta.dmp=esta.sdt/172.16.0.1:1,esta.sdt/192.168.5.7:1)"}, {}, own);
  CHECK(few.size() == 1 && few[0].ip == "172.16.0.1");
  // Everyone who sent the same answer is remembered, and one of them being this computer is enough for loopback
  const std::string self = "(acn-fctn=ETC - EOS Console),(acn-uacn=Desk),(csl-esta.dmp=esta.sdt/127.0.0.1:1)";
  const auto merged = consolesFrom({self, self, self, self}, {"10.0.0.7", "127.0.0.1", "10.0.0.7", "junk"});
  CHECK(merged.size() == 1 && merged[0].ip == "127.0.0.1" && merged[0].from == "10.0.0.7" && merged[0].senders == Ips({"10.0.0.7", "127.0.0.1"}));
}

static void worthTrying()
{
  for (const char* ip : {"10.0.0.1", "10.255.255.254", "172.16.0.1", "172.31.255.254", "192.168.1.1", "100.64.0.1", "100.127.255.254", "169.254.1.1", "127.0.0.1",
                         "192.0.0.1", "192.0.0.8", "192.0.0.11", "192.0.0.255", "192.0.2.1", "192.88.99.2", "198.18.0.1", "198.19.255.254", "198.51.100.1", "203.0.113.1"})
    CHECK(isWorthTrying(ip, {}) && isWorthTrying(ip));
  for (const char* ip : {"9.255.255.255", "11.0.0.1", "172.15.255.255", "172.32.0.1", "192.167.1.1", "192.169.1.1", "100.63.255.255", "100.128.0.1", "169.253.1.1",
                         "169.255.1.1", "126.0.0.1", "128.0.0.1", "192.0.0.9", "192.0.0.10", "192.0.1.1", "192.0.3.1", "192.88.99.1", "192.88.99.3",
                         "198.17.255.255", "198.20.0.1", "198.51.99.1", "198.51.101.1", "203.0.112.1", "203.0.114.1", "192.31.196.1", "192.52.193.1", "192.175.48.1", "8.8.8.8", "0.0.0.0", "224.0.0.1", "240.0.0.1", "255.255.255.255", "", "junk", "010.0.0.1"})
    CHECK(!isWorthTrying(ip, {}));
  // A public address on a network this computer is on
  const auto isNear = [](const std::string& ip, const std::string& own, int prefix) {
    std::vector<Network> networks(2);
    networks[0].address = "10.0.0.1";
    networks[1].address = own, networks[1].prefix = prefix;
    return isWorthTrying(ip, networks);
  };
  CHECK(isNear("8.8.8.200", "8.8.8.5", 24) && !isNear("8.8.9.200", "8.8.8.5", 24));
  CHECK(isNear("8.8.8.130", "8.8.8.129", 25) && !isNear("8.8.8.127", "8.8.8.129", 25));
  CHECK(isNear("8.8.8.5", "8.8.8.5", 32) && !isNear("8.8.8.4", "8.8.8.5", 32));
  for (const int prefix : {0, -1, 33})
    CHECK(!isNear("8.8.8.8", "8.8.4.4", prefix));  // 0 would be the whole internet
  CHECK(!isNear("8.8.8.8", "junk", 24) && !isNear("224.0.0.1", "224.0.0.1", 24));

  // Which address is used when none answers. Nothing listens on port 1
  const auto use = [](const std::vector<std::string>& ips, const std::string& from) {
    return addressFor({"Desk", "EOS", ips.front(), "", "", ips, from}, 1, 50);
  };
  CHECK(use({"8.8.8.8", "127.0.0.2"}, "") == "127.0.0.2");  // a public one isn't preferred
  CHECK(use({"8.8.8.8", "127.0.0.2", "127.0.0.3"}, "") == "127.0.0.2");
  CHECK(use({"8.8.8.8"}, "127.0.0.2") == "8.8.8.8");  // the sender can be another console
  CHECK(use({"8.8.8.8", "1.1.1.1"}, "") == "8.8.8.8");  // none is worth trying: the first it gave
  CHECK(use({"127.0.0.2", "8.8.8.8"}, "") == "127.0.0.2");
  FoundConsole c{"Desk", "EOS", "127.0.0.3", "", "", {"127.0.0.2", "127.0.0.3"}, ""};
  CHECK(addressFor(c, 1, 50) == "127.0.0.3");  // one that was chosen before stays
}

// Names can hold any bytes.
static void cleaning()
{
  const std::string bad = "\xEF\xBF\xBD";
  const auto same = [](const std::string& s) { return cleanText(s) == s; };
  CHECK(same("") && same("Desk 1 ~!") && same("Caf\xC3\xA9") && same("\xE6\x97\xA5\xE6\x9C\xAC") && same("\xD7\xA9\xD7\x9C") && same("\xC2\xA0") && same(bad));
  CHECK(same("\xF0\x9F\x8E\xAD") && same("\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x8E\xA4"));  // emoji, and one made of two
  CHECK(same("\xED\x9F\xBF") && same("\xEE\x80\x80") && same("\xF4\x8F\xBF\xBF") && same("\xE0\xA0\x80") && same("\xF0\x90\x80\x80"));  // the edges
  for (int c = 0; c < 0x20; c++)
    CHECK(cleanText("a" + std::string(1, static_cast<char>(c)) + "b") == "a b");
  CHECK(cleanText("a\x7F" "b") == "a b");
  for (int c = 0x80; c < 0xA0; c++)
    CHECK(cleanText("a\xC2" + std::string(1, static_cast<char>(c)) + "b") == "a b");
  CHECK(cleanText("a\xE2\x80\xA8" "b\xE2\x80\xA9" "c") == "a b c");
  for (const char* c : {"\xD8\x9C", "\xE2\x80\x8E", "\xE2\x80\x8F", "\xE2\x80\xAA", "\xE2\x80\xAB", "\xE2\x80\xAC", "\xE2\x80\xAD", "\xE2\x80\xAE", "\xE2\x81\xA6",
                        "\xE2\x81\xA7", "\xE2\x81\xA8", "\xE2\x81\xA9", "\xEF\xBB\xBF"})
    CHECK(cleanText("a" + std::string(c) + "b") == "ab");
  CHECK(same("\xE2\x80\xA7") && same("\xE2\x80\xAF") && same("\xE2\x81\xA5") && same("\xE2\x81\xAA"));  // their neighbours stay
  // Not UTF-8: Latin-1, a lone or missing byte, needlessly long forms, surrogates, past U+10FFFF
  CHECK(cleanText("Caf\xE9") == "Caf" + bad && cleanText("Caf\xE9 1") == "Caf" + bad + " 1" && cleanText("\x80" "a") == bad + "a");
  CHECK(cleanText("a\xE2\x80") == "a" + bad && cleanText("\xE2\x80" "b") == bad + "b" && cleanText("\xF0\x9F\x8E" "b") == bad + "b");
  CHECK(cleanText("\xC0\x80") == bad + bad && cleanText("\xE0\x80\x80") == bad + bad + bad && cleanText("\xED\xA0\x80") == bad + bad + bad);
  CHECK(cleanText("\xF0\x80\x80\x80") == bad + bad + bad + bad && cleanText("\xF4\x90\x80\x80") == bad + bad + bad + bad && cleanText("\xF5\xFF") == bad + bad);

  // In what the search returns
  const auto console = [](const std::string& name, const std::string& model) {
    return "(acn-fctn=ETC - " + model + " Console),(acn-uacn=" + name + "),(csl-esta.dmp=esta.sdt/10.0.0.9:1),(version=3.3\\0a.11)";
  };
  auto found = consolesFrom({console("De\\00sk\\e2\\80\\ae \\c3\\a9", "E\\0dOS"),
                             "(acn-fctn=ETC - EOS Host),(acn-uacn=De\\00sk\\e2\\80\\ae \\c3\\a9 _1 : My\\0ashow\\ff_),(csl-esta.dmp=esta.sdt/10.0.0.9:1)"});
  CHECK(found.size() == 1 && found[0].name == "De sk \xC3\xA9" && found[0].model == "E OS" && found[0].version == "3.3 .11" && found[0].show == "My show" + bad);
  CHECK(consolesFrom({console("Desk", "EOS"), console("Desk\\e2\\80\\ae", "EOS"), console("Desk\\00x", "EOS")}).size() == 2);  // compared once clean
  // A control character doesn't become part of the separators " _" and " : "
  found = consolesFrom({console("Desk", "EOS"), "(acn-fctn=ETC - EOS Host),(acn-uacn=Desk\\0a_1 : No_),(csl-esta.dmp=esta.sdt/10.0.0.9:1)"});
  CHECK(found.size() == 1 && found[0].show.empty());
  found = consolesFrom({"(acn-fctn=ETC - Console),(acn-uacn=Desk),(csl-esta.dmp=esta.sdt/10.0.0.9:1)"});
  CHECK(found.size() == 1 && found[0].model.empty());
}

// Replies count only from the address that was asked.
static void answering()
{
  const auto reply = [](unsigned short number, const std::string& attributes) {
    std::string r = std::string("\2\7\0\0\0\0\0\0\0\0", 10);
    u16(r, number), u16(r, 2), r += "en", u16(r, 0), u16(r, attributes.size()), r += attributes;
    return r;
  };
  SlpQuestions q(0xffff);
  const auto a = q.ask("10.0.0.1", "x"), b = q.ask("10.0.0.1", "y"), c = q.ask("10.0.0.2", "x");
  CHECK(a == 0xffff && b == 0 && c == 1);
  CHECK(q.ask("10.0.0.1", "x") == a);  // no answer yet: the same question again
  CHECK(q.answer("10.0.0.9", reply(*a, "(forged)")).empty() && q.answer("10.0.0.2", reply(*a, "(forged)")).empty());
  CHECK(q.answer("10.0.0.1", reply(2, "(forged)")).empty() && q.answer("10.0.0.1", "junk").empty() && q.answer("", reply(*a, "(forged)")).empty());
  CHECK(q.answer("10.0.0.1", reply(*a, "(real)")) == "(real)");
  CHECK(q.answer("10.0.0.1", reply(*a, "(late)")).empty() && !q.ask("10.0.0.1", "x"));
  // Another address announced the same service: it can neither replace nor hide the first
  CHECK(q.answer("10.0.0.2", reply(*c, "(other)")) == "(other)");
  const auto d = q.ask("10.0.0.3", "x"), e = q.ask("10.0.0.3", "y");
  CHECK(d && e && q.answer("10.0.0.3", reply(*d, "(real)")) == "(real)" && !q.ask("10.0.0.3", "x"));
  CHECK(q.answer("10.0.0.3", reply(*e, "(real)")) == "(real)" && q.answer("10.0.0.1", reply(*b, "(y)")) == "(y)");
  // No more than the limit, but a lost question can still be asked again
  SlpQuestions full(0);
  for (size_t i = 0; i < SlpQuestions::kMax; i++)
    CHECK(full.ask("10.0.0.1", std::to_string(i)) == static_cast<unsigned short>(i));
  CHECK(!full.ask("10.0.0.1", "more") && !full.ask("10.0.0.2", "0") && full.ask("10.0.0.1", "7") == 7);
}

// Which address is used, on a made-up network
static void choosing()
{
  using Ips = std::vector<std::string>;
  using Check = AddressCheck;
  const auto console = [](const std::string& name, const Ips& ips, const Ips& senders) {
    FoundConsole c;
    c.name = name, c.ips = ips, c.senders = senders, c.ip = ips.empty() ? "" : ips.front();
    return c;
  };
  Ips tried;
  int calls = 0;
  const auto choose = [&](std::vector<FoundConsole> all, const Ips& up) {
    tried.clear(), calls = 0;
    chooseAddresses(all, {{"10.0.0.100", 24}}, [&](const Ips& ips) {
      calls++;
      Ips out;
      for (const auto& ip : ips)
      {
        tried.push_back(ip);
        if (std::find(up.begin(), up.end(), ip) != up.end())
          out.push_back(ip);
      }
      return out;
    });
    return all;
  };

  // An isolated network is normal. All that work are remembered, and a single address is tried too
  auto r = choose({console("A", {"10.5.0.1", "10.0.0.1", "10.0.0.2"}, {"10.0.0.9"}), console("B", {"10.0.0.3"}, {})}, {"10.0.0.1", "10.0.0.2", "10.0.0.3", "10.0.0.9"});
  CHECK(r[0].ip == "10.0.0.1" && r[0].check == Check::Answers && r[0].reachable == Ips({"10.0.0.1", "10.0.0.2"}) && !isUncertain(r[0]));
  CHECK(r[1].ip == "10.0.0.3" && r[1].check == Check::Answers && calls == 1 && tried == Ips({"10.5.0.1", "10.0.0.3", "10.0.0.1", "10.0.0.2"}));
  r = choose({console("A", {"10.0.0.1"}, {})}, {});
  CHECK(r[0].ip == "10.0.0.1" && r[0].check == Check::NoAnswer && r[0].reachable.empty() && isUncertain(r[0]));
  // However many are kept, the last one is tried too
  Ips fifty;
  for (int i = 1; i <= 50; i++)
    fifty.push_back("10.0.1." + std::to_string(i));
  r = choose({console("A", fifty, {})}, {"10.0.1.50"});
  CHECK(r[0].ip == "10.0.1.50" && r[0].check == Check::Answers && tried == fifty);
  // Public ones aren't tried, listed or not
  r = choose({console("A", {"8.8.8.8", "10.0.0.1"}, {}), console("B", {"8.8.8.8"}, {"9.9.9.9"})}, {"8.8.8.8", "9.9.9.9"});
  CHECK(r[0].ip == "10.0.0.1" && r[0].check == Check::NoAnswer && r[1].ip == "8.8.8.8" && r[1].check == Check::NotTried && tried == Ips{"10.0.0.1"});

  // A was replaced by B, which still tells of it: B's address is never used for A
  for (const char* old : {"10.0.0.1", "8.8.8.8"})
  {
    r = choose({console("A", {old}, {"10.0.0.2"}), console("B", {"10.0.0.2"}, {"10.0.0.2"})}, {"10.0.0.2"});
    CHECK(r[0].ip == old && r[0].check != Check::Sender && isUncertain(r[0]) && r[1].check == Check::Answers);
  }
  r = choose({console("A", {}, {"10.0.0.2"}), console("B", {"10.0.0.2"}, {"10.0.0.2"})}, {"10.0.0.2"});
  CHECK(r.size() == 1 && r[0].name == "B");  // no address at all
  // Even if B listed one that doesn't work from here
  r = choose({console("A", {"10.0.0.1"}, {"10.0.0.2"}), console("B", {"10.0.0.2", "10.5.0.2"}, {})}, {});
  CHECK(r[0].check == Check::NoAnswer && calls == 1);

  // A Nomad that changed networks, in a session with B and C. B tells of it as well
  r = choose({console("Nomad", {"10.7.0.1"}, {"10.0.0.2", "10.0.0.5"}), console("B", {"10.0.0.2"}, {"10.0.0.2", "10.0.0.5"}), console("C", {"10.0.0.3"}, {"10.0.0.5"})},
             {"10.0.0.2", "10.0.0.3", "10.0.0.5"});
  CHECK(r[0].ip == "10.0.0.5" && r[0].check == Check::Sender && isUncertain(r[0]) && r[0].ips == Ips{"10.7.0.1"} && r[0].reachable.empty() && calls == 2);
  CHECK(r[1].check == Check::Answers && r[2].check == Check::Answers);
  r = choose({console("Nomad", {}, {"10.0.0.5"})}, {"10.0.0.5"});
  CHECK(r.size() == 1 && r[0].ip == "10.0.0.5" && r[0].check == Check::Sender);
  // The sender doesn't accept a connection; or it could be either of two
  r = choose({console("Nomad", {"10.7.0.1"}, {"10.0.0.5"})}, {});
  CHECK(r[0].ip == "10.7.0.1" && r[0].check == Check::NoAnswer);
  r = choose({console("Nomad", {"10.7.0.1"}, {"10.0.0.5"}), console("Gone", {"10.7.0.2"}, {"10.0.0.5"})}, {"10.0.0.5"});
  CHECK(r[0].check == Check::NoAnswer && r[1].check == Check::NoAnswer && calls == 1);
  // This computer: loopback and its own address are the same place
  r = choose({console("A", {"10.0.0.1"}, {"127.0.0.1"}), console("Here", {"10.0.0.100"}, {"127.0.0.1"})}, {"10.0.0.100", "127.0.0.1"});
  CHECK(r[0].check == Check::NoAnswer && r[1].check == Check::Answers);
  r = choose({console("Here", {"10.7.0.1"}, {"127.0.0.1"})}, {"127.0.0.1"});
  CHECK(r[0].ip == "127.0.0.1" && r[0].check == Check::Sender);

  // An old address that is now another console's. One that only this console has is better
  r = choose({console("Old", {"10.0.0.1"}, {}), console("New", {"10.0.0.1"}, {})}, {"10.0.0.1"});
  CHECK(r.size() == 2 && r[0].check == Check::Shared && r[1].check == Check::Shared && isUncertain(r[0]) && calls == 1 && tried.size() == 1);
  r = choose({console("Old", {"10.0.0.1", "10.0.0.2"}, {}), console("New", {"10.0.0.1"}, {})}, {"10.0.0.1", "10.0.0.2"});
  CHECK(r[0].ip == "10.0.0.2" && r[0].check == Check::Answers && r[1].ip == "10.0.0.1" && r[1].check == Check::Answers);
  CHECK(choose({}, {}).empty() && calls == 0);
}

// Real connections, on this computer. 192.0.2.x is never in use.
static void reaching()
{
#ifdef _WIN32
  WSADATA wsa;
  CHECK(WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
  const auto closeIt = [](SOCKET s) { closesocket(s); };
#else
  const auto closeIt = [](int s) { close(s); };
#endif
  const auto l = socket(AF_INET, SOCK_STREAM, 0);
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  socklen_t size = sizeof a;
  CHECK(bind(l, reinterpret_cast<sockaddr*>(&a), size) == 0 && listen(l, 64) == 0 && getsockname(l, reinterpret_cast<sockaddr*>(&a), &size) == 0);
  const unsigned short port = ntohs(a.sin_port);
  using Clock = std::chrono::steady_clock;
  const auto since = [](Clock::time_point t) { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t).count(); };

  // A console with two addresses, only the second of which works from here
  CHECK(firstReachable({"192.0.2.1", "127.0.0.1"}, port, 1000) == "127.0.0.1");
  // On another port, the address in use is tried too, even if the console didn't give it. Its sender isn't
  FoundConsole c{"Desk", "EOS", "127.0.0.1", "", "", {"192.0.2.1"}, ""};
  CHECK(addressFor(c, port, 300) == "127.0.0.1");
  c = {"Desk", "EOS", "192.0.2.1", "", "", {"192.0.2.1", "192.0.2.2"}, "127.0.0.1"};
  CHECK(addressFor(c, port, 100) == "192.0.2.1");
  c.ips.push_back("127.0.0.1");
  CHECK(addressFor(c, port, 300) == "127.0.0.1");

  // As many as are kept by default get all of the time, not a share of it
  c.ips.clear();
  for (int i = 1; i < static_cast<int>(kMaxAddresses); i++)
    c.ips.push_back("192.0.2." + std::to_string(i));
  auto start = Clock::now();
  CHECK(addressFor(c, port, 400) == "192.0.2.1" && since(start) >= 390 && since(start) < 1500);
  c.ips.push_back("127.0.0.1");
  start = Clock::now();
  CHECK(addressFor(c, port, 4000) == "127.0.0.1" && since(start) < 900);  // in groups of 8 it would wait 3 seconds for the others

  // More addresses than select can take on Windows (64). The last one still gets its turn, and the time is for all of them
  std::vector<std::string> many;
  for (int i = 1; i <= 70; i++)
    many.push_back("192.0.2." + std::to_string(i));
  auto began = Clock::now();
  CHECK(firstReachable(many, port, 300).empty() && since(began) < 1500);
  many.push_back("127.0.0.1");
  CHECK(firstReachable(many, port, 1500) == "127.0.0.1");

  // A real console after a hundred false ones is still found, in time. A search finds all that work, not only the first
  std::vector<FoundConsole> consoles(101);
  for (size_t i = 0; i < consoles.size(); i++)
    consoles[i].ips = {"192.0.2." + std::to_string(i + 1), "198.51.100." + std::to_string(i + 1)};
  consoles.back().ips = {"192.0.2.1", "127.0.0.1"};
  began = Clock::now();
  chooseAddresses(consoles, {}, [&](const std::vector<std::string>& ips) { return allReachable(ips, port, 2000); });
  CHECK(consoles.back().ip == "127.0.0.1" && consoles.back().check == AddressCheck::Answers && since(began) < 3000);
  CHECK(consoles.front().ip == "192.0.2.1" && consoles.front().check == AddressCheck::NoAnswer);
  CHECK(allReachable({"127.0.0.1", "192.0.2.1", "127.0.0.1"}, port, 500).size() == 2);
  began = Clock::now();
  CHECK(allReachable({"192.0.2.1"}, port, 60000).empty() && since(began) < 2500);  // a second is enough for one group

  // Cancelled before and during
  std::atomic<bool> cancel{true};
  CHECK(firstReachable({"127.0.0.1"}, port, 1000, &cancel).empty());
  CHECK(addressFor(c, port, 1000, &cancel) == "192.0.2.1");
  cancel = false;
  CHECK(firstReachable({"127.0.0.1"}, port, 1000, &cancel) == "127.0.0.1" && addressFor(c, port, 300, &cancel) == "127.0.0.1");
  began = Clock::now();
  std::thread later([&] { std::this_thread::sleep_for(std::chrono::milliseconds(100)), cancel = true; });
  CHECK(firstReachable({"192.0.2.1", "192.0.2.2"}, port, 10000, &cancel).empty() && since(began) < 2000);
  later.join();

#ifndef _WIN32
  rlimit limit{};
  CHECK(getrlimit(RLIMIT_NOFILE, &limit) == 0);
  const rlimit before = limit;
  // Only a few descriptors left: enough for one group
  const int next = dup(l);
  close(next);
  limit.rlim_cur = static_cast<rlim_t>(next) + 10;
  CHECK(next >= 0 && setrlimit(RLIMIT_NOFILE, &limit) == 0);
  CHECK(firstReachable(many, port, 1500) == "127.0.0.1");
  // Descriptors that select can't take
  limit.rlim_cur = before.rlim_max == RLIM_INFINITY ? 1200 : std::min<rlim_t>(before.rlim_max, 1200);
  CHECK(setrlimit(RLIMIT_NOFILE, &limit) == 0);
  std::vector<int> used;
  for (int d = 0; d < FD_SETSIZE && (d = dup(l)) >= 0;)
    used.push_back(d);
  if (!used.empty() && used.back() >= FD_SETSIZE)
    CHECK(firstReachable({"192.0.2.1", "127.0.0.1"}, port, 1000) == "127.0.0.1");
  else
    std::printf("high descriptors: left out, not allowed so many\n");
  for (const int d : used)
    close(d);
  setrlimit(RLIMIT_NOFILE, &before);
#endif

  closeIt(l);
  CHECK(firstReachable({"127.0.0.1", "junk"}, port, 300).empty());
#ifdef _WIN32
  WSACleanup();
#endif
}

static void parsing()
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

  // A made-up console and its show
  const std::string dmp = "(csl-esta.dmp=esta.sdt/192.0.2.10:5568;esta.dmp)";
  found = consolesFrom({"(acn-fctn=ETC - Ion Console),(acn-uacn=Desk),(version=3.3.11)," + dmp,
                                   "(acn-fctn=ETC - Ion Host),(acn-uacn=Desk _1 : My\\2c show_)," + dmp});
  CHECK(found.size() == 1 && found[0].name == "Desk" && found[0].model == "Ion" && found[0].ip == "192.0.2.10" && found[0].show == "My, show");
  std::string cut = std::string("\2\2\0\0\0\0\0\0\0\0", 10);
  u16(cut, 5), u16(cut, 2), cut += "en", u16(cut, 0), u16(cut, 1), cut += '\0', u16(cut, 60), u16(cut, 3), cut += "a:b", cut += '\0';
  CHECK(slpServices(cut, 5) == std::vector<std::string>{"a:b"});
  for (size_t i = 0; i < cut.size(); i++)
    slpServices(cut.substr(0, i), 5);  // cut short: must not crash
}

#ifdef _WIN32
using Sock = SOCKET;
constexpr Sock kNoSock = INVALID_SOCKET;
static void closeSock(Sock s) { closesocket(s); }
#else
using Sock = int;
constexpr Sock kNoSock = -1;
static void closeSock(Sock s) { close(s); }
#endif

// Answers SLP questions on this computer the way Eos does, as one console with a show. With `networkOnly` it leaves out
// questions sent straight to this computer, so only the search on the network can find it. Before it answers a question
// from this computer, another address (127.0.0.2, which Macs don't have) sends a forged answer to it.
class FakeSlp
{
public:
  explicit FakeSlp(bool networkOnly) : m_NetworkOnly(networkOnly)
  {
    m_S = socket(AF_INET, SOCK_DGRAM, 0);
    m_Forger = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    inet_pton(AF_INET, "127.0.0.2", &a.sin_addr);
    canForge = m_Forger != kNoSock && bind(m_Forger, reinterpret_cast<const sockaddr*>(&a), sizeof a) == 0;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
#ifdef _WIN32
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // or Windows Firewall asks the user about it
#endif
    a.sin_port = htons(427);
    ok = m_S != kNoSock && bind(m_S, reinterpret_cast<const sockaddr*>(&a), sizeof a) == 0;
    ip_mreq group{};
    inet_pton(AF_INET, "239.255.255.253", &group.imr_multiaddr);
    joined = ok && setsockopt(m_S, IPPROTO_IP, IP_ADD_MEMBERSHIP, reinterpret_cast<const char*>(&group), sizeof group) == 0;
#ifdef _WIN32
    const DWORD wait = 50;
#else
    const timeval wait{0, 50000};
#endif
    setsockopt(m_S, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&wait), sizeof wait);
    if (ok)
      m_Thread = std::thread([this] { run(); });
  }
  ~FakeSlp()
  {
    m_Stop = true;
    if (m_Thread.joinable())
      m_Thread.join();
    for (const Sock s : {m_S, m_Forger})
      if (s != kNoSock)
        closeSock(s);
  }
  bool ok = false, joined = false, canForge = false;
  std::atomic<int> forged{0};

private:
  Sock m_S = kNoSock, m_Forger = kNoSock;
  bool m_NetworkOnly;
  std::atomic<bool> m_Stop{false};
  std::thread m_Thread;

  void run()
  {
    while (!m_Stop)
    {
      char buf[2048];
      sockaddr_in from{};
      socklen_t size = sizeof from;
      const auto n = recvfrom(m_S, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &size);
      if (n < 16 || (m_NetworkOnly && from.sin_addr.s_addr == htonl(INADDR_LOOPBACK)))
        continue;
      const std::string q(buf, static_cast<size_t>(n));
      char here[INET_ADDRSTRLEN] = "127.0.0.1";  // over the network, this computer's address there: loopback wouldn't be believed
      if (m_NetworkOnly)
        inet_ntop(AF_INET, &from.sin_addr, here, sizeof here);
      const std::string dmp = ",(csl-esta.dmp=esta.sdt/" + std::string(here) + ":5568;esta.dmp,esta.sdt/192.0.2.66:5568;esta.dmp)";
      const std::string about[] = {"(acn-fctn=ETC - Ion Console),(acn-uacn=Test desk),(version=3.3.11)" + dmp,
                                   "(acn-fctn=ETC - Ion Host),(acn-uacn=Test desk _1 : My show_)" + dmp};
      const auto answer = [&](Sock s, const std::string& body) {
        std::string r{2, static_cast<char>(q[1] + 1)};
        r += '\0', u16(r, 16 + body.size());  // the length has three bytes
        r += std::string(5, '\0') + q.substr(10, 2);  // flags and extension, then the number of the question
        u16(r, 2), r += "en" + body;
        return sendto(s, r.data(), static_cast<int>(r.size()), 0, reinterpret_cast<const sockaddr*>(&from), size) > 0;
      };
      std::string body;
      u16(body, 0);  // no error
      if (q[1] == 1)
      {
        u16(body, 2);
        for (const char* url : {"service:acn.esta:test/console", "service:acn.esta:test/host"})
          body += '\0', u16(body, 60), u16(body, std::strlen(url)), body += url, body += '\0';
      }
      else if (q[1] == 6)
      {
        const std::string& t = about[q.find("test/host") != std::string::npos];
        if (canForge && from.sin_addr.s_addr == htonl(INADDR_LOOPBACK))
        {
          const std::string lie = "(acn-fctn=ETC - Ion Console),(acn-uacn=Forged desk),(csl-esta.dmp=esta.sdt/10.0.0.66:5568)";
          std::string bad = body;
          u16(bad, lie.size()), bad += lie, bad += '\0';
          forged += answer(m_Forger, bad);
        }
        u16(body, t.size()), body += t, body += '\0';
      }
      else
        continue;
      answer(m_S, body);
    }
  }
};

// The whole search, against a stand-in. Port 427 can be taken by Eos itself, or need more rights: then this is left out,
// unless EOSSYNCKIT_TEST_SEARCH is set.
static void searching()
{
  const bool must = std::getenv("EOSSYNCKIT_TEST_SEARCH") != nullptr;
#ifdef _WIN32
  WSADATA wsa;
  CHECK(WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
  const std::vector<bool> ways = {false};  // the stand-in can't be reached over the network: see FakeSlp
#else
  const std::vector<bool> ways = {false, true};
#endif
  for (const bool networkOnly : ways)
  {
    const char* where = networkOnly ? "on the network" : "on this computer";
    FakeSlp slp(networkOnly);
    if (!slp.ok || (networkOnly && !slp.joined))
    {
      std::printf("search %s: left out, port 427 or the network can't be used\n", where);
      CHECK(!must);
      continue;
    }
    std::string note;
    int seen = 0;
    for (const auto& c : findConsoles(1000, note, 1))
    {
      CHECK(c.name != "Forged desk");
      if (c.name == "Test desk")
        seen += c.model == "Ion" && c.version == "3.3.11" && c.show == "My show" && c.ip == (networkOnly ? c.from : "127.0.0.1") && c.check != AddressCheck::NotTried && c.ips.size() == 1;
    }
    std::printf("search %s: %s\n", where, seen ? "found" : "NOT found");
    if (!networkOnly)
      std::printf("forged answers sent: %d\n", slp.forged.load());
    CHECK(networkOnly || !slp.canForge || slp.forged > 0);
    CHECK(seen == 1 || (networkOnly && !must));  // some networks don't pass a computer's own questions back to it
  }
#ifdef _WIN32
  WSACleanup();
#endif
}

int main()
{
  parsing();
  forgedAddresses();
  worthTrying();
  cleaning();
  answering();
  choosing();
  reaching();
  searching();
  return finish("discovery");
}
