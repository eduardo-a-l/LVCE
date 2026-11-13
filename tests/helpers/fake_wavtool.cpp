// Fake UTAU-style wavtool: appends the input segment (minus `stp` ms) to the output WAV,
// creating it if needed. Overlap and envelope arguments are validated for count and recorded
// in "<output>.args.txt" (one invocation per line, '|'-separated) but otherwise ignored.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "wav_io.hpp"

int main(int argc, char** argv) {
  const int n = argc - 1;
  if (n != 11 && n != 15) {
    std::cerr << "expected 11 or 15 arguments, got " << n << "\n";
    return 64;
  }
  const std::filesystem::path out = argv[1], in = argv[2];
  {
    std::ofstream log(out.string() + ".args.txt", std::ios::binary | std::ios::app);
    for (int i = 1; i < argc; ++i) log << (i > 1 ? "|" : "") << argv[i];
    log << '\n';
  }
  const auto seg = lvce::testing::read_wav(in);
  if (!seg) {
    std::cerr << "cannot read input WAV\n";
    return 2;
  }
  const double stp_ms = std::atof(argv[3]);
  auto skip = static_cast<std::size_t>(stp_ms * seg->sample_rate / 1000.0);
  if (skip > seg->samples.size()) skip = seg->samples.size();

  lvce::testing::Wav acc;
  if (std::filesystem::exists(out)) {
    const auto existing = lvce::testing::read_wav(out);
    if (!existing) {
      std::cerr << "cannot read output WAV\n";
      return 3;
    }
    acc = *existing;
  } else {
    acc.sample_rate = seg->sample_rate;
  }
  acc.samples.insert(acc.samples.end(), seg->samples.begin() + static_cast<std::ptrdiff_t>(skip),
                     seg->samples.end());
  return lvce::testing::write_wav(out, acc) ? 0 : 4;
}
