#include "eossynckit/features.h"

#include "eossynckit/session.h"

namespace eossynckit::features {

const std::vector<Fact>& all()
{
  // When a new version has been tried, add it to `works` or `missing`. Change `since` only on evidence.
  static const std::vector<Fact> facts = {
      {Feature::ManyRequests, "many-requests", "3.3.10", false, {"3.3.10", "3.3.11"}, {},
       "A precaution: 3.3.10 fixed a hang under a stream of level changes (EOS-58628). Reading was never seen to cause one"},
      {Feature::ShowPath, "show-path", "3.3.5", false, {"3.3.5", "3.3.10", "3.3.11"}, {}, "Seen. Nothing is known about older versions"},
      {Feature::Events, "events", "3.3.10", true, {"3.3.10", "3.3.11"}, {"3.3.5"}, "Seen, and ETC's release notes (EOS-58340)"},
      {Feature::EventDetails, "event-details", "3.3.11", true, {"3.3.11"}, {"3.3.5", "3.3.10"}, "Seen, and ETC's release notes (EOS-58899)"},
  };
  return facts;
}

Support supports(Feature feature, const std::string& version)
{
  if (version.empty() || version[0] < '1' || version[0] > '9')
    return Support::Unknown;
  for (const Fact& f : all())
    if (f.feature == feature)
      return isAtLeast(version, f.since) ? Support::Yes : f.missingBefore ? Support::No : Support::Unknown;
  return Support::Unknown;
}

}  // namespace eossynckit::features
