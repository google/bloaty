// Copyright 2016 Google Inc. All Rights Reserved.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#ifndef BLOATY_UTIL_H_
#define BLOATY_UTIL_H_

#include <array>
#include <cassert>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <vector>

namespace bloaty {

class Error : public std::runtime_error {
 public:
  Error(const char* msg, const char* file, int line)
      : std::runtime_error(msg), file_(file), line_(line) {}

  // TODO(haberman): add these to Bloaty's error message when verbose is
  // enabled.
  const char* file() const { return file_; }
  int line() const { return line_; }

 private:
  const char* file_;
  int line_;
};

// Throwing emits a lot of code, so we do it out-of-line.
[[noreturn]] void Throw(const char* str, int line);

#define THROW(msg) Throw(msg, __LINE__)
#define THROWF(...) Throw(::bloaty::Substitute(__VA_ARGS__).c_str(), __LINE__)
#define WARN(...)                                                       \
  if (verbose_level > 0) {                                              \
    printf("WARNING: %s\n", ::bloaty::Substitute(__VA_ARGS__).c_str()); \
  }

#if !defined(_MSC_VER)
#define BLOATY_UNREACHABLE() \
  do {                       \
    assert(false);           \
    __builtin_unreachable(); \
  } while (0)
#else
#define BLOATY_UNREACHABLE() \
  do {                       \
    assert(false);           \
    __assume(0);             \
  } while (0)
#endif

#ifdef NDEBUG
// Prevent "unused variable" warnings.
#define BLOATY_ASSERT(expr) \
  do {                      \
  } while (false && (expr))
#else
#define BLOATY_ASSERT(expr) assert(expr)
#endif

namespace internal {

void InvalidSubstituteFormatString();

template <size_t NumArgs>
struct SubstituteFormatString {
  std::string_view sv;

  template <size_t N>
  consteval SubstituteFormatString(const char (&s)[N]) : sv(s, N - 1) {
    for (size_t i = 0; i < sv.size(); ++i) {
      if (sv[i] != '$') {
        continue;
      }
      if (i + 1 >= sv.size()) {
        InvalidSubstituteFormatString();
      }
      char next = sv[++i];
      if (next == '$') {
        continue;
      }
      if (next < '0' || next > '9' ||
          static_cast<size_t>(next - '0') >= NumArgs) {
        InvalidSubstituteFormatString();
      }
    }
  }
};

class SubstituteArg {
 public:
  SubstituteArg(const char* value) : piece_(value ? value : "") {}
  SubstituteArg(const std::string& value) : piece_(value) {}
  SubstituteArg(std::string_view value) : piece_(value) {}
  SubstituteArg(char value) {
    scratch_[0] = value;
    piece_ = std::string_view(scratch_.data(), 1);
  }
  SubstituteArg(const void*) = delete;
  SubstituteArg(bool value) : piece_(value ? "true" : "false") {}
  SubstituteArg(int value) { FormatInt(value); }
  SubstituteArg(unsigned int value) { FormatInt(value); }
  SubstituteArg(long value) { FormatInt(value); }
  SubstituteArg(unsigned long value) { FormatInt(value); }
  SubstituteArg(long long value) { FormatInt(value); }
  SubstituteArg(unsigned long long value) { FormatInt(value); }

  SubstituteArg(const SubstituteArg&) = delete;
  SubstituteArg& operator=(const SubstituteArg&) = delete;

  std::string_view piece() const { return piece_; }

 private:
  template <typename T>
  void FormatInt(T value) {
    auto result = std::to_chars(scratch_.data(),
                                scratch_.data() + scratch_.size(), value);
    BLOATY_ASSERT(result.ec == std::errc{});
    piece_ = std::string_view(
        scratch_.data(), static_cast<size_t>(result.ptr - scratch_.data()));
  }

