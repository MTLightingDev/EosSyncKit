// Lets EosSyncLib's EosTimer.cpp build on Linux: the two Mac clock functions it uses. Only EosSyncLib sees this file.
#pragma once
#include <stdint.h>
#include <time.h>

struct mach_timebase_info_data_t
{
  uint32_t numer, denom;
};

inline int mach_timebase_info(mach_timebase_info_data_t* info)
{
  info->numer = info->denom = 1;  // the time below is in nanoseconds already
  return 0;
}

inline uint64_t mach_absolute_time()
{
  timespec t{};
  clock_gettime(CLOCK_MONOTONIC, &t);
  return static_cast<uint64_t>(t.tv_sec) * 1000000000u + static_cast<uint64_t>(t.tv_nsec);
}
