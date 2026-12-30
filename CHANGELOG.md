# Changelog

## Unreleased

- Builds with MinGW 8.1, which comes with Qt 5.15 ([#27][27]).

## 1.0.0 (2026-12-29)

The first release. It uses EosSyncLib at commit `d5170d7`, unchanged. [README.md](README.md) describes each part, and
[DESIGN.md](DESIGN.md) what has and hasn't been tested.

### What it has

- **Connecting:** `Session` checks that it is talking to Eos, notices a dead connection and connects again, also without
  blocking the app ([#5][5]). It refuses to send anything but requests for data.
- **Reading:** `Reader` asks for many targets at once, and asks less when the console slows down. It says if a list is
  incomplete, changed while it was read, or if another show was loaded ([#2][2]). `features` says what can be read from each
  version of Eos ([#8][8]).
- **Following a show:** `ChangeTracker` names what to read again. `parseEvent` tells what happened on the console ([#6][6]),
  `showIdentity()` which show is open ([#7][7]), and `LiveShow` keeps EosSyncLib's own live copy.
- **Finding consoles:** `findConsoles` searches the network and tries the addresses it finds. `checkConsoles` asks which
  console is really there ([#25][25]).
- **Writing, in separate libraries:** `Commander` types commands, sets labels and saves ([#2][2]). `WriteAccess` sends any
  message ([#4][4]). An app that only reads doesn't link either.
- **Testing:** `testing::FakeConsole`, a stand-in console that can be taught more answers ([#4][4]).
- **Platforms:** macOS and Windows. Linux as best effort ([#10][10]). The console search can be built alone, without
  EosSyncLib ([#3][3]).

### Protection against bad or hostile network data

- Damaged packets are ignored with a warning, before EosSyncLib parses them ([#1][1]).
- Unfinished split replies are limited to 64 and to 4 MB in all ([#19][19]).
- The console search:
  - Accepts details only from an address that it asked ([#22][22]).
  - Leaves out addresses that can't be a console's. It doesn't connect to public ones, except on this computer's own
    networks ([#20][20]).
  - Limits how many addresses it keeps, how many connections it opens at once and how long it tries
    ([#20][20], [#21][21], [#23][23]).
  - Cleans control characters, invalid UTF-8 and text-direction characters from names and shows ([#24][24]).

### If you used a commit from before 1.0.0

- `addressFor` no longer falls back to the address that an answer came from: that is often another console in the same
  session ([#25][25]). `findConsoles` still can, if nothing else explains the answer, and marks it `AddressCheck::Sender`.
- An address can be out of date or shared. Check `isUncertain(console)` before connecting, ideally after `checkConsoles`
  ([#25][25]).
- `findConsoles` can take up to about 3 seconds longer than the time given, to try the addresses. Keep it off the UI thread.
- `findConsoles` keeps up to 32 addresses for each console. Its new last argument sets another number.
- `consolesFrom` can return a console with an empty `ip`. `findConsoles` leaves those out.
- `FoundConsole` has new members at its end: `senders`, `reachable` and `check`.

[1]: https://github.com/MTLightingDev/EosSyncKit/pull/1
[2]: https://github.com/MTLightingDev/EosSyncKit/pull/2
[3]: https://github.com/MTLightingDev/EosSyncKit/pull/3
[4]: https://github.com/MTLightingDev/EosSyncKit/pull/4
[5]: https://github.com/MTLightingDev/EosSyncKit/pull/5
[6]: https://github.com/MTLightingDev/EosSyncKit/pull/6
[7]: https://github.com/MTLightingDev/EosSyncKit/pull/7
[8]: https://github.com/MTLightingDev/EosSyncKit/pull/8
[10]: https://github.com/MTLightingDev/EosSyncKit/pull/10
[19]: https://github.com/MTLightingDev/EosSyncKit/pull/19
[20]: https://github.com/MTLightingDev/EosSyncKit/pull/20
[21]: https://github.com/MTLightingDev/EosSyncKit/pull/21
[22]: https://github.com/MTLightingDev/EosSyncKit/pull/22
[23]: https://github.com/MTLightingDev/EosSyncKit/pull/23
[24]: https://github.com/MTLightingDev/EosSyncKit/pull/24
[25]: https://github.com/MTLightingDev/EosSyncKit/pull/25
[27]: https://github.com/MTLightingDev/EosSyncKit/issues/27
