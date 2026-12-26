#include "eossynckit/session.h"

#include "connection.h"
#include "net.h"
#include "pacer.h"
#include "packet_check.h"
#include "packet_joiner.h"

#include <algorithm>
#include <cstdlib>
#include <deque>
#include <map>
#include <thread>

namespace eossynckit {

using std::chrono::milliseconds;

namespace {
// "C:/Shows/Main.esf3d" -> "Main"
std::string fileStem(std::string path)
{
  path.erase(0, path.find_last_of("/\\") + 1);
  return path.substr(0, path.rfind('.'));
}
}  // namespace

struct Session::Impl
{
  SessionOptions opt;
  std::unique_ptr<Connection> link;
  PacketJoiner joiner;
  State state = State::Closed;
  std::string error, version, showName;
  ConnectError connectError = ConnectError::None;
  Clock::time_point heard, retryAt;
  Pacer pacer{0, true};
  std::deque<std::string> queue;  // waiting for their turn
  size_t tries = 0;
  int connections = 0;
  int nextId = 1;
  std::map<int, Handler> handlers;
  std::map<int, std::function<void(const std::string&)>> packetHandlers;
  std::function<void(State)> onState;
  std::function<void(LogLevel, const std::string&)> onLog;

  void log(LogLevel l, const std::string& text)
  {
    if (onLog)
      onLog(l, text);
  }
  void flushLog()
  {
    EosLog::LOG_Q q;
    if (link)
      link->log().Flush(q);  // always, or it grows
    for (const auto& e : q)
      if (e.type == EosLog::LOG_MSG_TYPE_ERROR || e.type == EosLog::LOG_MSG_TYPE_WARNING)
        log(e.type == EosLog::LOG_MSG_TYPE_ERROR ? LogLevel::Error : LogLevel::Warning, "EosSyncLib: " + e.text);
  }
  void ping()
  {
    pacer.pinged(Clock::now());
    link->send({Message("/eos/ping", {"eossynckit"}).encode()});  // not held up by the limit
  }
  bool drain()
  {
    std::vector<std::string> now;
    for (; !queue.empty() && pacer.maySend(Clock::now()); queue.pop_front())
    {
      now.push_back(std::move(queue.front()));
      pacer.sent(Clock::now());
    }
    return now.empty() || link->send(now);
  }
  void setState(State s)
  {
    if (state == s)
      return;
    state = s;
    if (onState)
      onState(s);
  }
  milliseconds pause() const { return milliseconds(opt.retryMs.empty() ? 0 : opt.retryMs[std::min(tries, opt.retryMs.size() - 1)]); }
  void lose(const std::string& why)
  {
    flushLog();
    link.reset();
    joiner.clear();
    queue.clear();
    error = why;
    log(LogLevel::Warning, "Lost the connection to " + opt.host + ". " + why);
    tries = 0;
    retryAt = Clock::now() + pause();
    setState(State::Lost);
  }
  void receive(int waitMs)
  {
    if (!link)
      return;
    const auto packets = link->receive(waitMs);
    const auto now = Clock::now();
    if (!packets.empty())
      heard = now;
    for (const std::string& p : packets)
    {
      if (!isSafeToParse(p))
      {
        log(LogLevel::Warning, "Ignored a damaged message.");
        continue;
      }
      const auto taps = packetHandlers;  // copies: a callback may add or remove some
      for (const auto& [id, f] : taps)
        if (packetHandlers.count(id))
          f(p);
      const auto whole = joiner.add(p);
      auto msg = whole ? Message::decode(*whole) : std::nullopt;
      if (!msg)
        continue;
      msg->arrived = now;
      if (msg->path == "/eos/out/ping")
        pacer.answered(now);
      if (msg->path == "/eos/out/show/name")
        showName = msg->text(0);
      else if (msg->path == "/eos/out/event/show/cleared")
        showName = "(untitled)";  // in case Eos doesn't give the name again
      else if (msg->path == "/eos/out/event/show/loaded" && !msg->text(0).empty())
        showName = fileStem(msg->text(0));
      const auto all = handlers;
      for (const auto& [id, f] : all)
        if (handlers.count(id))
          f(*msg);
    }
    flushLog();
  }
};

Session::Session(SessionOptions o) : m(new Impl) 
{
  m->opt = std::move(o);
  m->pacer = Pacer(m->opt.maxPerSecond, m->opt.adaptive && m->opt.pingMs > 0);
}
Session::~Session() = default;

State Session::state() const { return m->state; }
const std::string& Session::lastError() const { return m->error; }
ConnectError Session::connectError() const { return m->connectError; }
const std::string& Session::version() const { return m->version; }
const std::string& Session::showName() const { return m->showName; }
int Session::connections() const { return m->connections; }
const SessionOptions& Session::options() const { return m->opt; }
bool Session::cancelled() const { return m->opt.cancel && *m->opt.cancel; }

bool Session::connect()
{
  if (connected())
    return true;
  auto fail = [&](ConnectError kind, const std::string& why) {
    m->connectError = kind;
    m->flushLog();
    m->link.reset();
    m->error = why;
    return false;
  };
  const std::string ip = resolve(m->opt.host);
  if (ip.empty())
    return fail(ConnectError::UnknownHost, "No computer called \"" + m->opt.host + "\" was found.");
  m->joiner.clear();
  m->queue.clear();
  m->pacer.reset();
  m->showName.clear();
  m->link = std::make_unique<Connection>(m->opt.framing);
  if (!m->link->open(ip, m->opt.port, m->opt.connectMs, m->opt.cancel))
    return fail(ConnectError::NoAnswer, "Nothing answered at " + m->opt.host + ", port " + std::to_string(m->opt.port) + ".");

  // An open port is not enough: only Eos answers this. What it says meanwhile goes to the handlers as usual.
  bool isEos = false;
  const int id = addHandler([&](const Message& msg) { isEos = isEos || msg.path == "/eos/out/ping"; });
  m->ping();
  for (const auto end = Clock::now() + milliseconds(m->opt.connectMs); !isEos && m->link->isOpen() && Clock::now() < end && !cancelled();)
    m->receive(10);
  removeHandler(id);
  if (!isEos)
    return fail(ConnectError::NotEos, "Something answered at " + m->opt.host + ", but it isn't Eos.");

  m->heard = Clock::now();
  m->error.clear();
  m->version.clear();
  if (m->opt.subscribe)
    m->link->send({Message("/eos/subscribe", {true}).encode()});
  m->state = State::Connected;  // told below, once the version is known
  if (const auto v = request("/eos/get/version", m->opt.replyMs))
    m->version = v->text(0);
  // Everything Eos sends to a new connection is through now, so this ping shows how quick it usually is.
  if (connected() && m->opt.pingMs > 0)
  {
    m->pacer.reset();
    m->ping();
    for (const auto end = Clock::now() + milliseconds(500); m->pacer.waiting() && connected() && !cancelled() && Clock::now() < end;)
      pump(5);
  }
  if (!connected())
  {
    m->connectError = ConnectError::Lost;
    return false;
  }
  m->connectError = ConnectError::None;
  m->tries = 0;
  ++m->connections;
  m->log(LogLevel::Info, "Connected to Eos " + m->version + " at " + m->opt.host);
  if (m->onState)
    m->onState(State::Connected);
  return true;
}

void Session::close()
{
  if (m->link && m->opt.subscribe)
    m->link->send({Message("/eos/subscribe", {false}).encode()});
  m->flushLog();
  m->link.reset();
  m->joiner.clear();
  m->queue.clear();
  m->setState(State::Closed);
}

void Session::pump(int waitMs)
{
  if (m->state != State::Connected)
    return;
  m->receive(waitMs);
  if (m->state != State::Connected)  // closed by a handler
    return;
  if (!m->link->isOpen())
    return m->lose("Eos closed the connection.");
  // A pulled cable ends nothing by itself, so ask now and then whether Eos is still there.
  const auto now = Clock::now();
  const auto quiet = now - m->heard;
  if (m->opt.deadMs > 0 && quiet > milliseconds(m->opt.deadMs))
    return m->lose("Eos stopped answering.");
  if (m->pacer.pingDue(now, m->opt.pingMs))
    m->ping();
  m->drain();
}

void Session::tick(int waitMs)
{
  if (m->state == State::Connected)
    return pump(waitMs);
  if (m->state == State::Lost && !m->opt.retryMs.empty() && !cancelled() && Clock::now() >= m->retryAt)
  {
    if (connect())
      return;
    ++m->tries;
    m->retryAt = Clock::now() + m->pause();
    return;
  }
  std::this_thread::sleep_for(milliseconds(std::max(0, waitMs)));
}

bool Session::send(const std::vector<Message>& messages)
{
  for (const Message& msg : messages)
    if (!isReadRequest(msg.path))
    {
      m->log(LogLevel::Error, "Refused to send " + msg.path + ": a Session only asks for data.");
      return false;
    }
  return sendUnchecked(messages);
}

bool Session::sendUnchecked(const std::vector<Message>& messages)
{
  if (m->state != State::Connected || !m->link)
    return false;
  for (const Message& msg : messages)
    m->queue.push_back(msg.encode());
  return m->drain();
}

size_t Session::queued() const { return m->queue.size(); }
void Session::setMaxPerSecond(double n) { m->opt.maxPerSecond = n, m->pacer.setMaxPerSecond(n); }
Load Session::load() const { return m->pacer.load(Clock::now()); }
double Session::pingMs() const { return m->pacer.delay(Clock::now()); }
bool Session::caughtUpSince(Clock::time_point t)
{
  if (!connected() || m->opt.pingMs <= 0 || m->pacer.answeredSince(t))
    return true;
  if (!m->pacer.waiting())
    m->ping();
  return false;
}
double Session::usualPingMs() const { return m->pacer.usual(); }
int Session::suggestedWindow() const
{
  const int cap = m->opt.readWindow > 0 ? m->opt.readWindow : isAtLeast(m->version, "3.3.10") ? 100 : 1;
  return m->pacer.window(Clock::now(), cap);
}

bool Session::waitTurn()
{
  while (connected() && !cancelled() && (!m->queue.empty() || !m->pacer.maySend(Clock::now())))
    pump(5);
  return connected() && !cancelled();
}

std::optional<Message> Session::request(const std::string& path, const std::function<bool(const Message&)>& matches, int timeoutMs)
{
  std::optional<Message> found;
  const int id = addHandler([&](const Message& msg) {
    if (!found && matches(msg))
      found = msg;
  });
  if (send(Message(path)))
    for (auto end = Clock::now() + milliseconds(timeoutMs); !found && connected() && Clock::now() < end && !cancelled();)
    {
      pump(10);
      if (queued())
        end = Clock::now() + milliseconds(timeoutMs);  // it may not have gone out yet
    }
  removeHandler(id);
  return found;
}

std::optional<Message> Session::request(const std::string& path, int timeoutMs)
{
  const std::string reply = path.compare(0, 5, "/eos/") == 0 ? "/eos/out/" + path.substr(5) : path;
  return request(path, [reply](const Message& msg) {
    return msg.path == reply || msg.path.compare(0, reply.size() + 6, reply + "/list/") == 0;
  }, timeoutMs);
}

int Session::addHandler(Handler h) { return m->handlers[m->nextId] = std::move(h), m->nextId++; }
int Session::addPacketHandler(std::function<void(const std::string&)> h) { return m->packetHandlers[m->nextId] = std::move(h), m->nextId++; }
void Session::removeHandler(int id) { m->handlers.erase(id), m->packetHandlers.erase(id); }
void Session::onState(std::function<void(State)> f) { m->onState = std::move(f); }
void Session::onLog(std::function<void(LogLevel, const std::string&)> f) { m->onLog = std::move(f); }

bool isAtLeast(const std::string& version, const std::string& wanted)
{
  const char *a = version.c_str(), *b = wanted.c_str();
  while (*b)
  {
    char *endA = nullptr, *endB = nullptr;
    const long x = std::strtol(a, &endA, 10), y = std::strtol(b, &endB, 10);
    if (x != y)
      return x > y;
    if (endB == b)
      return true;
    a = *endA == '.' ? endA + 1 : endA;
    b = *endB == '.' ? endB + 1 : endB;
  }
  return !version.empty();
}

}  // namespace eossynckit
