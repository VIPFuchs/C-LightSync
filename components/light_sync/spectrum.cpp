#include "spectrum.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace esphome::light_sync {
namespace {
constexpr float TAU = 6.28318530718f;
constexpr std::array<float, 17> EDGES{0, 64, 96, 128, 180, 260, 380, 540, 760, 1050,
                                      1500, 2100, 2900, 4000, 5600, 8000, 12000};

void put_float(uint8_t *target, float value) {
  static_assert(sizeof(float) == 4);
  uint32_t bits;
  std::memcpy(&bits, &value, sizeof(bits));
  for (unsigned byte = 0; byte < 4; ++byte)
    target[byte] = static_cast<uint8_t>(bits >> (byte * 8));
}
}  // namespace

Analyzer::Analyzer() {
  for (size_t i = 0; i < SIZE; ++i)
    window_[i] = .5f - .5f * std::cos(TAU * i / (SIZE - 1));
  for (size_t i = 0; i < SIZE / 2; ++i) {
    cos_[i] = std::cos(TAU * i / SIZE);
    sin_[i] = -std::sin(TAU * i / SIZE);
  }
}

void Analyzer::reset() {
  cursor_ = filled_ = since_ = 0;
  envelope_ = level_ = bass_average_ = 0;
  since_beat_ = 10;
}

bool Analyzer::push(int16_t sample, uint32_t rate, float sensitivity, bool agc, Spectrum &out) {
  samples_[cursor_] = sample / 32768.0f;
  cursor_ = (cursor_ + 1) % SIZE;
  filled_ = std::min(filled_ + 1, SIZE);
  if (++since_ < (rate + 49) / 50 || filled_ < SIZE)
    return false;
  since_ = 0;
  calculate(rate, sensitivity, agc, out);
  return true;
}

void Analyzer::calculate(uint32_t rate, float sensitivity, bool agc, Spectrum &out) {
  float power = 0;
  for (size_t i = 0, j = 0; i < SIZE; ++i) {
    const float sample = samples_[(cursor_ + i) % SIZE];
    power += sample * sample;
    real_[j] = sample * window_[i];
    imag_[j] = 0;
    size_t bit = SIZE / 2;
    while (j & bit) { j ^= bit; bit >>= 1; }
    j ^= bit;
  }
  for (size_t width = 2; width <= SIZE; width *= 2) {
    const size_t half = width / 2;
    const size_t stride = SIZE / width;
    for (size_t base = 0; base < SIZE; base += width) {
      for (size_t i = 0; i < half; ++i) {
        const size_t a = base + i, b = a + half, k = i * stride;
        const float r = real_[b] * cos_[k] - imag_[b] * sin_[k];
        const float im = real_[b] * sin_[k] + imag_[b] * cos_[k];
        real_[b] = real_[a] - r; imag_[b] = imag_[a] - im;
        real_[a] += r; imag_[a] += im;
      }
    }
  }
  const float rms = std::sqrt(power / SIZE);
  envelope_ += (rms - envelope_) * (rms > envelope_ ? .22f : .012f);
  const float gain = sensitivity * (agc ? std::clamp(.17f / std::max(envelope_, .01f), .5f, 9.0f) : 1);
  out.raw = std::clamp(rms * gain * 510, 0.0f, 255.0f);
  level_ += (out.raw - level_) * (out.raw > level_ ? .5f : .2f);
  out.smoothed = level_;
  std::array<float, 16> peaks{};
  float largest = 0;
  size_t strongest = 0, band = 0;
  for (size_t i = 1; i < SIZE / 2; ++i) {
    const float hz = float(i) * rate / SIZE;
    if (hz >= EDGES.back()) break;
    while (hz >= EDGES[band + 1]) ++band;
    const float magnitude = (real_[i] * real_[i] + imag_[i] * imag_[i]);
    peaks[band] = std::max(peaks[band], magnitude);
    if (magnitude > largest) { largest = magnitude; strongest = i; }
  }
  for (size_t i = 0; i < peaks.size(); ++i)
    out.bands[i] = static_cast<uint8_t>(std::clamp(std::sqrt(peaks[i]) * gain * 2.7f, 0.0f, 255.0f));
  out.frequency = strongest ? float(strongest) * rate / SIZE : 1;
  out.magnitude = std::sqrt(largest) * gain;
  out.bass = float(std::max({out.bands[0], out.bands[1], out.bands[2], out.bands[3]}));
  ++since_beat_;
  out.beat = since_beat_ >= 10 && out.bass > std::max(28.0f, bass_average_ * 1.65f);
  if (out.beat) since_beat_ = 0;
  bass_average_ += (out.bass - bass_average_) * .07f;
}

std::array<uint8_t, 44> sound_sync_packet(const Spectrum &frame) {
  std::array<uint8_t, 44> wire{};
  std::memcpy(wire.data(), "00002", 6);
  put_float(wire.data() + 8, frame.raw);
  put_float(wire.data() + 12, frame.smoothed);
  wire[16] = frame.beat;
  std::copy(frame.bands.begin(), frame.bands.end(), wire.begin() + 18);
  put_float(wire.data() + 36, frame.magnitude);
  put_float(wire.data() + 40, frame.frequency);
  return wire;
}
}  // namespace esphome::light_sync
