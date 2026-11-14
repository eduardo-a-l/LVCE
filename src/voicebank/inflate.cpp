#include <lvce/voicebank/inflate.hpp>

#include <array>
#include <cstring>

namespace lvce::voicebank {
namespace {

constexpr int kMaxBits = 15;
constexpr int kMaxLitLen = 286;
constexpr int kMaxDist = 30;

struct Huffman {
  std::array<std::uint16_t, kMaxBits + 1> count{};  // codes of each length
  std::array<std::uint16_t, 288> symbol{};          // symbols ordered by code
};

// Returns 0 for a complete code, >0 for an incomplete one, <0 if over-subscribed.
int construct(Huffman& h, const std::uint8_t* lengths, int n) {
  h.count.fill(0);
  for (int s = 0; s < n; ++s) ++h.count[lengths[s]];
  if (h.count[0] == n) return 0;  // no codes: complete, but nothing to decode
  int left = 1;
  for (int len = 1; len <= kMaxBits; ++len) {
    left <<= 1;
    left -= h.count[static_cast<std::size_t>(len)];
    if (left < 0) return left;
  }
  std::array<std::uint16_t, kMaxBits + 2> offs{};
  for (int len = 1; len < kMaxBits; ++len) {
    offs[static_cast<std::size_t>(len) + 1] = static_cast<std::uint16_t>(offs[static_cast<std::size_t>(len)] + h.count[static_cast<std::size_t>(len)]);
  }
  for (int s = 0; s < n; ++s) {
    if (lengths[s] != 0) h.symbol[offs[lengths[s]]++] = static_cast<std::uint16_t>(s);
  }
  return left;
}

class Inflater {
 public:
  Inflater(std::string_view in, std::size_t limit) : in_(in), limit_(limit) {}

  std::expected<std::string, std::string> run() {
    for (;;) {
      const int last = bits(1);
      const int type = bits(2);
      if (failed_) return std::unexpected(error_);
      std::string err;
      if (type == 0) err = stored();
      else if (type == 1) err = fixed();
      else if (type == 2) err = dynamic();
      else err = "invalid block type";
      if (failed_) return std::unexpected(error_);
      if (!err.empty()) return std::unexpected(err);
      if (last) break;
    }
    return std::move(out_);
  }

 private:
  int bits(int need) {
    std::uint32_t val = bitbuf_;
    while (bitcnt_ < need) {
      if (pos_ >= in_.size()) {
        fail("unexpected end of compressed data");
        return 0;
      }
      val |= static_cast<std::uint32_t>(static_cast<unsigned char>(in_[pos_++])) << bitcnt_;
      bitcnt_ += 8;
    }
    bitbuf_ = val >> need;
    bitcnt_ -= need;
    return static_cast<int>(val & ((1U << need) - 1U));
  }

  void fail(const char* m) {
    if (!failed_) {
      failed_ = true;
      error_ = m;
    }
  }

  int decode(const Huffman& h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= kMaxBits; ++len) {
      code |= bits(1);
      if (failed_) return -1;
      const int count = h.count[static_cast<std::size_t>(len)];
      if (code - count < first) return h.symbol[static_cast<std::size_t>(index + (code - first))];
      index += count;
      first += count;
      first <<= 1;
      code <<= 1;
    }
    fail("invalid Huffman code");
    return -1;
  }

  bool emit(char c) {
    if (out_.size() >= limit_) {
      fail("decompressed data exceeds the allowed size");
      return false;
    }
    out_.push_back(c);
    return true;
  }

  std::string stored() {
    bitbuf_ = 0;
    bitcnt_ = 0;
    if (pos_ + 4 > in_.size()) return "unexpected end of compressed data";
    const auto b = [&](std::size_t i) { return static_cast<unsigned>(static_cast<unsigned char>(in_[pos_ + i])); };
    const unsigned len = b(0) | (b(1) << 8);
    const unsigned nlen = b(2) | (b(3) << 8);
    pos_ += 4;
    if (len != (~nlen & 0xFFFFU)) return "stored block length check failed";
    if (pos_ + len > in_.size()) return "unexpected end of compressed data";
    if (out_.size() + len > limit_) return "decompressed data exceeds the allowed size";
    out_.append(in_.substr(pos_, len));
    pos_ += len;
    return {};
  }

