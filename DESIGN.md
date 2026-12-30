# Design

## Goals
- One tested base for apps that read from Eos, first of all Lighting Song Library Manager.
- EosSyncLib stays as released. Its own code is preferred wherever it works.
- An app that only reads can't change a show by accident.

**Not goals:** song or cue rules, show files, user interface.

## How it works

```
app ── Reader, ChangeTracker, parseChange, LiveShow, Commander
          │
       Session        whole messages, health checks, reconnecting, read-only rule
          │
       Connection     EosSyncLib's EosTcp and OSCStream
```

`LiveShow` runs EosSyncLib's `EosSyncData` against a stand-in socket, so one connection serves it and everything else.

## Decisions (2026-12-26)
1. **Connection built on `EosTcp` and `OSCStream`, not the `EosSyncLib` class.** That class drops every message it doesn't
   use itself. This way all messages and both framings are available without a patch.
2. **`Reader` instead of the sync for speed.** EosSyncLib reads one target after another. `Reader` has several requests
   waiting (see 8), never more than 100, and only 1 before Eos 3.3.10 or if the version is unknown, as a precaution.
3. **Writing is a separate library,** and `Session::send` refuses anything but requests for data.
4. **EosSyncLib is downloaded at a fixed commit,** so a build doesn't change by itself.
5. **`LiveShow` overrides `EosOsc::SendPacket`,** to take EosSyncLib's packets before they are framed. Before #15 the original
   also logged a packet using its framed length and read past its end. Found with AddressSanitizer at commit 0c4453b; fixed by
   #15, merged 2026-12-29.
6. **No C or Swift interface here for now.** Swift can't use `Session` directly (checked with Swift 6.4), so Glow Tape has
   a small C interface of its own for the parts it uses. A shared one can wait for a second Swift app.
7. **Open source, MIT, copyright Proactive LLC,** developer credit MTLightingDev. EosSyncLib is MIT too, so nothing
   conflicts.
8. **The number of waiting requests follows a ping on the same connection.** A fixed 100 gave no more speed than about 5
   to 10, and made everything else on the connection wait. See `docs/CHANGES-ON-THE-CONSOLE.md`.
9. **After a change, whole lists are read again.** Eos doesn't name every cue an edit affects, and working it out would mean
   guessing how Eos tracks.
10. **Packets are checked before EosSyncLib parses them** (`src/packet_check.h`). `OSCArgument` trusts a blob's length and
   that text has an end, so a damaged packet makes it read outside the packet and can crash the app. Such a message is
   ignored, with a warning in the log. Found with random damage at commit 0c4453b, still there at d5170d7; not reported
   upstream yet.
11. **A read stops when another show is loaded,** and waits until the replies about the old one have passed, so the next read
    can't take them for its own. A read that gets no answer at all is tried twice, because the one reply that says how
    many there are can be lost. Both were first written in Glow Tape.
12. **`Commander` has a function for each kind of write** (labels, save, undo, Blind), taken from Lighting Song Library
    Manager, and no way to send any other message. A save presses Shift, so it always lets go again, even when cancelled. It
    refuses if the show was never saved, because Eos would open a window in front of the operator.
13. **`Commander::onWrite` runs before anything is sent.** If it throws, nothing is sent, so a journal that can't be written
    stops the run.
14. **Console search is a library of its own** (`EosSyncKit::discovery`) that must not use EosSyncLib, so that Linux apps such as
    Sound2Light can use it. The rest stays macOS and Windows until an app needs it: EosSyncLib's timer and network code would
    need Linux versions.

## Decisions (2026-12-28)
15. **Other libraries can write through `EosSyncKit::write_access`,** a target of its own with one function to send any
    message. `Session` still refuses, so an app that only reads can't change a show; a test checks that such an app doesn't
    link. The other choice was to make each library a friend of `Session`, which would tie the kit to them by name.
16. **The stand-in console is shared as `EosSyncKit::testing`,** off by default. A project teaches it more answers with
    `addAnswer`, so the kit doesn't have to know about everything Eos has.
17. **`beginConnect()` connects without waiting,** one step for each `tick()`. `connect()` goes through the same steps, so there
    is one version of them. Looking up the name and opening the connection get a short-lived thread: a lookup can't be
    done in steps, and on Windows each step of `EosTcp`'s own opening waits 10 ms or more. The thread shares nothing with the
    `Session` but its result, so a `Session` can go away at any time. Reconnecting still waits unless
    `waitWhenReconnecting` is false, so existing apps never see `State::Connecting`.
18. **`parseEvent` reports only what Eos says.** Eos names cue 0 when a cue is stopped or resumed, so the kit does too, and an app
    that wants the real cue remembers it. A relay's value is passed on without calling it on or off: in ETC's "Supported OSC
    Commands" and one table of the 3.3.10 manual 0 is on, in "Eos Integration via OSC" and another table of the same manual 0
    is off. A bump, relay or Live/Blind value other than 0 or 1 is ignored, not guessed. A loaded show without a file name is still
    reported, because missing it would be worse.
19. **`showIdentity()` keeps the show's name and its file apart.** Each save makes a new file with the date and time in its name, so
    only the name stays the same. Only that whole ending is taken off, and once, so a show called `Gala 2026-12-31` keeps its name.
    Eos reports a save without the date and may still name the old file for a moment, so the path stays empty until it names
    another, for about 5 s, and then what it says is taken as right. Asking for the path is an option, off by default: older
    Eos versions are otherwise asked only one thing at a time.
20. **One table says what can be read from each version** (`src/features.cpp`), with where each fact was seen. It answers "unknown"
    where nobody has looked, not "no". Newer versions than any tried count as having what the last one had. It is only about
    reading; what Eos can be told to do belongs with the code that tells it. `Reader`'s limit before 3.3.10 comes from it too.
