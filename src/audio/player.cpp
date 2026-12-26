#include <lvce/audio/player.hpp>

#include <algorithm>
#include <utility>

namespace lvce::audio {

Player::Player(std::uint32_t ramp_frames) noexcept
    : step_(1.0f / static_cast<float>(std::max(ramp_frames, 1u))) {}

void Player::set_clip(std::shared_ptr<const Clip> clip) {
  // Reserve first: once the pointer is published, the old buffer must not be lost to an exception.
  retired_.reserve(retired_.size() + 1);
  clip_.store(clip.get());
  auto old = std::exchange(owned_, std::move(clip));
  if (old) retired_.push_back({std::move(old), sequence_.load()});
  ended_.store(false);
  collect();
}

std::size_t Player::collect() {
  // All accesses are sequentially consistent. If the sequence was even after the replacement, no
  // callback was running and later ones see the new pointer. If it was odd, the running callback
  // may hold the old pointer until the sequence changes.
  const std::uint64_t now = sequence_.load();
  std::erase_if(retired_, [now](const Retired& r) { return r.sequence % 2 == 0 || r.sequence != now; });
  return retired_.size();
}

void Player::play() noexcept {
  if (finished()) seek(0);
  want_play_.store(true);
}

void Player::pause() noexcept { want_play_.store(false); }

void Player::stop() noexcept {
  pause();
  seek(0);
}

void Player::seek(std::uint64_t frame) noexcept {
  seek_.store(std::min(frame, kNoSeek - 1));
  ended_.store(false);
}

void Player::set_loop(std::uint64_t start, std::uint64_t end) noexcept {
  constexpr std::uint64_t max = 0xFFFFFFFFu;
  start = std::min(start, max);
  end = std::min(end, max);
  loop_.store(end > start ? (start << 32) | end : 0);
}

bool Player::playing() const noexcept { return want_play_.load() && !finished(); }

bool Player::finished() const noexcept { return ended_.load() && seek_.load() == kNoSeek; }

std::uint64_t Player::position() const noexcept {
  const std::uint64_t pending = seek_.load();
  return pending != kNoSeek ? pending : position_.load();
}

void Player::process(float* out, std::uint32_t frames, std::uint32_t channels) noexcept {
  sequence_.fetch_add(1);
  std::fill_n(out, static_cast<std::size_t>(frames) * channels, 0.0f);

  const Clip* clip = clip_.load();
  const std::uint64_t length = clip ? clip->frames() : 0;
  const std::uint64_t loop = loop_.load();
  const std::uint64_t loop_start = loop >> 32;
  const std::uint64_t loop_end = std::min(loop & 0xFFFFFFFFu, length);
  // Reaching the end is final until a seek or a new buffer: turning the loop on afterwards must
  // not start the audio again behind the back of whoever saw it finish.
  bool ended = ended_.load();
  const bool want = want_play_.load();
  std::uint64_t pos = position_.load();

  for (std::uint32_t i = 0; i < frames; ++i) {
    std::uint64_t pending = seek_.load();
    // A seek waits for the fade-out, then jumps. exchange() takes the newest request.
    if (pending != kNoSeek && gain_ <= 0.0f) {
      pending = seek_.exchange(kNoSeek);
      pos = std::min(pending, length);
      position_.store(pos);
      pending = kNoSeek;
      ended = false;
      ended_.store(false);  // seek() may have cleared it before the previous block set it
    }
    const bool audible = want && !ended && pending == kNoSeek;
    gain_ = audible ? std::min(gain_ + step_, 1.0f) : std::max(gain_ - step_, 0.0f);
    if (!audible && gain_ <= 0.0f) {
      if (pending != kNoSeek) continue;  // jump on the next frame
      break;                             // paused
    }
    if (loop_end > loop_start && pos == loop_end) pos = loop_start;
    if (pos >= length) {
      gain_ = 0.0f;
      if (pending != kNoSeek) continue;
      break;
    }
    const float* frame = clip->samples.data() + pos * clip->channels;
    for (std::uint32_t c = 0; c < channels; ++c) {
      // Mono plays on every output channel; otherwise extra outputs stay silent.
      if (clip->channels == 1) out[i * channels + c] = frame[0] * gain_;
      else if (c < clip->channels) out[i * channels + c] = frame[c] * gain_;
    }
    ++pos;
  }

  position_.store(pos);
  silent_.store(gain_ <= 0.0f);
  const bool looping = loop_end > loop_start && pos <= loop_end;
  ended_.store(length > 0 && (ended || (pos >= length && !looping)));
  sequence_.fetch_add(1);
}

AudioCallback Player::callback() noexcept {
  return {[](void* user, float* out, std::uint32_t frames, std::uint32_t channels) noexcept {
            static_cast<Player*>(user)->process(out, frames, channels);
          },
          this};
}

}  // namespace lvce::audio
