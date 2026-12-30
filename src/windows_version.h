// Include this before anything else, also before the standard library.
// Older MinGW, such as the 8.1 that comes with Qt 5.15, assumes Windows XP unless told otherwise, and then hides network
// functions that are needed here. An app's own setting is left alone; it has to be at least 0x0600.
#pragma once
#if defined(__MINGW32__) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0601  // Windows 7
#endif
