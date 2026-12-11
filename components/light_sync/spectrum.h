#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace esphome::light_sync {

struct Spectrum {
  std::array<uint8_t, 16> bands{};
  float raw = 0;
  float smoothed = 0;
  float magnitude = 0;
  float frequency = 0;
  float bass = 0;
  bool beat = false;
};

class Analyzer {
 public:
  static constexpr size_t SIZE = 2048;
  Analyzer();
  void reset();
  bool push(int16_t sample, uint32_t rate, float sensitivity, bool agc, Spectrum &out);

 private:
  void calculate(uint32_t rate, float sensitivity, bool agc, Spectrum &out);
  std::array<float, SIZE> samples_{}, window_{}, real_{}, imag_{};
  std::array<float, SIZE / 2> cos_{}, sin_{};
  size_t cursor_ = 0, filled_ = 0, since_ = 0;
  float envelope_ = 0, level_ = 0, bass_average_ = 0;
  unsigned since_beat_ = 10;
};

std::array<uint8_t, 44> sound_sync_packet(const Spectrum &frame);

}  // namespace esphome::light_sync
