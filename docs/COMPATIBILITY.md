# Working with changing versions of EosSyncLib

EosSyncKit never patches EosSyncLib. For each fix that EosSyncLib lacks, it has a fallback and a way to find out whether
the fallback is needed. EosSyncLib has no version numbers, so what it can do is tested, not looked up.

| Difference | Decided by | Example |
|---|---|---|
| Same code, different result | A small test of EosSyncLib, run once when first needed | `long-list-replies` |
| A name or function exists or not | The compiler | `status-uninitialized-name` |

`compat::provider(id)` gives the decision and `compat::report()` lists them all. `compat::prefer(id, ...)` overrides one,
for testing or if a test turns out to be wrong; it affects objects made afterwards.

## The current fallbacks

- **`long-list-replies`:** joins split replies into one packet before EosSyncLib sees them (`src/packet_joiner.cpp`,
  used by `LiveShow`). The test gives EosSyncLib a split macro reply in memory. `Session` and `Reader` always join
  replies themselves, because apps want whole messages either way.
- **`accept-peer-address`:** another `EosTcpServer` (`src/server.cpp`). The test connects to EosSyncLib's server on
  127.0.0.1. On Windows EosSyncLib was always right, so there is no fallback.
- **`status-uninitialized-name`:** use `compat::kSyncUninitialized`.

On Linux, `cmake/EosSyncLib.cmake` also puts `cmake/linux/eossynclib_linux.h` in front of each EosSyncLib file, because EosSyncLib has
no Linux code. That isn't one of the fixes above: there is nothing to choose between until EosSyncLib supports Linux. Remove it then.

## Adding a fix that changes behaviour

1. Write the fallback using only EosSyncLib's public interface. Its classes are mostly virtual, so `EosTcp`,
   `EosTcpServer` and `EosOsc::SendPacket` can be replaced from outside.
2. Write a test of **EosSyncLib alone** that returns true only if its own code is right. It must not need a console or
   an outside network, must not throw, and should return false if it can't run. Test the whole fix: half of it may be
   merged.
3. Add both to `src/compat.cpp`, with the link to the pull request, and choose where the feature is used:

   ```cpp
   auto thing = compat::choose(compat::kMyFix, [] { return native(); }, [] { return fallback(); });
   ```
4. In `tests/test_compat.cpp`, check that Automatic and Fallback work, and that Native works exactly when the test says so.

An app can add a feature of its own with `compat::add({...})`.

## Adding a fix that changes the API

Let the compiler look for the new name inside a template, so that the missing one is never compiled:

```cpp
template <class Lib, class = void>
struct HasReadWindow : std::false_type {};
template <class Lib>
struct HasReadWindow<Lib, std::void_t<decltype(std::declval<Lib&>().SetReadWindow(1))>> : std::true_type {};

template <class Lib>
void setReadWindow(Lib& lib, int n)
{
  if constexpr (HasReadWindow<Lib>::value)
    lib.SetReadWindow(n);
  else
    fallbackReadWindow(lib, n);
}
```

Look for the name as it was **merged**, which can differ from the pull request.

## When a fix is merged

Nothing has to be done: the test passes and EosSyncLib's code takes over. `tools/check.sh --newest` runs all
tests against EosSyncLib's newest code and lists the fallbacks still in use. `.github/workflows/upstream.yml` does the same for each
release, and shows a warning when a fallback is no longer needed. Then:

1. Move `EOSSYNCKIT_EOSSYNCLIB_TAG` to a commit with the fix and run the tests.
2. Keep the fallback while apps may use an older EosSyncLib. Remove it when that commit becomes the oldest supported.

If a fix is refused, nothing changes: the fallback stays.
