// What Eos says changed on the console (/eos/out/notify/...), taken apart.
#pragma once
#include "message.h"
#include "number.h"

#include <EosSyncLib.h>

#include <optional>
#include <vector>

namespace eossynckit {

struct Change
{
  struct Range
  {
    Number first, last;
  };
  EosTarget::EnumEosTargetType type = EosTarget::EOS_TARGET_INVALID;
  int list = 0;               // for cues and events
  std::vector<Range> ranges;  // empty: read the whole list again. A range can hold new and deleted targets
};

std::optional<Change> parseChange(const Message& m);

}  // namespace eossynckit