  std::string codes(const Huffman& lencode, const Huffman& distcode) {
    static constexpr std::array<std::uint16_t, 29> lens = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27,
                                                           31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static constexpr std::array<std::uint8_t, 29> lext = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                                          2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static constexpr std::array<std::uint16_t, 30> dists = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129,
                                                            193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
                                                            6145, 8193, 12289, 16385, 24577};
    static constexpr std::array<std::uint8_t, 30> dext = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
                                                          6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;) {
      int sym = decode(lencode);
      if (failed_) return {};
      if (sym < 0) return "invalid literal/length code";
      if (sym < 256) {
        if (!emit(static_cast<char>(sym))) return {};
      } else if (sym == 256) {
        return {};
      } else {
        sym -= 257;
        if (sym >= 29) return "invalid length symbol";
        const int len = lens[static_cast<std::size_t>(sym)] + bits(lext[static_cast<std::size_t>(sym)]);
        const int dsym = decode(distcode);
        if (failed_) return {};
        if (dsym < 0 || dsym >= kMaxDist) return "invalid distance symbol";
        const auto dist = static_cast<std::size_t>(dists[static_cast<std::size_t>(dsym)] + bits(dext[static_cast<std::size_t>(dsym)]));
        if (failed_) return {};
        if (dist > out_.size()) return "distance reaches before the start of the output";
        if (out_.size() + static_cast<std::size_t>(len) > limit_) return "decompressed data exceeds the allowed size";
        for (int i = 0; i < len; ++i) out_.push_back(out_[out_.size() - dist]);  // may overlap itself
      }
    }
  }

  std::string fixed() {
    static const auto tables = [] {
      std::pair<Huffman, Huffman> t;
      std::array<std::uint8_t, 288> l{};
      int s = 0;
      for (; s < 144; ++s) l[static_cast<std::size_t>(s)] = 8;
      for (; s < 256; ++s) l[static_cast<std::size_t>(s)] = 9;
      for (; s < 280; ++s) l[static_cast<std::size_t>(s)] = 7;
      for (; s < 288; ++s) l[static_cast<std::size_t>(s)] = 8;
      construct(t.first, l.data(), 288);
      std::array<std::uint8_t, kMaxDist> d{};
      d.fill(5);
      construct(t.second, d.data(), kMaxDist);
      return t;
    }();
    return codes(tables.first, tables.second);
  }

  std::string dynamic() {
    static constexpr std::array<std::uint8_t, 19> order = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    const int nlen = bits(5) + 257;
    const int ndist = bits(5) + 1;
    const int ncode = bits(4) + 4;
    if (failed_) return {};
    if (nlen > kMaxLitLen || ndist > kMaxDist) return "too many length or distance codes";

    std::array<std::uint8_t, 320> lengths{};
    for (int i = 0; i < ncode; ++i) lengths[order[static_cast<std::size_t>(i)]] = static_cast<std::uint8_t>(bits(3));
    if (failed_) return {};
    Huffman lencode, distcode;
    if (construct(lencode, lengths.data(), 19) != 0) return "code length code is not complete";

    int index = 0;
    lengths.fill(0);
    while (index < nlen + ndist) {
      const int sym = decode(lencode);
      if (failed_) return {};
      if (sym < 16) {
        lengths[static_cast<std::size_t>(index++)] = static_cast<std::uint8_t>(sym);
      } else {
        int len = 0, rep = 0;
        if (sym == 16) {
          if (index == 0) return "repeat with no previous length";
          len = lengths[static_cast<std::size_t>(index - 1)];
          rep = 3 + bits(2);
        } else if (sym == 17) {
          rep = 3 + bits(3);
        } else {
          rep = 11 + bits(7);
        }
        if (failed_) return {};
        if (index + rep > nlen + ndist) return "code lengths overflow";
        while (rep--) lengths[static_cast<std::size_t>(index++)] = static_cast<std::uint8_t>(len);
      }
    }
    if (lengths[256] == 0) return "missing end-of-block code";

    int err = construct(lencode, lengths.data(), nlen);
    if (err < 0 || (err > 0 && nlen - lencode.count[0] != 1)) return "invalid literal/length code set";
    err = construct(distcode, lengths.data() + nlen, ndist);
    if (err < 0 || (err > 0 && ndist - distcode.count[0] != 1)) return "invalid distance code set";
    return codes(lencode, distcode);
  }

  std::string_view in_;
  std::size_t limit_;
  std::size_t pos_ = 0;
  std::uint32_t bitbuf_ = 0;
  int bitcnt_ = 0;
  std::string out_;
  bool failed_ = false;
  std::string error_;
};

}  // namespace

std::expected<std::string, std::string> inflate_raw(std::string_view compressed, std::size_t max_output) {
  return Inflater(compressed, max_output).run();
}

std::uint32_t crc32(std::string_view data, std::uint32_t previous) noexcept {
  static const auto table = [] {
    std::array<std::uint32_t, 256> t{};
    for (std::uint32_t i = 0; i < 256; ++i) {
      std::uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = (c & 1U) ? 0xEDB88320U ^ (c >> 1) : c >> 1;
      t[i] = c;
    }
    return t;
  }();
  std::uint32_t c = ~previous;
  for (const char ch : data) c = table[(c ^ static_cast<unsigned char>(ch)) & 0xFFU] ^ (c >> 8);
  return ~c;
}

}  // namespace lvce::voicebank
