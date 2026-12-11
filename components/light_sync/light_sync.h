#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include "esphome/core/component.h"

namespace esphome::light_sync {

class Bridge : public Component {
 public:
  void setup() override;
  void change_wifi(const std::string &ssid, const std::string &password);
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI + 1; }

};

std::string airplay_name();
void submit_pcm(const int16_t *stereo, size_t frames, uint32_t rate, int64_t playback_us);
void set_stream_connected(bool connected);
void set_airplay_volume(float decibels);

}  // namespace esphome::light_sync
