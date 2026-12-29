#include "detail.hpp"
#include <algorithm>
#include <dugite/dugite.hpp>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace dugite::detail {
namespace {
// UTF-8 lead and continuation ranges (RFC 3629).
constexpr unsigned sextet_bits = 6;
constexpr unsigned six_mask = 63;
constexpr unsigned sextet_base = 64;
constexpr unsigned continuation = 128;
constexpr unsigned f4_upper = 143;
constexpr unsigned f0_lower = 144;
constexpr unsigned ed_upper = 159;
constexpr unsigned e0_lower = 160;
constexpr unsigned continuation_max = 191;
constexpr unsigned two_prefix = 192;
constexpr unsigned first_lead = 194;
constexpr unsigned three_prefix = 224;
constexpr unsigned four_prefix = 240;
constexpr unsigned last_lead = 244;
constexpr unsigned three_byte_min = 2048;
constexpr unsigned supplementary = 65536;
constexpr unsigned replacement = 0xfffd;
constexpr unsigned prefix_mask = 0xc0;
// Byte and UTF-16 fields.
constexpr unsigned byte_bits = 8;
constexpr unsigned surrogate_bits = 10;
constexpr unsigned ascii_mask = 127;
constexpr unsigned surrogate_lead = 237;
constexpr unsigned byte_mask = 255;
constexpr unsigned surrogate_mask = 1023;
constexpr unsigned surrogate_base = 1024;
constexpr unsigned bmp_max = 65535;
constexpr unsigned byte_base = 256u;
constexpr unsigned high_first = 0xd800;
constexpr unsigned low_first = 0xdc00;
constexpr unsigned low_last = 0xdfff;
constexpr unsigned high_last = 0xdbff;
constexpr unsigned surrogate_prefix_mask = 0xfc;
constexpr unsigned high_prefix = 0xd8;

void append_utf8(std::string& dest, unsigned cp) {
  if (cp < continuation) {
    dest += static_cast<char>(cp);
    return;
  }
  int count = cp < three_byte_min ? 1 : cp < supplementary ? 2 : 3;
  unsigned prefix = count == 1 ? two_prefix : count == 2 ? three_prefix : four_prefix;
  dest += static_cast<char>(prefix | (cp >> (sextet_bits * count)));
  while (count)
    dest += static_cast<char>(continuation | ((cp >> (sextet_bits * --count)) & six_mask));
}

unsigned next(std::string_view& s) {
  auto first = static_cast<unsigned char>(s.front());
  s.remove_prefix(1);
  if (first < continuation) return first;
  if (first < first_lead || first > last_lead) return replacement;
  int count = first < three_prefix ? 1 : first < four_prefix ? 2 : 3;
  unsigned cp = first & (six_mask >> count);
  unsigned lo = first == three_prefix ? e0_lower : first == four_prefix ? f0_lower : continuation;
  unsigned hi = first == surrogate_lead ? ed_upper
                : first == last_lead    ? f4_upper
                                        : continuation_max;
  while (count--) {
    if (s.empty()) return replacement;
    auto b = static_cast<unsigned char>(s.front());
    if (b < lo || b > hi) return replacement;
    s.remove_prefix(1);
    cp = cp * sextet_base + (b & six_mask);
    lo = continuation;
    hi = continuation_max;
  }
  return cp;
}

// Skip whole blocks of ASCII. The remainder is left for the caller.
std::size_t ascii_blocks(std::string_view data) {
  constexpr std::uint64_t high_bits = 0x8080808080808080;
  std::array<std::uint64_t, 4> block{};
  std::size_t done = 0;
  for (; data.size() - done >= sizeof block; done += sizeof block) {
    std::memcpy(block.data(), data.substr(done).data(), sizeof block);
    const auto [a, b, c, d] = block;
    if ((a | b | c | d) & high_bits) break;
  }
  return done;
}

// Length of the leading bytes that are already valid UTF-8.
std::size_t valid_utf8(std::string_view data) {
  constexpr std::string_view encoded_replacement = "\xef\xbf\xbd";
  constexpr int attempts_per_block = 32;
  auto rest = data;
  while (!rest.empty()) {
    rest.remove_prefix(ascii_blocks(rest));
    for (int i = 0; i < attempts_per_block && !rest.empty(); ++i) {
      const auto before = rest;
      // A genuine U+FFFD is valid. Any other replacement marks malformed input.
      if (next(rest) == replacement && !before.starts_with(encoded_replacement))
        return data.size() - before.size();
    }
  }
  return data.size();
}

std::string radix(std::string_view data, bool input, bool hex, bool url) {
  std::string_view alphabet =
      hex   ? "0123456789abcdef"
      : url ? "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"
            : "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  const unsigned bits = hex ? 4 : sextet_bits;
  unsigned pending = 0;
  unsigned acc = 0;
  std::string out;
  for (unsigned char c : data) {
    if (input) {
      if (c == '=') break;
      if (hex) c = static_cast<unsigned char>(std::tolower(c));
      if (c == '-' || c == '+') c = url ? '-' : '+';
      if (c == '_' || c == '/') c = url ? '_' : '/';
      auto digit = alphabet.find(static_cast<char>(c));
      if (digit == alphabet.npos) {
        if (hex) break;
        continue;
      }
      acc = (acc << bits) | static_cast<unsigned>(digit);
      pending += bits;
      if (pending >= byte_bits) out += static_cast<char>(acc >> (pending -= byte_bits));
    } else {
      acc = (acc << byte_bits) | c;
      pending += byte_bits;
      while (pending >= bits) out += alphabet.at((acc >> (pending -= bits)) & (alphabet.size() - 1));
    }
  }
  if (!input && pending) {
    out += alphabet.at((acc << (bits - pending)) & (alphabet.size() - 1));
    if (!url)
      while (out.size() % 4) out += '=';
  }
  return out;
}
}  // namespace

