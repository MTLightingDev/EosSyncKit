#include "eossynckit/number.h"

namespace eossynckit {

std::optional<Number> Number::parse(const std::string& s)
{
  size_t i = 0;
  const bool negative = !s.empty() && s[0] == '-';
  if (negative)
    i++;
  int64_t value = 0;
  int digits = 0, decimals = -1;  // -1: no point yet
  for (; i < s.size(); i++)
  {
    if (s[i] == '.' && decimals < 0)
      decimals = 0;
    else if (s[i] >= '0' && s[i] <= '9')
    {
      if (decimals == 3)
      {
        if (s[i] != '0')
          return std::nullopt;  // more precise than Eos numbers can be
        continue;
      }
      if (++digits > 12)
        return std::nullopt;
      value = value * 10 + (s[i] - '0');
      if (decimals >= 0)
        decimals++;
    }
    else
      return std::nullopt;
  }
  if (!digits)
    return std::nullopt;
  for (int d = decimals < 0 ? 0 : decimals; d < 3; d++)
    value *= 10;
  return Number(negative ? -value : value);
}

std::string Number::str() const
{
  const int64_t t = thousandths < 0 ? -thousandths : thousandths;
  std::string out = (thousandths < 0 ? "-" : "") + std::to_string(t / 1000);
  if (t % 1000)
  {
    std::string d = std::to_string(1000 + t % 1000).substr(1);
    while (d.back() == '0')
      d.pop_back();
    out += "." + d;
  }
  return out;
}

}  // namespace eossynckit
