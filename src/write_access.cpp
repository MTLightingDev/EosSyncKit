#include "eossynckit/write_access.h"

namespace eossynckit {

bool WriteAccess::send(const std::vector<Message>& messages) { return m_S.sendUnchecked(messages); }

}  // namespace eossynckit
