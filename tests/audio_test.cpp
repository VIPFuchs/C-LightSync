#include "spectrum.h"
#include "effect_metadata.h"
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>

using esphome::light_sync::Analyzer;
using esphome::light_sync::Spectrum;
using esphome::light_sync::sound_sync_packet;

int main() {
  using esphome::light_sync::effect_flags;
  using esphome::light_sync::is_audio_effect;
  assert(effect_flags("Fade rate,# of pixels;!,!;!;1v;m12=0") == "1v");
  assert(effect_flags("Freqwave@Speed,Sound effect;;;01f;m12=2") == "01f");
  assert(is_audio_effect(effect_flags("Speed;;!;2f")));
  assert(!is_audio_effect(effect_flags("!;!,!;!;01")));
  assert(!is_audio_effect(effect_flags("Rainbow")));
  using esphome::light_sync::has_intensity_slider;
  assert(has_intensity_slider("Pixels@Fade rate,# of pixels;!,!;!;1v"));
  assert(has_intensity_slider("!,Sensitivity;!,!;!;1v"));
  assert(!has_intensity_slider("DJ Light@Speed;;;01f"));
  assert(!has_intensity_slider("Speed,,# of bands;;;2f"));
  using esphome::light_sync::has_palette_control;
  using esphome::light_sync::has_optimized_palette;
  assert(has_palette_control("Noisemeter@Fade rate,Width;!,!;!;1v;ix=128"));
  assert(!has_optimized_palette("Fade rate,Width;!,!;!;1v;ix=128"));
  assert(!has_optimized_palette("Speed;!;!;1v;pal=0,ix=128"));
  assert(has_optimized_palette("Speed;!;!;1v;pal=17,ix=128"));
  assert(!has_palette_control("Speed,Sound effect;;;01f;m12=2"));
  Analyzer analyzer;
  Spectrum out;
  for (const uint32_t rate : {44100U, 48000U}) {
    for (const unsigned hz : {86U, 440U, 1800U, 6800U}) {
      analyzer.reset();
      int results = 0;
      bool beat = false;
      for (uint32_t t = 0; t < rate; ++t)
        if (analyzer.push(int16_t(6000 * std::sin(6.28318530718 * hz * t / rate)), rate, 1, false, out)) {
          ++results;
          beat |= out.beat;
        }
      assert(results >= 46 && results <= 50);
      assert(std::abs(out.frequency - hz) < float(rate) / Analyzer::SIZE);
      assert(out.raw > 60 && out.raw < 75);
      assert(beat == (hz < 100));
    }
  }
  analyzer.reset();
  for (size_t t = 0; t < 4096; ++t) analyzer.push(0, 44100, 1, true, out);
  assert(out.raw == 0 && out.smoothed == 0 && !out.beat);
  for (const auto band : out.bands) assert(band == 0);

  out.raw = 1.0f; out.smoothed = 2.0f; out.beat = true; out.magnitude = 4.0f; out.frequency = 440.0f;
  for (uint8_t i = 0; i < 16; ++i) out.bands[i] = i + 15;
  const auto packet = sound_sync_packet(out);
  const std::array<uint8_t, 44> expected{
      '0', '0', '0', '0', '2', 0, 0, 0, 0, 0, 128, 63, 0, 0, 0, 64, 1, 0,
      15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 0, 0,
      0, 0, 128, 64, 0, 0, 220, 67,
  };
  assert(packet == expected);
  std::puts("C-LightSync: silence, four tones at two sample rates, beat and 44-byte golden packet passed.");
}
