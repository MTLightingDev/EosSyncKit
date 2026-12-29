// What an app can read from each version of Eos. Only reading: what Eos can be told to do isn't in here.
#pragma once
#include <string>
#include <vector>

namespace eossynckit::features {

enum class Feature
{
  ManyRequests,  // many requests may wait for an answer at once
  ShowPath,      // which file the show is in: SessionOptions::askShowFile
  Events,        // event lists and their events, with number, UID and label
  EventDetails,  // an event's time, date, trigger and action
};

enum class Support { Yes, No, Unknown };

struct Fact
{
  Feature feature;
  const char* name;
  const char* since;               // Yes from this version on, newer ones that nobody has tried included
  bool missingBefore;              // before that, true: No, false: Unknown
  std::vector<const char*> works;    // versions of real Eos where it was seen to work
  std::vector<const char*> missing;  // and where it was seen not to
  const char* source;
};

const std::vector<Fact>& all();  // one for each Feature, in their order

// `version` is what Session::version() gives. Unknown if that is empty: Eos didn't say. An app can still try something
// Unknown, but needs a time limit, because Eos doesn't answer what it doesn't know.
Support supports(Feature feature, const std::string& version);

}  // namespace eossynckit::features
