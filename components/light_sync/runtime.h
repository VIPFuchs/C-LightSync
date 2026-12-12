#pragma once
#include "spectrum.h"
#include <atomic>
#include <string>
#include <memory>
#include <array>
#include "cJSON.h"

namespace esphome::light_sync {
struct DeleteJson { void operator()(cJSON *v) const { cJSON_Delete(v); } };
using Json = std::unique_ptr<cJSON, DeleteJson>;
Json parse(const std::string &text);
std::string encode(const cJSON *value);
const cJSON *field(const cJSON *value, const char *key);
std::string str(const cJSON *value, const char *key, const char *fallback = "");
int integer(const cJSON *value, const char *key, int fallback);
bool flag(const cJSON *value, const char *key, bool fallback = false);
std::string read_nvs(const char *key);
bool write_nvs(const char *key, const std::string &text);
std::string config_text();
bool update_config(const std::string &text);
bool valid_target(const std::string &ip);
std::string device_id();
std::string airplay_name();
struct LiveLook {
  std::string effect, palette, color;
  unsigned revision = 0;
  bool white = false;
};
void init_live_look();
LiveLook live_look(unsigned playing_epoch = 0);
bool set_live_look(const cJSON *patch);
bool valid_rgb(std::string_view value);
bool bass_strobe_enabled();
void set_bass_strobe(bool enabled);
void request_strobe();
void clear_strobe_targets();
void set_strobe_target(const std::string &ip, int port, int pixels);
void service_strobe(int socket, uint64_t now, bool bass_beat);
std::string local_url();

extern std::atomic<bool> connected, automatic, manual, suppress_party, fading, playback_active;
extern std::atomic<int> gain_percent, offset_ms, selected_devices, reachable_devices, pending_restores;
extern std::atomic<bool> use_agc;
extern std::atomic<uint32_t> last_pcm_ms, stream_epoch;
extern std::atomic<int> airplay_volume;
extern std::array<std::atomic<uint16_t>, 9> ports;
Spectrum latest_spectrum();
void start_wled_control();
class Bridge;
void init_ui(Bridge *bridge);
void maintain_ui();
void update_mqtt(const cJSON *config);
void publish_mqtt();
Json wled_catalog(const std::string &ip);
}  // namespace esphome::light_sync
