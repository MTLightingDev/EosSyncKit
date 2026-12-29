// Which show is open on the console, and in which file.
#pragma once
#include <string>

namespace eossynckit {

struct ShowIdentity
{
  enum class State
  {
    Unknown,     // Eos hasn't said yet
    Known,
    NeverSaved,  // a new show, without a name or file
  };
  State state = State::Unknown;
  std::string name;      // without the date and time that Eos adds to a file's name: the same after each save
  std::string fileName;  // such as "Main 2026-12-21 22-00-00.esf3d". Empty when path is
  std::string path;      // of that file on the console. Empty if Eos hasn't said, or not yet after a save

  bool operator==(const ShowIdentity& o) const { return state == o.state && name == o.name && fileName == o.fileName && path == o.path; }
  bool operator!=(const ShowIdentity& o) const { return !(*this == o); }
};

// "Main 2026-12-21 22-00-00" -> "Main". Takes off only a whole date and time at the end, once, so "Tour 2026" and
// "Gala 2026-12-31" stay as they are. For a name without ".esf3d".
std::string stripSaveTime(const std::string& text);

}  // namespace eossynckit
