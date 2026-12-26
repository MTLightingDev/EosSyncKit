// Decides how fast to ask. It knows nothing about the network, and is given the time, so that it can be tested.
//
// Eos answers one connection's messages in order and sends replies at a steady pace, so a ping on the same connection
// takes longer the more is waiting before it, and also when the console is busy. Keeping that delay short finds the
// right number of waiting requests by itself: more only makes the line longer, not faster.
#pragma once
#include "eossynckit/session.h"

#include <algorithm>

namespace eossynckit {

class Pacer
{
public:
  Pacer(double maxPerSecond, bool adaptive) : m_Adaptive(adaptive) { setMaxPerSecond(maxPerSecond); }
  void setMaxPerSecond(double n) { m_Max = std::max(0.0, n); }
  double maxPerSecond() const { return m_Max; }
  void reset() { *this = Pacer(m_Max, m_Adaptive); }

  // The fixed limit: may one more message go out now?
  bool maySend(Clock::time_point now) const { return m_Max <= 0 || now >= m_NextSend; }
  void sent(Clock::time_point now)
  {
    m_LastSent = now;
    if (m_Max > 0)
      m_NextSend = std::max(m_NextSend, now) + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1 / m_Max));
  }

  // Pings. While requests go out it asks often, otherwise every `idleMs`. One at a time.
  bool pingDue(Clock::time_point now, int idleMs) const
  {
    if (idleMs <= 0)
      return false;
    if (m_Pinged)
      return now - m_LastPing > kPingLost;  // or one lost reply would stop everything
    const bool active = m_Adaptive && now - m_LastSent < kActive;
    return now - m_LastPing >= (active ? std::min(kActivePing, Clock::duration(std::chrono::milliseconds(idleMs))) : std::chrono::milliseconds(idleMs));
  }
  void pinged(Clock::time_point now)
  {
    if (m_Pinged)
      m_Window = 1, m_Delay = 0;  // the last one never answered: start again, carefully
    m_Pinged = true, m_LastPing = now;
  }
  bool waiting() const { return m_Pinged; }
  // Was a ping answered that went out after `t` and after the last request?
  bool answeredSince(Clock::time_point t) const { return m_AnsweredPing > std::max(t, m_LastSent); }
  void answered(Clock::time_point now)
  {
    if (!m_Pinged)
      return;
    m_Pinged = false;
    m_AnsweredPing = m_LastPing;
    m_Delay = ms(now - m_LastPing);
    // The quickest it has been. The slower of two, because one ping can take from 0 to 30 ms on an idle console.
    const double two = std::max(m_Delay, m_Before);
    m_Usual = m_Usual < 0 ? m_Delay : std::min(m_Usual, two);
    m_Before = m_Delay;
    adjust(m_Delay);
    m_LastPing = now;
  }

  // Milliseconds. An unanswered ping counts for as long as it has waited.
  double delay(Clock::time_point now) const { return m_Pinged ? std::max(m_Delay, ms(now - m_LastPing)) : m_Delay; }
  double usual() const { return std::max(0.0, m_Usual); }
  double target() const { return std::clamp(3 * usual(), 100.0, 500.0); }
  Load load(Clock::time_point now) const
  {
    const double d = delay(now);
    return d >= std::max(1000.0, 2 * target()) ? Load::Overloaded : d > 1.5 * target() ? Load::Busy : Load::Normal;
  }

  // How many requests should be waiting for an answer now, at most `cap`. 0: wait a moment.
  int window(Clock::time_point now, int cap) const
  {
    if (!m_Adaptive)
      return cap;
    const double d = delay(now);
    if (m_Pinged && d > 2 * target())
      return 0;  // add nothing until it answers
    // One at a time and still slow: leave the console alone for as long as it took.
    if (m_Window <= 1 && d > target() && now - m_LastSent < std::chrono::milliseconds(static_cast<int>(std::min(d, 2000.0))))
      return 0;
    return std::min(cap, static_cast<int>(m_Window));
  }

private:
  static constexpr Clock::duration kActive = std::chrono::milliseconds(500), kActivePing = std::chrono::milliseconds(150),
                                   kPingLost = std::chrono::seconds(5);
  static double ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }
  void adjust(double d)
  {
    if (d > target())
      m_Window = std::max(1.0, m_Window * std::max(0.5, target() / d));
    else if (d < 0.7 * target())
      m_Window = std::min(100.0, m_Window * 1.5);
  }

  double m_Max = 0;
  bool m_Adaptive;
  Clock::time_point m_NextSend{}, m_LastSent{}, m_LastPing{}, m_AnsweredPing{};
  bool m_Pinged = false;
  double m_Delay = 0, m_Before = 0, m_Usual = -1, m_Window = 10;
};

}  // namespace eossynckit
