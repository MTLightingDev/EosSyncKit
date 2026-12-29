// Run against different copies of EosSyncLib: whatever that copy can do, the results must be the same.
#include "check.h"

#include <eossynckit/compat.h>
#include <eossynckit/live_show.h>
#include <eossynckit/testing/fake_console.h>

#include <stdexcept>
#include <thread>
#ifndef _WIN32
#include <csignal>
#endif

using namespace eossynckit;
using eossynckit::testing::FakeConsole;

static bool syncs(compat::Preference p)
{
  compat::prefer(compat::kLongReplies, p);
  FakeConsole console;
  console.cues = 25;
  SessionOptions o;
  o.port = console.start();
  Session s(o);
  CHECK(s.connect());
  LiveShow show(s, {EosTarget::EOS_TARGET_CUELIST, EosTarget::EOS_TARGET_CUE, EosTarget::EOS_TARGET_MACRO});
  for (const auto end = Clock::now() + std::chrono::seconds(6); !show.synchronized() && show.quietMs() < 1500 && Clock::now() < end;)
    s.tick(2), show.tick();
  if (!show.synchronized())
    return false;
  const auto* cues = show.data().GetTargetList(EosTarget::EOS_TARGET_CUE, 1);
  const auto* macros = show.data().GetTargetList(EosTarget::EOS_TARGET_MACRO, 0);
  if (!cues || !macros || cues->GetTargets().size() != 25 || cues->GetUIDLookup().size() != 25 || macros->GetTargets().size() != 1)
    return false;
  const auto& cue = cues->GetTargets().begin()->second.list.at(0)->GetPropGroups().at("").props;
  const auto& text = macros->GetTargets().begin()->second.list.at(0)->GetPropGroups().at("text").props;
  return cue.size() == 31 && cue[2].value == "Cue label 1" && cue[27].value == console.longText && cue[30].value == "last" &&
         text.size() == 5 && text[2].value == "first" && text[4].value == "third";
}

static bool knowsPeer(compat::Preference p)
{
  compat::prefer(compat::kAcceptAddress, p);
  EosLog log;
  for (unsigned short port = 41000; port < 41100; port++)
  {
    auto server = makeTcpServer();
    if (!server->Initialize(log, "127.0.0.1", port))
      continue;
    std::unique_ptr<EosTcp> client(EosTcp::Create());
    client->Initialize(log, "127.0.0.1", port);
    const Client c = accept(*server, log, 1000);
    client->Tick(log);
    const bool ok = c.tcp && c.ip == "127.0.0.1" && c.port != 0 && client->GetConnectState() == EosTcp::CONNECT_CONNECTED;
    client->Shutdown();
    return ok;
  }
  return false;
}

// Sending to an Eos that has gone must not end the app, nor change what the app does with signals.
static void sendingToNobody()
{
  EosLog log;
#ifndef _WIN32
  struct sigaction before{}, after{};
  CHECK(sigaction(SIGPIPE, nullptr, &before) == 0 && before.sa_handler == SIG_DFL);
#endif
  for (const bool fromServer : {false, true})
  {
    std::unique_ptr<EosTcpServer> server;
    std::unique_ptr<EosTcp> client(EosTcp::Create());
    for (unsigned short port = 41100; port < 41200; port++)
    {
      server = makeTcpServer();
      if (server->Initialize(log, "127.0.0.1", port) && client->Initialize(log, "127.0.0.1", port))
        break;
      client->Shutdown();
    }
    Client c = accept(*server, log, 1000);
    client->Tick(log);
    CHECK(c.tcp && client->GetConnectState() == EosTcp::CONNECT_CONNECTED);
    if (!c.tcp)
      continue;
    EosTcp& stays = fromServer ? *c.tcp : *client;
    (fromServer ? *client : *c.tcp).Shutdown();
    bool sent = true;
    for (int i = 0; i < 50 && sent; i++)  // the first goes out before the answer that nobody is there
    {
      sent = stays.Send(log, "x", 1);
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(!sent && stays.GetConnectState() == EosTcp::CONNECT_NOT_CONNECTED);
  }
#ifndef _WIN32
  CHECK(sigaction(SIGPIPE, nullptr, &after) == 0 && after.sa_handler == SIG_DFL);
#endif
}

int main()
{
  sendingToNobody();
  std::fputs(compat::reportText().c_str(), stdout);
  using P = compat::Preference;
  for (const auto& s : compat::report())
  {
    CHECK(s.provider == (s.nativeWorks || !s.feature.hasFallback ? compat::Provider::Native : compat::Provider::Fallback));
    // Automatic and the fallback always work. EosSyncLib's own code works exactly when its test says so.
    if (s.feature.id == compat::kLongReplies)
    {
      CHECK(syncs(P::Automatic));
      CHECK(syncs(P::Fallback));
      CHECK(syncs(P::Native) == s.nativeWorks);
    }
    if (s.feature.id == compat::kAcceptAddress)
    {
      CHECK(knowsPeer(P::Automatic));
      CHECK(knowsPeer(P::Fallback));
      CHECK(knowsPeer(P::Native) == s.nativeWorks);
    }
  }
  CHECK(EosSyncStatus().GetValue() == compat::kSyncUninitialized);

  // An app's own feature
  int tests = 0;
  compat::add({"mine", "", "", [&] { return ++tests, false; }, true});
  CHECK(compat::choose("mine", [] { return 1; }, [] { return 2; }) == 2);
  CHECK(compat::provider("mine") == compat::Provider::Fallback && tests == 1);
  compat::prefer("mine", P::Native);
  CHECK(compat::provider("mine") == compat::Provider::Native);
  compat::add({"mine", "", "", [] { return true; }, true});
  CHECK(compat::provider("mine") == compat::Provider::Native);
  bool threw = false;
  try { compat::provider("unknown"); } catch (const std::out_of_range&) { threw = true; }
  CHECK(threw);
  return finish("compat");
}
