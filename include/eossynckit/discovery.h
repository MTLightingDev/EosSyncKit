// Finds Eos consoles with SLP (UDP 427), which is how Eos advertises itself. A console with several addresses is also
// tried on each one, to find one that works from here; nothing is sent to it.
#pragma once
#include <atomic>
#include <cstddef>
#include <string>
#include <vector>

namespace eossynckit {

// The most addresses kept for one console. Real ones have a few; anything on the network can claim thousands.
constexpr size_t kMaxAddresses = 8;

struct FoundConsole
{
  std::string name, model, ip, version, show;
  std::vector<std::string> ips;  // the usable addresses it gave, up to kMaxAddresses; `ip` is the one to use
  std::string from;              // where its answer came from
};

// Pure parts, unit tested.
std::string slpRequest(int function, unsigned short xid, const std::string& what, bool multicast);  // 1 = services, 6 = attributes
std::vector<std::string> slpServices(const std::string& reply, unsigned short xid);
std::string slpAttributes(const std::string& reply, unsigned short xid);
std::string slpAttribute(const std::string& attributes, const std::string& name);
// Text from the network, made safe to show, compare and pass on: valid UTF-8, on one line, without NUL or characters that
// change the direction of the text around them. slpAttribute gives the text as it came; consolesFrom cleans what it returns.
std::string cleanText(const std::string& text);
// Consoles among these attribute replies, each joined to the entry that carries its open show. `sources`: the address each
// reply came from. That is used if none of the addresses in it can be a console's.
std::vector<FoundConsole> consolesFrom(const std::vector<std::string>& attributeReplies, const std::vector<std::string>& sources = {});

// What to tell the user when the network could not be searched, or gave no answer at all; "" when all is well.
std::string searchNote(bool onNetwork, bool sent, bool answered);
struct Network
{
  std::string address;  // this computer's own
  int prefix = 32;      // bits that are the same for the whole network
};
// Whether a console could be at this address: any that isn't public, as it can be reached through a router even if this
// computer is on another network, or a public one on one of these networks. Anything on the network can claim any address,
// and an app shouldn't connect to the internet because of it.
bool isWorthTrying(const std::string& ip, const std::vector<Network>& own);
bool isWorthTrying(const std::string& ip);  // with the networks this computer is on now
// The first of these addresses to accept a TCP connection, or "" after `ms`, or soon after `cancel` becomes true. It tries
// 8 at a time, so a longer list leaves less time for each address.
std::string firstReachable(const std::vector<std::string>& ips, unsigned short port, int ms, const std::atomic<bool>* cancel = nullptr);
// The address to use for a console: one it gave, else where its answer came from. Nomad keeps giving its old address after
// its computer changes networks. If none works, the first it gave. Only addresses worth trying are tried or preferred.
// `cancel` ends the search early, as if none worked.
std::string addressFor(const FoundConsole& c, unsigned short port, int ms, const std::atomic<bool>* cancel = nullptr);

// Asks on every network this computer is on, for about `ms`, and then takes up to about 3 seconds to choose the addresses.
// `note`: see searchNote; there can be consoles as well.
std::vector<FoundConsole> findConsoles(int ms, std::string& note);

}  // namespace eossynckit
