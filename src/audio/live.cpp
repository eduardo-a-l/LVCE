#include <lvce/audio/live.hpp>

#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

namespace lvce::audio {

SourceWatcher::SourceWatcher(std::filesystem::path path, std::string current)
    : path_(std::move(path)), current_(std::move(current)) {}

std::optional<std::string> SourceWatcher::poll() {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path_, ec)) return std::nullopt;
  std::ifstream in(path_, std::ios::binary);
  if (!in) return std::nullopt;
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (text.empty() || text == current_) {
    candidate_.reset();
    return std::nullopt;
  }
  if (candidate_ != text) {
    candidate_ = std::move(text);
    return std::nullopt;
  }
  candidate_.reset();
  current_ = text;
  return text;
}

void swap_clip(Player& player, std::shared_ptr<const Clip> clip, const ClipSwap& swap,
               const std::function<void()>& wait, int max_waits) {
  const bool was_finished = player.finished();
  player.pause();
  for (int i = 0; i < max_waits && !player.silent(); ++i) wait();

  std::uint64_t target = 0;
  const std::uint64_t length = clip ? clip->frames() : 0;
  if (!was_finished) {
    const std::uint64_t pos = player.position();
    target = pos + swap.new_zero > swap.old_zero ? pos + swap.new_zero - swap.old_zero : 0;
    if (swap.loop && target >= length) target = 0;
  }
  player.set_clip(std::move(clip));
  player.set_loop(0, swap.loop ? length : 0);
  player.seek(target);
  player.play();
}

}  // namespace lvce::audio
