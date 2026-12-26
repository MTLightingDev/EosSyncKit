// A cue, macro or other target number. Eos allows three decimals, so it is kept in thousandths and never as a float.
#pragma once
#include <cstdint>
#include <optional>
#include <string>

namespace eossynckit {

struct Number
{
  int64_t thousandths = 0;

  Number() = default;
  explicit Number(int64_t t) : thousandths(t) {}
  static Number whole(int64_t n) { return Number(n * 1000); }
  static std::optional<Number> parse(const std::string& text);  // "12", "12.5", ".5"
  std::string str() const;                                      // "12.5", never "12.500"

  bool operator==(const Number& o) const { return thousandths == o.thousandths; }
  bool operator!=(const Number& o) const { return thousandths != o.thousandths; }
  bool operator<(const Number& o) const { return thousandths < o.thousandths; }
  bool operator<=(const Number& o) const { return thousandths <= o.thousandths; }
};

}  // namespace eossynckit
