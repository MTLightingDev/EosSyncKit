// Says which fixes this EosSyncLib has, and where EosSyncKit uses its own instead.
//   --expect <id>=native|fallback   exit code 1 if it is otherwise (for automated tests; can be repeated)
#include <eossynckit/compat.h>

#include <cstdio>

int main(int argc, char** argv)
{
  using namespace eossynckit;
  std::fputs(compat::reportText().c_str(), stdout);
  bool ok = true;
  for (int i = 1; i + 1 < argc; i += 2)
  {
    const std::string option = argv[i], want = argv[i + 1];
    const size_t eq = want.find('=');
    if (option != "--expect" || eq == std::string::npos)
      return std::fprintf(stderr, "usage: %s [--expect <id>=native|fallback]...\n", argv[0]), 2;
    bool known = false;
    for (const auto& s : compat::report())
      if (s.feature.id == want.substr(0, eq))
      {
        known = true;
        const std::string is = s.provider == compat::Provider::Native ? "native" : "fallback";
        if (is != want.substr(eq + 1))
          ok = false, std::fprintf(stderr, "%s: expected %s, is %s\n", s.feature.id.c_str(), want.substr(eq + 1).c_str(), is.c_str());
      }
    if (!known)
      return std::fprintf(stderr, "unknown feature in %s\n", want.c_str()), 2;
  }
  return ok ? 0 : 1;
}