  std::string_view piece_;
  std::array<char, 32> scratch_;
};

std::string SubstituteImpl(std::string_view format,
                           std::span<const SubstituteArg> args);

}  // namespace internal

template <typename... Args>
std::string Substitute(
    std::type_identity_t<internal::SubstituteFormatString<sizeof...(Args)>>
        format,
    const Args&... args) {
  static_assert(sizeof...(Args) <= 10,
                "Substitute supports at most 10 arguments ($0..$9)");
  if constexpr (sizeof...(Args) == 0) {
    return internal::SubstituteImpl(format.sv, {});
  } else {
    const std::array<internal::SubstituteArg, sizeof...(Args)> arg_array = {
        {internal::SubstituteArg(args)...}};
    return internal::SubstituteImpl(format.sv, arg_array);
  }
}

#if defined(__has_builtin)
#if __has_builtin(__builtin_add_overflow) && \
    __has_builtin(__builtin_mul_overflow)
#define BLOATY_HAVE_OVERFLOW_BUILTINS 1
#endif
#endif

inline uint64_t CheckedAdd(uint64_t a, uint64_t b) {
#ifdef BLOATY_HAVE_OVERFLOW_BUILTINS
  uint64_t c;
  if (__builtin_add_overflow(a, b, &c)) {
    THROW("integer overflow in addition");
  }
  return c;
#else
  if (b > std::numeric_limits<uint64_t>::max() - a) {
    THROW("integer overflow in addition");
  }
  return a + b;
#endif
}

template <class T>
std::enable_if_t<std::is_signed_v<T> && std::is_integral_v<T>, void> CheckedAdd(
    T* accum, std::type_identity_t<T> val) {
#ifdef BLOATY_HAVE_OVERFLOW_BUILTINS
  if (__builtin_add_overflow(*accum, val, accum)) {
    THROW("integer overflow");
  }
#else
  bool safe = *accum < 0 ? (val >= std::numeric_limits<T>::min() - *accum)
                         : (val <= std::numeric_limits<T>::max() - *accum);
  if (!safe) {
    THROW("integer overflow");
  }
  *accum += val;
#endif
}

inline uint64_t CheckedMul(uint64_t a, uint64_t b) {
#ifdef BLOATY_HAVE_OVERFLOW_BUILTINS
  uint64_t c;
  if (__builtin_mul_overflow(a, b, &c)) {
    THROW("integer overflow in multiply");
  }
  return c;
#else
  if (a != 0 && b > std::numeric_limits<uint64_t>::max() / a) {
    THROW("integer overflow in multiply");
  }
  return a * b;
#endif
}

#undef BLOATY_HAVE_OVERFLOW_BUILTINS

// Offsets and sizes come from 64-bit file fields: take them as uint64_t so
// that a 32-bit size_t cannot truncate them before the bounds check.
inline std::string_view StrictSubstr(std::string_view data, uint64_t off,
                                     uint64_t n) {
  uint64_t end = CheckedAdd(off, n);
  if (end > data.size()) {
    THROW("region out-of-bounds");
  }
  return data.substr(static_cast<size_t>(off), static_cast<size_t>(n));
}

inline std::string_view StrictSubstr(std::string_view data, uint64_t off) {
  if (off > data.size()) {
    THROW("region out-of-bounds");
  }
  return data.substr(static_cast<size_t>(off));
}

inline size_t AlignUp(size_t offset, size_t granularity) {
  // Granularity must be a power of two.
  BLOATY_ASSERT((granularity & (granularity - 1)) == 0);
  return (offset + granularity - 1) & ~(granularity - 1);
}

inline uint64_t CheckedAlignUp(uint64_t offset, uint64_t granularity) {
  // Granularity must be a power of two.
  BLOATY_ASSERT(granularity > 0 && (granularity & (granularity - 1)) == 0);
  return CheckedAdd(offset, granularity - 1) & ~(granularity - 1);
}

// Endianness utilities ////////////////////////////////////////////////////////

enum class Endian { kBig, kLittle };

inline Endian GetMachineEndian() {
  int x = 1;
  return *(char*)&x == 1 ? Endian::kLittle : Endian::kBig;
}

// Generic algorithm for byte-swapping an integer of arbitrary size.
//
// With modern GCC/Clang this optimizes to a "bswap" instruction.
template <size_t N, class T>
constexpr T _BS(T val) {
  if constexpr (N == 1) {
    return val & 0xff;
  } else {
    size_t bits = 8 * (N / 2);
    return (_BS<N / 2>(val) << bits) | _BS<N / 2>(val >> bits);
  }
};

// Byte swaps the given integer, and returns the byte-swapped value.
template <class T>
constexpr T ByteSwap(T val) {
  using Unsigned = std::make_unsigned_t<T>;
  return static_cast<T>(_BS<sizeof(T)>(static_cast<Unsigned>(val)));
}

template <class T, size_t N = sizeof(T)>
T ReadFixed(std::string_view* data) {
  static_assert(N <= sizeof(T), "N too big for this data type");
  T val = 0;
  if (data->size() < N) {
    THROW("premature EOF reading fixed-length data");
  }
  memcpy(&val, data->data(), N);
  data->remove_prefix(N);
  return val;
}

template <class T>
T ReadEndian(std::string_view* data, Endian endian) {
  T val = ReadFixed<T>(data);
  return endian == GetMachineEndian() ? val : ByteSwap(val);
}

inline uint32_t ReadUint24(std::string_view* data, Endian endian) {
  if (data->size() < 3) {
    THROW("premature EOF reading fixed-length data");
  }
  const auto* p = reinterpret_cast<const unsigned char*>(data->data());
  uint32_t val =
      endian == Endian::kLittle
          ? (static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
             (static_cast<uint32_t>(p[2]) << 16))
          : ((static_cast<uint32_t>(p[0]) << 16) |
             (static_cast<uint32_t>(p[1]) << 8) | static_cast<uint32_t>(p[2]));
  data->remove_prefix(3);
  return val;
}

template <class T>
T ReadLittleEndian(std::string_view* data) {
  return ReadEndian<T>(data, Endian::kLittle);
}

template <class T>
T ReadBigEndian(std::string_view* data) {
  return ReadEndian<T>(data, Endian::kBig);
}

// General data reading  ///////////////////////////////////////////////////////

std::string_view ReadUntil(std::string_view* data, char c);

std::string_view ReadUntilConsuming(std::string_view* data, char c);

inline std::string_view ReadNullTerminated(std::string_view* data) {
  return ReadUntilConsuming(data, '\0');
}

inline std::string_view ReadBytes(uint64_t bytes, std::string_view* data) {
  if (data->size() < bytes) {
    THROW("premature EOF reading variable-length DWARF data");
  }
  std::string_view ret = data->substr(0, static_cast<size_t>(bytes));
  data->remove_prefix(static_cast<size_t>(bytes));
  return ret;
}

inline void RequireChar(std::string_view* data, char c) {
  if (data->empty() || data->front() != c) {
    THROWF("unexpected '$0', expected '$1'",
           data->empty() ? "EOF" : data->substr(0, 1), c);
  }
  data->remove_prefix(1);
}

inline void SkipBytes(uint64_t bytes, std::string_view* data) {
  ReadBytes(bytes, data);  // Discard result.
}

void SkipWhitespace(std::string_view* data);

std::string FixedWidthString(const std::string& input, size_t size);

// String utilities ////////////////////////////////////////////////////////////

// ASCII-only: avoids std::isspace's signed-char UB and locale dependence.
inline bool IsAsciiSpace(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' ||
         c == '\f';
}

template <typename T>
bool ParseInt(std::string_view str, T* out) {
  static_assert(std::is_integral_v<T> && !std::is_same_v<T, bool>);
  while (!str.empty() && IsAsciiSpace(str.front())) {
    str.remove_prefix(1);
  }
  while (!str.empty() && IsAsciiSpace(str.back())) {
    str.remove_suffix(1);
  }
  if (str.empty()) {
    return false;
  }
  if (str.front() == '+') {
    str.remove_prefix(1);
    if (str.empty() || str.front() < '0' || str.front() > '9') {
      return false;
    }
  }
  T val{};
  const char* begin = str.data();
  const char* end = begin + str.size();
  auto [ptr, ec] = std::from_chars(begin, end, val);
  if (ec != std::errc{} || ptr != end) {
    return false;
  }
  *out = val;
  return true;
}

inline std::vector<std::string> SplitString(std::string_view str, char delim) {
  std::vector<std::string> parts;
  size_t start = 0;
  while (true) {
    size_t pos = str.find(delim, start);
    if (pos == std::string_view::npos) {
      parts.emplace_back(str.substr(start));
      return parts;
    }
    parts.emplace_back(str.substr(start, pos - start));
    start = pos + 1;
  }
}

inline std::string JoinStrings(std::span<const std::string> parts,
                               std::string_view sep) {
  if (parts.empty()) {
    return {};
  }
  size_t total = sep.size() * (parts.size() - 1);
  for (const std::string& part : parts) {
    total += part.size();
  }
  std::string out;
  out.reserve(total);
  for (size_t i = 0; i < parts.size(); ++i) {
    if (i > 0) {
      out.append(sep);
    }
    out.append(parts[i]);
  }
  return out;
}

}  // namespace bloaty

#endif  // BLOATY_UTIL_H_
