// A connection to one Eos console that only reads. It checks that the other end is Eos, notices a dead connection and
// connects again by itself.
//
// Use a Session from one thread, and call tick() regularly. Nothing happens in between.
#pragma once
#include "message.h"
#include "show_identity.h"

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace eossynckit {

enum class Framing
{
  Slip,         // OSC 1.1. TCP port 3037 always uses it
  PacketLength  // OSC 1.0, which port 3032 uses when the console is set to it
};

struct SessionOptions
{
  std::string host = "127.0.0.1";  // a name or an IPv4 address
  unsigned short port = 3037;      // answers whatever the console's own OSC settings are
  Framing framing = Framing::Slip;
  bool subscribe = true;           // ask Eos to report changes
  int connectMs = 3000;            // for the connection, and again for Eos to answer
  int readWindow = 0;              // most requests waiting for an answer at once. 0: 100, or 1 before Eos 3.3.10
  bool adaptive = true;            // ask less when Eos answers pings more slowly than usual. Needs pingMs
  double maxPerSecond = 0;         // never send more messages than this, commands included. 0: no limit. For old consoles
  int replyMs = 1500;              // silence after which missing replies are asked for again
  int pingMs = 4000;               // how often to check on Eos when idle; more often during reads. 0 = never
  int deadMs = 12000;              // silence after which the connection counts as lost; 0 = never
  std::vector<int> retryMs = {1000, 2000, 5000, 10000};  // pauses before connecting again; empty = don't
  const std::atomic<bool>* cancel = nullptr;  // set from another thread to end every wait early
  bool waitWhenReconnecting = true;  // false: tick() connects again the way beginConnect() does, without holding up its thread
  bool askShowFile = false;          // also ask which file the show is in, for showIdentity(). One small request after each change of show
};

enum class State
{
  Closed,     // not connected yet, or closed by the app
  Connected,
  Lost,       // the connection broke; tick() tries again if retryMs has pauses
  Connecting  // only after beginConnect(), or with waitWhenReconnecting = false: tick() is working on it
};

// Why connect() failed. After NotEos, another port or framing may still work.
enum class ConnectError { None, UnknownHost, NoAnswer, NotEos, Lost };

// How quickly Eos answers a ping on this connection. An app that sends many requests of its own can cause this itself.
enum class Load
{
  Normal,
  Busy,       // clearly slower than usual
  Overloaded  // a second or more: leave out what can wait
};

enum class LogLevel { Debug, Info, Warning, Error };

class Session
{
public:
  explicit Session(SessionOptions options = {});
  ~Session();
  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;

  // Connects and waits for Eos to answer. False: see lastError().
  bool connect();
  // The same without waiting: returns at once with State::Connecting, and tick() does the rest. It ends in Connected, or if
  // it fails in the state from before: Closed, or Lost, after which tick() tries again. See lastError() then. Does nothing
  // when connected or connecting. A short-lived thread looks up the name and opens the connection; callbacks still come
  // from tick(). Calling connect() meanwhile waits for this attempt.
  void beginConnect();
  void close();
  State state() const;
  bool connected() const { return state() == State::Connected; }
  const std::string& lastError() const;
  ConnectError connectError() const;  // of the last connect()
  const std::string& version() const;  // such as "3.3.11.29"; "" if Eos didn't say
  const std::string& showName() const;  // as Eos last gave it; can take some seconds after connecting. "(untitled)": never saved
  // The same show in parts: its name without a file's date and time, and its file. Without SessionOptions::askShowFile the
  // file is known only if the show was loaded while connected, and until it is saved. A load can look like NeverSaved for a
  // moment, because Eos clears the old show first.
  const ShowIdentity& showIdentity() const;
  int connections() const;             // how many times it has connected. After a change, read again
  const SessionOptions& options() const;

  // Handles what has arrived, waiting up to `waitMs` for something. Can take longer while it connects again, unless
  // SessionOptions::waitWhenReconnecting is false.
  void tick(int waitMs = 10);

  // How the console is doing. A Reader takes care of this by itself; use it for anything else that can wait.
  Load load() const;
  double pingMs() const;       // the latest ping, or how long the one under way has taken so far
  double usualPingMs() const;  // the quickest it has been on this connection
  int suggestedWindow() const;  // how many requests should be waiting for an answer now. 0: wait a moment
  void setMaxPerSecond(double n);  // changes SessionOptions::maxPerSecond

  // Has Eos caught up with everything sent before `t`? Asks with a ping if need be, so call it again until it is true.
  // Tells a late reply from a lost one. Always true with SessionOptions::pingMs = 0.
  bool caughtUpSince(Clock::time_point t);

  // With maxPerSecond, messages wait their turn in here and go out during tick().
  size_t queued() const;

  // Sends requests for data. False, sending nothing, if one of them is anything else or there is no connection.
  bool send(const Message& m) { return send(std::vector<Message>{m}); }
  bool send(const std::vector<Message>& messages);

  // Sends a request and waits for the first message that `matches`. nullopt: no answer in time, or the connection broke.
  // The connection is not made again while it waits.
  std::optional<Message> request(const std::string& path, const std::function<bool(const Message&)>& matches, int timeoutMs = 2000);
  std::optional<Message> request(const std::string& path, int timeoutMs = 2000);  // the reply to /eos/get/x is /eos/out/get/x

  // Everything Eos sends, with split replies already joined. Callbacks may send(), but must not wait, connect or tick.
  using Handler = std::function<void(const Message&)>;
  int addHandler(Handler h);
  void removeHandler(int id);
  void onState(std::function<void(State)> f);
  void onLog(std::function<void(LogLevel, const std::string&)> f);

private:
  friend class LiveShow;
  friend class Commander;
  friend class Reader;
  friend class WriteAccess;
  struct Impl;
  struct Attempt;
  std::unique_ptr<Impl> m;
  // Every packet as it came, before joining.
  int addPacketHandler(std::function<void(const std::string&)> h);
  bool sendUnchecked(const std::vector<Message>& messages);  // Commander and WriteAccess only
  void pump(int waitMs);                                      // tick() without connecting again
  bool cancelled() const;
  void startConnecting(bool wait);
  void keepConnecting(int waitMs);  // one step
  bool waitTurn();  // until nothing is queued and one more message may go out. False: no connection, or cancelled
};

// Compares version numbers part by part: isAtLeast("3.3.9.1", "3.3.10") is false.
bool isAtLeast(const std::string& version, const std::string& wanted);

}  // namespace eossynckit
