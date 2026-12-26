// Tests of EosSyncLib itself, one for each behaviour that has a fallback.
#pragma once
namespace eossynckit::compat {
bool nativeJoinsLongReplies();
bool nativeReportsPeerAddress();
bool peerAddressHasFallback();
}
