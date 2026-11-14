#pragma once
// Raw DEFLATE (RFC 1951) decoder and CRC-32, written in-house so reading singer archives needs
// no compression dependency. Input is untrusted: every length, distance and table is validated
// and output is hard-limited, so a hostile stream fails cleanly instead of exhausting memory.
#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

namespace lvce::voicebank {

// Decodes a raw deflate stream (no zlib/gzip header). Fails if the stream is malformed or would
// produce more than `max_output` bytes. Bytes after the final block are ignored.
[[nodiscard]] std::expected<std::string, std::string> inflate_raw(std::string_view compressed,
                                                                  std::size_t max_output);

[[nodiscard]] std::uint32_t crc32(std::string_view data, std::uint32_t previous = 0) noexcept;

}  // namespace lvce::voicebank