21. **Linux builds everything, as best effort for servers.** This replaces the limit in 14; an app can still build only the search.
    EosSyncLib's Mac code is used unchanged, with the two things that Linux lacks beside it in `cmake/linux`: the Mac clock, and a
    way to send without SIGPIPE, which would end the app when Eos has gone. That is a flag on each send. Ignoring the signal
    is simpler, but would change it for the whole app.

## Tested (2026-12-26 on macOS, unless it says otherwise)
- All tests, against EosSyncLib 0c4453b, with #13, with #14, and with #12, #13 and #14 together.
- AddressSanitizer and UndefinedBehaviorSanitizer, with none and with all of the fixes.
- Windows: everything compiles with MinGW-w64. On GitHub, everything compiles with Visual Studio and all tests pass (2026-12-28).
- EosSyncLib d5170d7, which has #12, #14 and #15 but not #13 (2026-12-29): all tests, also with AddressSanitizer and
  UndefinedBehaviorSanitizer, and everything compiles for Windows with MinGW-w64. `eossynckit-compat` uses EosSyncLib's own
  code for #12 and #14, and the fallback for #13.
- Nomad 3.3.11.29 on the same Mac: connecting, the version, and reading one small cue list (13 cues) with `eossynckit-list-cues`.
- The same Nomad with a large show, through a test branch of Lighting Song Library Manager: 2,755 rows (cue lists, event
  lists, cues, events) were the same as the app's own reader gave, in 17.1 s against 18.4 s. A connection cut during a
  read, and one that went silent, were both noticed.
- The same Nomad, changes: 51 edits in scratch lists. What `ChangeTracker` named covered every difference;
  EosSyncLib's own copy was wrong after 33 of them. `LiveShow` corrected a cue's timecode about half a second after its event
  was changed or deleted.
- The same Nomad, slowed down because macOS holds back apps in the background (ping about 80 ms instead of 18): reading
  247 cue lists made the slowest ping 0.9 s with adaptive pacing and 5.0 s with a fixed 100, in 14.7 s against 13.5 s.
- Built against Lighting Song Library Manager's patched copy of EosSyncLib as well: all tests pass, so the app can move to the kit
  first and drop its copy later.
- Glow Tape's own tests, with its two workarounds removed.
- Console search found Nomad on the same Mac.
- Live consoles, from macOS and from Windows, tested by the developer (recorded 2026-12-28): an Ion Classic with Eos 3.2.1 and an
  Apex with Eos 3.3.10. Finding the console, connecting, reading and following changes, and writing with `Commander`
  (commands, labels, save, undo and Blind).
- The whole console search against a stand-in on the same Mac, reached directly and over the network (2026-12-28).

- `write_access` and the shared stand-in console: only against the stand-in, on macOS, also from a separate project
  (2026-12-28).
- Connecting without waiting, on macOS against the stand-in and an address that nobody has: the slowest `tick(0)` took 0.1 ms
  (2026-12-28).
- `parseEvent` with real messages from Nomad 3.3.11.29, recorded earlier: cues fired, stopped and resumed, the show loaded, saved and
  cleared, and Live and Blind (2026-12-28).
- `parseEvent` listening to the same Nomad: a macro fired, a submaster bump pressed and let go, and switching between Live and Blind
  (2026-12-28).
- Connecting and reconnecting without waiting, with the same Nomad on the same Mac, closed and opened again: the slowest `tick(0)`
  took 0.11 ms (2026-12-28).
- `showIdentity()` with the same Nomad: a first save, another save, saving as a name that ends in a date, loading, clearing, and
  Nomad closed and opened again. The name and file were right each time, with the file about 25 ms after a save (2026-12-28).
- Linux: Ubuntu 24.04 on ARM, in a virtual machine on a Mac. All tests pass with GCC 13 and Clang 18, with AddressSanitizer,
  UndefinedBehaviorSanitizer and ThreadSanitizer, and the whole console search against a stand-in. With GCC, AddressSanitizer needs
  `ASAN_OPTIONS=detect_stack_use_after_return=0`, or the unit tests take minutes. It also connected to Nomad 3.3.11.29 on that Mac and
  read an empty cue list (2026-12-28).
- Windows with real Eos, tested by the developer (recorded 2026-12-28): finding the console, connecting, reading a large show,
  pulling the network cable, reconnecting, and loading another show.
- 1.0.0 (`bd3fecd`, 2026-12-29): all tests on Windows with Visual Studio 2022 (x64) and MinGW, on macOS, and on Ubuntu 24.04 on
  ARM, including the new tests of the address limit (the default, higher and lower limits, the last of 50 addresses chosen, and
  the time each one gets). A separate CMake project built against the kit and ran.

## Not tested yet
- Whether Eos uses the same date and time, and "(untitled)" for a show that was never saved, in every language and version. Seen
  only on 3.3.11 in English. With another word, `showIdentity()` gives it as the show's name, without a file.
- Reading from Eos versions other than 3.2.1, 3.3.5, 3.3.10 and 3.3.11. For 3.2.1, whether it gives the show's path.
- `parseEvent` with a real relay event, and whether 0 means on or off. The unit tests use the form ETC documents.
- Connecting without waiting with a real console over a network.
- `write_access` with real Eos. It sends the same way as `Commander`, which has been.
- Whether Eos gives the show's name again after another show is loaded. `Session::showName` also takes it from the notice.
- With real Eos: long macro text and loading another show during a read. The stand-in console covers both.
- Adaptive pacing on a console that is busy running a show, and `maxPerSecond` on an old one. The right limit isn't known.
- Linux with a console, on an Intel or AMD computer, and with a real show. Console search from Linux with real Eos.
