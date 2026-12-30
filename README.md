# EosSyncKit

A C++17 library for apps that work with ETC Eos family lighting consoles. It builds on ETCLabs'
[EosSyncLib](https://github.com/ETCLabs/EosSyncLib) exactly as released, and adds what apps otherwise each write themselves.

**Unofficial.** Not made, supported or endorsed by ETC. Eos is a trademark of Electronic Theatre Controls, Inc.

## Why use it

EosSyncLib handles the OSC protocol and keeps a live copy of a show's data. An app that people rely on around a real
console needs more than that, and usually ends up writing it again:

| An app needs to | EosSyncLib alone | With EosSyncKit |
|---|---|---|
| Stay connected | The app has to notice a silent connection and connect again | `Session` does both, and says when to read again |
| Load a large show | Reads one target after another, which can take minutes | `Reader` asks for many at once, as fast as the console keeps up (one at a time before Eos 3.3.10) |
| Know that a read is complete | Says when its sync is complete | `Reader` also says which replies are missing, and whether the list changed meanwhile |
| Follow changes | Misses some: see [what Eos doesn't report](docs/CHANGES-ON-THE-CONSOLE.md) | `ChangeTracker` names everything to read again |
| Go easy on a slow console | No control | Asks less when Eos slows down, and has a fixed limit for old systems |
| Use other Eos messages | Its `EosSyncLib` class handles only those its sync needs | `Session` passes on every message, with split replies joined |
| Leave the show alone | Sends whatever the app gives it | `Session` refuses anything but requests for data |
| Find the console | The app has to know the address | `findConsoles` searches the network |

If you only need a live copy of a small show, EosSyncLib by itself may be enough. EosSyncKit needs C++17 and CMake, and
is one more dependency.

## Why it was designed this way

- **One tested base.** Reconnecting, lost replies and differences between Eos versions are easy to get wrong and hard to
  test in every app. Here they are solved once, and tested against a stand-in console.
- **On top of EosSyncLib, not a fork.** A fork has to be kept up to date by hand. EosSyncKit leaves EosSyncLib unchanged
  and carries a fallback for each fix still waiting upstream. Apps don't have to wait for a fix, and EosSyncLib's own code
  takes over once it has one.
- **Reading is separate from writing.** A wrong command can change a show or what is on stage. Writing therefore
  takes another library, which an app has to link on purpose.
- **Problems are reported, not hidden.** A partial read, a list that changed or a command without an answer each has its
  own result, so an app doesn't mistake old or incomplete data for the show.

[DESIGN.md](DESIGN.md) has the individual decisions, and what has and hasn't been tested.

## What is in it

| Part | What it does |
|---|---|
| `Session` | Connects, checks that it really is Eos, notices a dead connection, reconnects. Sends only requests for data |
| `Reader` | Reads whole lists quickly by asking for many targets at once, and asks again for lost replies |
| `parseChange` | Takes apart Eos's notices about what changed |
| `parseEvent` | Takes apart what happened: cues fired, stopped or resumed, macros, submaster bumps, relays, the show loaded, saved or cleared, Live or Blind |
| `ChangeTracker` | Says what to read again after a change, including what Eos doesn't mention |
| `features` | Says what can be read from each version of Eos: yes, no, or not known |
| `LiveShow` | EosSyncLib's own live copy of the show, fed by a `Session` |
| `findConsoles` | Finds consoles on the network, and which of their addresses accept a connection. A library of its own, which also works on Linux |
| `checkConsoles` | Asks the found consoles for their version, because Eos also advertises old addresses that can be another console's by now |
| `compat` | Fixes EosSyncLib doesn't have yet, used only while it lacks them |
| `Commander` | Types commands, sets labels, saves, and reports each write for a journal. **Can change a show.** A separate library, so apps that only read never include it |
| `WriteAccess` | Sends any message, for libraries that add their own kind of writing. **Can change a show and what is on stage.** Also a separate library |
| `testing::FakeConsole` | A stand-in console for tests, which can be taught more answers. Never part of an app |

macOS and Windows, like EosSyncLib. Also Linux, as best effort for servers. Version 1.0.

## Use it

```cmake
include(FetchContent)
FetchContent_Declare(EosSyncKit GIT_REPOSITORY https://github.com/MTLightingDev/EosSyncKit.git GIT_TAG <commit>)
FetchContent_MakeAvailable(EosSyncKit)
target_link_libraries(my_app PRIVATE EosSyncKit::eossynckit)   # and EosSyncKit::commands to type commands
```

A library that needs to send other messages links `EosSyncKit::write_access`. It checks no answers and keeps no journal, so
an app that types commands, sets labels or saves should use `Commander`.

To test against the stand-in console, set `EOSSYNCKIT_TESTING` to `ON` before `FetchContent_MakeAvailable`, and link
`EosSyncKit::testing` to the tests only. `FakeConsole::addAnswer` teaches it what it doesn't know.

`findConsoles` keeps up to 32 addresses for each console. Give another number as its last argument to keep more or fewer:
`findConsoles(2000, note, 64)`.

To only find consoles, link `EosSyncKit::discovery`. With `-DEOSSYNCKIT_DISCOVERY_ONLY=ON` nothing else is built and EosSyncLib
isn't downloaded.

```cpp
#include <eossynckit/change_tracker.h>
#include <eossynckit/reader.h>
using namespace eossynckit;

SessionOptions options;
options.host = "192.0.2.10";
Session session(options);
ChangeTracker changes(session);   // before the first read
if (!session.connect())
  return fail(session.lastError());

auto cues = Reader(session).read(EosTarget::EOS_TARGET_CUE, 1);   // cue list 1
for (const Row& cue : cues.rows)
  printf("%s %s\n", cue.number.str().c_str(), cue.text(2).c_str());

while (running)
{
  session.tick();
  if (auto stale = changes.take())
    readAgain(*stale);   // its cue lists, event lists and types
}
```

- Use a `Session` from one thread. Waiting calls (`connect`, `request`, `read`) block it, so keep it off the UI thread.
- To connect without blocking, use `beginConnect()` and keep calling `tick()`: the state is `Connecting` until it has worked or
  failed. Set `options.waitWhenReconnecting = false` to reconnect that way too. Otherwise a missing console holds up `tick()`
  for seconds at each try.
- For many cue or event lists, use `Reader::readLists`, not `read` in a loop: Eos takes a moment for every question.
- For an old or busy console, set `options.maxPerSecond` (commands count too) or `options.readWindow`. Without them,
  `Reader` still slows down by itself when Eos does. `session.load()` tells you when to leave out what can wait.
- `ReadResult::ok()` is false if the list changed while it was read. Read it again. A read stops early, with
  `End::OtherShow`, if another show is loaded meanwhile.
- To follow playback, call `parseEvent` in a handler added with `Session::addHandler`. Stopped and resumed cues come as cue 0, so
  remember the last cue fired in each list. For a relay, `relayValue` is what Eos sent: ETC's documents disagree on whether 0
  means on or off, so test it with your console.
- To put an interrupted run back, write a journal to disk from `Commander::onWrite`: it is called before anything is sent.
- To find out what a console can be asked, use `features::supports(feature, session.version())`. Events can be read from Eos 3.3.10,
  and what they do and when from 3.3.11. `Unknown` means that nobody has checked: try it, with a time limit.
- To tell which show is open, compare `showIdentity().name`: it leaves out the date and time that Eos adds to a file's name at each
  save, which `showName()` can include just after a load. Set `options.askShowFile = true` to also get the file. After a save its
  path is empty until Eos names the new file.
- After `connections()` goes up, the show may be a different one. Read everything again.

## EosSyncLib and its fixes

By default the build downloads one fixed EosSyncLib commit. Use another with `-DEOSSYNCKIT_EOSSYNCLIB_DIR=<checkout>` or
`-DEOSSYNCKIT_EOSSYNCLIB_TAG=<commit>`; `0c4453b` (December 2026) is the oldest that works. An app's own `eossynclib`
CMake target is used if it exists first.

| Fix | Upstream | Without it |
|---|---|---|
| `long-list-replies` | [#13](https://github.com/ETCLabs/EosSyncLib/pull/13) | Long labels, notes and macro text are cut, and a sync may never finish |
| `accept-peer-address` | [#14](https://github.com/ETCLabs/EosSyncLib/pull/14) | On macOS, a TCP server can't tell who connected |
| `status-uninitialized-name` | [#12](https://github.com/ETCLabs/EosSyncLib/pull/12) | A misspelled name, whose correction would break code using either |

The default commit, `d5170d7`, has #12 and #14, and also [#15](https://github.com/ETCLabs/EosSyncLib/pull/15), which stops
`EosOsc::SendPacket` reading past a packet. So only the fallback for #13 is used with it; the others stay for older commits.

Once EosSyncLib has a fix, its own code is used, with no change to your app. `eossynckit-compat` shows which is in use.
[docs/COMPATIBILITY.md](docs/COMPATIBILITY.md) explains how, and how to add the next one.

## Build and test

```bash
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

The tests use a stand-in console on this computer and never contact a real one. To try a real console without changing
anything: `build/eossynckit-list-cues [address] [cue list]`.

Before pushing, run **Check before pushing** in CLion, or `tools/check.sh`. It builds and runs the tests on a
Mac, and compiles for Windows if mingw-w64 is installed. It also builds and tests on Linux if a [Lima](https://lima-vm.io) virtual
machine called `eossynckit` exists, starting it and shutting it down as needed; [tools/check.sh](tools/check.sh) says how to make
one. To do this at every push, run `git config core.hooksPath tools/hooks` once.
GitHub runs the full suite, with the tests on Windows and Linux, only for pull requests with the label `release`.
A maintainer can also start it by hand for a branch.

### Tested with

| | macOS | Windows | Linux |
|---|---|---|---|
| Ion Classic, Eos 3.2.1 | Yes | Yes | No |
| Apex, Eos 3.3.10 | Yes | Yes | No |
| ETCnomad 3.3.11, on the same computer | Yes, finding, connecting and reading | No | Only connecting |

On the consoles: finding them, connecting, reading, following changes, and writing with `Commander`. The automated tests
run on all three systems. Console search on Linux hasn't been tried with a real console. [DESIGN.md](DESIGN.md)
lists what else hasn't been tested. Try anything that writes on a copy of a show first.

## License

MIT, copyright (c) 2026 Proactive LLC: see [LICENSE](LICENSE). EosSyncLib has its own MIT license, in
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). An app that ships EosSyncKit must include both.

Developed by MTLightingDev.
