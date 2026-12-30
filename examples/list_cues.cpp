// Finds a console, or uses the address given, and prints one cue list. It only reads.
//   eossynckit-list-cues [address] [cue list]
#include <eossynckit/console_check.h>
#include <eossynckit/reader.h>

#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv)
{
  using namespace eossynckit;
  SessionOptions options;
  if (argc > 1)
    options.host = argv[1];
  else
  {
    std::string note;
    auto consoles = findConsoles(2000, note);
    if (!note.empty())
      std::printf("%s\n", note.c_str());
    if (consoles.empty())
      return std::printf("No console found.\n"), 1;
    checkConsoles(consoles);  // an address can be old, and another console's by now
    options.host.clear();
    for (const auto& c : consoles)
    {
      std::printf("Found %s (%s) at %s%s\n", c.name.c_str(), c.model.c_str(), c.ip.c_str(), isUncertain(c) ? ", but that may be wrong" : "");
      if (options.host.empty() && !isUncertain(c))
        options.host = c.ip;
    }
    if (options.host.empty())
      return std::printf("Not sure which console is where. Give the address of the one to use.\n"), 1;
    std::printf("Using %s\n", options.host.c_str());
  }
  const int list = argc > 2 ? std::atoi(argv[2]) : 1;

  Session session(options);
  if (!session.connect())
    return std::printf("%s\n", session.lastError().c_str()), 1;
  std::printf("Eos %s\n", session.version().c_str());

  const ReadResult r = Reader(session).read(EosTarget::EOS_TARGET_CUE, list);
  for (const Row& cue : r.rows)
    if (cue.part == 0)
      std::printf("%d/%s  %s\n", list, cue.number.str().c_str(), cue.text(2).c_str());
  if (r.end != ReadResult::End::Complete)
    std::printf("Not everything could be read.\n");
  return r.end == ReadResult::End::Complete ? 0 : 1;
}
