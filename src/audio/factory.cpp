#include <lvce/audio/device.hpp>
#include <lvce/audio/null_device.hpp>

namespace lvce::audio {

std::unique_ptr<AudioDevice> make_device(std::string_view backend) {
  if (backend == "null") return std::make_unique<NullDevice>();
  if (backend == "portaudio") return make_portaudio_device();
  if (backend == "rtaudio") return make_rtaudio_device();
  return nullptr;
}

}  // namespace lvce::audio
