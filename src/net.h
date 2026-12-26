#pragma once
#include <string>

namespace eossynckit {

void startNetwork();  // Windows needs this before any socket call; does nothing elsewhere
// The IPv4 address of a host name. EosSyncLib takes numeric addresses only. "" if there is none.
std::string resolve(const std::string& host);

}  // namespace eossynckit
