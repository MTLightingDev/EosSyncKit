// Built twice: with EosSyncKit::write_access, which must work, and with only EosSyncKit::eossynckit, which must not.
#include <eossynckit/write_access.h>

int main()
{
  eossynckit::Session s;  // never connected
  return eossynckit::writeAccess(s).send(eossynckit::Message("/eos/newcmd", {"Go"})) ? 1 : 0;
}