std::string encode(std::string_view data, Encoding encoding, bool input) {
  if (encoding == Encoding::buffer) return std::string(data);
  if (encoding == Encoding::hex || encoding == Encoding::base64 || encoding == Encoding::base64url)
    return radix(data, input, encoding == Encoding::hex, encoding == Encoding::base64url);
  const bool wide = encoding == Encoding::utf16le;
  const bool utf = encoding == Encoding::utf8;
  std::string out;
  out.reserve(data.size());
  auto unit = [&](unsigned cp) {
    out += static_cast<char>(cp & byte_mask);
    if (wide) out += static_cast<char>(cp >> byte_bits);
  };
  auto read16 = [&] {
    return static_cast<unsigned char>(data.at(0)) + byte_base * static_cast<unsigned char>(data.at(1));
  };
  while (!data.empty()) {
    if (utf) {
      const auto valid = valid_utf8(data);
      out.append(data.substr(0, valid));
      data.remove_prefix(valid);
      if (!data.empty()) append_utf8(out, next(data));
    } else if (input) {
      auto cp = next(data);
      if (cp > bmp_max) {
        cp -= supplementary;
        unit(high_first + (cp >> surrogate_bits));
        cp = low_first + (cp & surrogate_mask);
      }
      unit(cp);
    } else if (wide) {
      if (data.size() < 2) break;
      auto cp = read16();
      data.remove_prefix(2);
      if (cp >= high_first && cp <= low_last) {
        if (cp <= high_last && data.size() >= 2 && read16() >= low_first && read16() <= low_last) {
          cp = supplementary + (cp - high_first) * surrogate_base + read16() - low_first;
          data.remove_prefix(2);
        } else
          cp = replacement;
      }
      append_utf8(out, cp);
    } else {
      append_utf8(out, data.front() & (encoding == Encoding::ascii ? ascii_mask : byte_mask));
      data.remove_prefix(1);
    }
  }
  return out;
}

std::string transcode(std::string data, Encoding encoding, bool input) {
  if (encoding == Encoding::buffer) return data;
  if (encoding == Encoding::utf8 && valid_utf8(data) == data.size()) return data;
  return encode(data, encoding, input);
}

// StringDecoder completes any pending unit or pair before examining fresh bytes.
// An odd tail buffers just its last byte, even after a complete high surrogate.
std::size_t utf16_pending(std::size_t pending, std::string_view chunk) {
  if (pending) {
    const auto needed = pending == 1 ? 1 : 4 - pending;
    if (chunk.size() < needed) return pending + chunk.size();
    chunk.remove_prefix(needed);
  }
  if (chunk.size() % 2) return 1;
  return !chunk.empty() && (chunk.back() & surrogate_prefix_mask) == high_prefix ? 2 : 0;
}

// Node truncates a decoded chunk by UTF-16 code units using the remaining byte
// budget. A native UTF-8 string cannot represent an isolated surrogate.
std::string limited_output(std::string_view data, Encoding encoding, std::size_t limit,
                           std::size_t previous, std::optional<std::size_t> pending) {
  if (encoding == Encoding::buffer) return std::string(data.substr(0, limit));
  if (encoding == Encoding::utf16le) {
    const auto held = pending ? *pending : utf16_pending(0, data.substr(0, previous));
    const auto emitted = previous - held;
    // Slice once before converting to UTF-8 so a pair split across chunks survives.
    const auto units = std::min(data.size() / 2, emitted / 2 + (limit - emitted));
    return encode(data.substr(0, units * 2), encoding, false);
  }
  // Include any incomplete code unit retained by the preceding decoder chunk.
  if (encoding == Encoding::utf8) {
    while (previous && previous < data.size() && (data.at(previous) & prefix_mask) == continuation)
      --previous;
  } else if (encoding == Encoding::base64 || encoding == Encoding::base64url) {
    previous -= previous % 3;
  }
  auto prefix = encode(data.substr(0, previous), encoding, false);
  auto decoded = encode(data.substr(previous), encoding, false);
  limit -= previous;
  std::string_view rest(decoded);
  while (limit && !rest.empty()) {
    auto cp = next(rest);
    if (cp > bmp_max && --limit == 0) {
      decoded.resize(decoded.size() - rest.size() - 4);
      append_utf8(decoded, replacement);
      return prefix + decoded;
    }
    --limit;
  }
  decoded.resize(decoded.size() - rest.size());
  return prefix + decoded;
}
}  // namespace dugite::detail
