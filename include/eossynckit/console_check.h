// Asks the consoles that a search found who they are. Eos also advertises old addresses, and one of them can belong to
// another console by now, so that an app would show one console and connect to another.
#pragma once
#include "eossynckit/discovery.h"

namespace eossynckit {

// Connects to every address in `reachable` (or `ip`, if that came from a sender), 8 at a time, and compares the version and
// show there with what each console advertised. Sets `ip` to the one that fits best, and `check`. Only a ping and a request
// for the version are sent. Takes up to about `ms`; what isn't known by then stays as it was. Blocks: keep it off the UI thread.
void checkConsoles(std::vector<FoundConsole>& consoles, int ms = 5000, unsigned short port = 3037, const std::atomic<bool>* cancel = nullptr);

}  // namespace eossynckit
