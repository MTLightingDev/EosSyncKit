// Fixes that EosSyncLib may not have yet.
//
// EosSyncKit builds on EosSyncLib as released. Where a fix is waiting upstream, EosSyncKit brings a fallback and finds
// out by itself whether it is needed: once a fix is part of EosSyncLib, EosSyncLib's own code is used and the fallback
// is left alone. Nothing depends on version numbers, because EosSyncLib has none.
//
// Two kinds of difference are handled, and docs/COMPATIBILITY.md shows how to add either:
//   behaviour  the same code gives a different result: a small test runs once, the first time it matters
//   API        a name or function exists or not: the compiler decides
#pragma once
#include <EosSyncLib.h>

#include <functional>
#include <string>
#include <type_traits>
#include <vector>

namespace eossynckit::compat {

enum class Provider
{
  Native,   // EosSyncLib's own code
  Fallback  // EosSyncKit's
};

enum class Preference
{
  Automatic,  // EosSyncLib if its code works, else the fallback
  Native,
  Fallback
};

struct Feature
{
  std::string id, summary, upstream;  // upstream: the pull request or issue
  std::function<bool()> nativeWorks;  // tests EosSyncLib itself. No console or outside network. Must not throw
  bool hasFallback = true;            // false where only the native code exists, such as on another system
};

struct Status
{
  Feature feature;
  bool nativeWorks = false;
  Preference preference = Preference::Automatic;
  Provider provider = Provider::Native;
};

// The features EosSyncKit knows.
inline constexpr const char* kLongReplies = "long-list-replies";     // ETCLabs/EosSyncLib#13
inline constexpr const char* kAcceptAddress = "accept-peer-address";  // ETCLabs/EosSyncLib#14
inline constexpr const char* kStatusName = "status-uninitialized-name";  // ETCLabs/EosSyncLib#12

// Which code to use. The test runs at most once per program. Throws std::out_of_range for an unknown feature.
Provider provider(const std::string& id);
// Calls one or the other: auto x = choose(kMyFix, [] { return native(); }, [] { return fallback(); });
template <class N, class F>
auto choose(const std::string& id, N&& native, F&& fallback)
{
  return provider(id) == Provider::Native ? native() : fallback();
}

// For testing, or to work around a bad test. Affects objects made afterwards.
void prefer(const std::string& id, Preference p);
// Adds an app's own feature, or replaces one with the same id.
void add(Feature f);
std::vector<Status> report();
std::string reportText();

// ---- API differences ----

// EosSyncLib spells this SYNC_STATUS_UNINTIALIZED. #12 corrects it, which would break code that uses either name.
namespace detail {
template <class T, class = void>
struct Uninitialized
{
  static constexpr bool native = false;
  static constexpr auto value = T::SYNC_STATUS_UNINTIALIZED;
};
template <class T>
struct Uninitialized<T, std::void_t<decltype(T::SYNC_STATUS_UNINITIALIZED)>>
{
  static constexpr bool native = true;
  static constexpr auto value = T::SYNC_STATUS_UNINITIALIZED;
};
}  // namespace detail
inline constexpr EosSyncStatus::EnumSyncStatus kSyncUninitialized = detail::Uninitialized<EosSyncStatus>::value;

}  // namespace eossynckit::compat
