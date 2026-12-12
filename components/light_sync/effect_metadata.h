#pragma once
#include <string_view>

namespace esphome::light_sync {

// WLED /json/fxdata strips the name and '@' on some releases.
// The flags follow slider, color and palette metadata in either representation.
inline std::string_view effect_flags(std::string_view metadata) {
  const size_t marker = metadata.find('@');
  if (marker != metadata.npos) metadata.remove_prefix(marker + 1);
  for (int field = 0; field < 3; ++field) {
    const size_t next = metadata.find(';');
    if (next == metadata.npos) return {};
    metadata.remove_prefix(next + 1);
  }
  return metadata.substr(0, metadata.find(';'));
}

inline bool has_intensity_slider(std::string_view metadata) {
  const size_t marker = metadata.find('@');
  if (marker != metadata.npos) metadata.remove_prefix(marker + 1);
  const auto parameters = metadata.substr(0, metadata.find(';'));
  const size_t comma = parameters.find(',');
  return comma != parameters.npos && comma + 1 < parameters.size() && parameters[comma + 1] != ',';
}

inline bool has_palette_control(std::string_view metadata) {
  const size_t marker = metadata.find('@');
  if (marker != metadata.npos) metadata.remove_prefix(marker + 1);
  for (int field = 0; field < 2; ++field) {
    const auto next = metadata.find(';');
    if (next == metadata.npos) return false;
    metadata.remove_prefix(next + 1);
  }
  return !metadata.empty() && metadata.front() != ';';
}

inline bool has_optimized_palette(std::string_view metadata) {
  const auto pos = metadata.find("pal=");
  if (pos == metadata.npos) return false;
  const auto value = metadata.substr(pos + 4);
  return !value.empty() && value.substr(0, value.find_first_of(",;")) != "0";
}

inline bool is_audio_effect(std::string_view flags) {
  return flags.find_first_of("vf") != flags.npos;
}
}  // namespace esphome::light_sync
