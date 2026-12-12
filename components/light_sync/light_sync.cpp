#include "light_sync.h"
#include "runtime.h"

#include "esphome/core/log.h"
#include "esphome/components/wifi/wifi_component.h"
#include "esphome/components/network/util.h"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <mutex>
#include <new>
#include <esp_heap_caps.h>
#include <esp_mac.h>
#include <esp_timer.h>
#include <nvs.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <lwip/sockets.h>

namespace esphome::light_sync {
std::atomic<bool> connected{false}, automatic{true}, manual{false}, suppress_party{false}, fading{false}, playback_active{false};
std::atomic<int> gain_percent{100}, offset_ms{0}, selected_devices{0}, reachable_devices{0}, pending_restores{0};
std::atomic<bool> use_agc{true};
std::atomic<uint32_t> last_pcm_ms{0}, stream_epoch{0};
std::atomic<int> airplay_volume{20};
std::array<std::atomic<uint16_t>, 9> ports{};

namespace {
constexpr size_t BLOCK = 256;
constexpr char DEFAULT_CONFIG[] =
    R"({"automatic":true,"gain":100,"agc":true,"offset_ms":0,"pause_ms":3000,"pause":"freeze","port":11988,"zones":[],"presets":[{"name":"Party","brightness":128,"speed":100,"intensity":128}],"default_preset":"Party"})";
struct PcmBlock {
  uint64_t due;
  uint32_t rate;
  uint16_t count;
  int16_t samples[BLOCK];
};
struct TimedFrame { uint64_t due; Spectrum value; };
std::mutex config_mutex, spectrum_mutex;
std::string config;
Spectrum latest;
QueueHandle_t pcm_queue = nullptr;
Analyzer *analyzer = nullptr;
std::array<TimedFrame, 56> pending;
std::atomic<unsigned> generation{0};

void send_frame(int socket, const Spectrum &value) {
  sockaddr_in target{};
  target.sin_family = AF_INET;
  inet_pton(AF_INET, "239.0.0.1", &target.sin_addr);
  auto packet = sound_sync_packet(value);
  std::array<uint16_t, 9> sent{};
  size_t count = 0;
  for (auto &slot : ports) {
    const auto port = slot.load();
    if (!port || std::find(sent.begin(), sent.begin() + count, port) != sent.begin() + count) continue;
    sent[count++] = port;
    target.sin_port = htons(port);
    sendto(socket, packet.data(), packet.size(), MSG_DONTWAIT,
           reinterpret_cast<sockaddr *>(&target), sizeof(target));
  }
}

void analyzer_task(void *) {
  int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (sock >= 0) {
    const uint8_t ttl = 1;
    setsockopt(sock, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
  }
  PcmBlock block;
  size_t head = 0, count = 0;
  uint32_t rate = 0;
  uint64_t previous = 0, next_fade = 0;
  unsigned epoch = 0;
  Spectrum value;
  for (;;) {
    const auto current_epoch = generation.load();
    if (epoch != current_epoch) {
      epoch = current_epoch;
      analyzer->reset(); count = 0; previous = 0;
      value = {};
    }
    if (xQueueReceive(pcm_queue, &block, 1) == pdTRUE && connected.load()) {
      if (rate != block.rate || (previous && block.due > previous + 55000)) {
        analyzer->reset(); count = 0; rate = block.rate;
      }
      previous = block.due;
      for (size_t i = 0; i < block.count; ++i) {
        if (!analyzer->push(block.samples[i], rate, gain_percent.load() / 100.0f, use_agc.load(), value)) continue;
        {
          std::lock_guard lock(spectrum_mutex);
          latest = value;
        }
        if (count == pending.size()) { head = (head + 1) % pending.size(); --count; }
        const uint64_t due = block.due + i * 1000000ULL / rate + offset_ms.load() * 1000ULL;
        pending[(head + count++) % pending.size()] = {due, value};
      }
    }
    const auto now = static_cast<uint64_t>(esp_timer_get_time());
    bool ready = false;
    while (count && pending[head].due <= now) {
      value = pending[head].value;
      head = (head + 1) % pending.size(); --count; ready = true;
    }
    if (sock < 0) continue;
    service_strobe(sock, now, connected.load() && playback_active.load() && selected_devices.load() > 0 &&
                              ready && !fading.load() && value.beat);
    if (!connected.load()) continue;
    if (ready && !fading.load()) send_frame(sock, value);
    if (fading.load() && now >= next_fade) {
      next_fade = now + 25000;
      value.raw *= .86f; value.smoothed *= .86f; value.bass *= .86f; value.magnitude *= .86f;
      value.beat = false;
      for (auto &bin : value.bands) bin = uint8_t(bin * .86f);
      send_frame(sock, value);
    }
  }
}

bool valid_config(const cJSON *root) {
  const auto *zones = field(root, "zones"), *presets = field(root, "presets");
  if (!cJSON_IsObject(root) || !cJSON_IsArray(zones) || !cJSON_IsArray(presets) ||
      cJSON_GetArraySize(zones) > 8 || cJSON_GetArraySize(presets) > 12) return false;
  auto in_range = [](int v, int lo, int hi) { return v >= lo && v <= hi; };
  if (!in_range(integer(root, "port", 11988), 1024, 65535) ||
      !in_range(integer(root, "gain", 100), 10, 500) || !in_range(integer(root, "offset_ms", 0), 0, 1000) ||
      !in_range(integer(root, "pause_ms", 3000), 250, 60000) || str(root, "name").size() > 48 ||
      (str(root, "pause", "freeze") != "freeze" && str(root, "pause") != "fade")) return false;
  std::array<std::string, 16> addresses;
  std::array<std::string, 8> zone_names;
  size_t n = 0, z = 0;
  const cJSON *zone;
  cJSON_ArrayForEach(zone, zones) {
    auto name = str(zone, "name");
    if (name.empty() || name.size() > 48 || std::find(zone_names.begin(), zone_names.begin() + z, name) != zone_names.begin() + z ||
        !in_range(integer(zone, "port", 11988), 1024, 65535) || !cJSON_IsArray(field(zone, "devices"))) return false;
    zone_names[z++] = name;
    const cJSON *device;
    cJSON_ArrayForEach(device, field(zone, "devices")) {
      auto ip = str(device, "ip");
      if (n == addresses.size() || !valid_target(ip) || std::find(addresses.begin(), addresses.begin() + n, ip) != addresses.begin() + n) return false;
      addresses[n++] = std::move(ip);
    }
  }
  std::array<std::string, 12> names;
  size_t used = 0;
  const cJSON *preset;
  cJSON_ArrayForEach(preset, presets) {
    auto name = str(preset, "name");
    if (name.empty() || name.size() > 48 || std::find(names.begin(), names.begin() + used, name) != names.begin() + used)
      return false;
    names[used++] = std::move(name);
  }
  if (used && std::find(names.begin(), names.begin() + used, str(root, "default_preset")) == names.begin() + used)
    return false;
  const auto uri = str(field(root, "mqtt"), "uri");
  return uri.empty() || uri.compare(0, 7, "mqtt://") == 0;
}
}  // namespace

Json parse(const std::string &text) { return Json(cJSON_ParseWithLengthOpts(text.c_str(), text.size() + 1, nullptr, true)); }
std::string encode(const cJSON *value) {
  if (!value) return {};
  char *out = cJSON_PrintUnformatted(value);
  if (!out) return {};
  std::string result(out);
  cJSON_free(out);
  return result;
}
const cJSON *field(const cJSON *value, const char *key) { return cJSON_GetObjectItemCaseSensitive(value, key); }
std::string str(const cJSON *value, const char *key, const char *fallback) {
  const auto *item = field(value, key);
  return cJSON_IsString(item) ? item->valuestring : fallback;
}
int integer(const cJSON *value, const char *key, int fallback) {
  const auto *item = field(value, key);
  return cJSON_IsNumber(item) ? item->valueint : fallback;
}
bool flag(const cJSON *value, const char *key, bool fallback) {
  const auto *item = field(value, key);
  return cJSON_IsBool(item) ? cJSON_IsTrue(item) : fallback;
}

std::string read_nvs(const char *key) {
  nvs_handle_t handle;
  if (nvs_open("lightsync", NVS_READONLY, &handle) != ESP_OK) return {};
  size_t size = 0;
  std::string text;
  if (nvs_get_blob(handle, key, nullptr, &size) == ESP_OK && size && size <= 18000) {
    text.resize(size);
    if (nvs_get_blob(handle, key, text.data(), &size) == ESP_OK) text.resize(size);
    else text.clear();
  }
  nvs_close(handle);
  return text;
}

bool write_nvs(const char *key, const std::string &text) {
  nvs_handle_t handle;
  if (nvs_open("lightsync", NVS_READWRITE, &handle) != ESP_OK) return false;
  esp_err_t result = text.empty() ? nvs_erase_key(handle, key) : nvs_set_blob(handle, key, text.data(), text.size());
  if (result == ESP_OK || (text.empty() && result == ESP_ERR_NVS_NOT_FOUND)) result = nvs_commit(handle);
  nvs_close(handle);
  return result == ESP_OK;
}

std::string config_text() { std::lock_guard lock(config_mutex); return config; }

bool update_config(const std::string &text) {
  if (text.size() > 12000 || !valid_config(parse(text).get())) return false;
  std::lock_guard lock(config_mutex);
  if (!write_nvs("config", text)) return false;
  config = text;
  return true;
}

bool valid_target(const std::string &ip) {
  in_addr address{};
  if (inet_pton(AF_INET, ip.c_str(), &address) != 1) return false;
  const uint32_t addr = ntohl(address.s_addr);
  return (addr >> 24) == 10 || (addr >> 20) == 0xAC1 || (addr >> 16) == 0xC0A8 ||
         (addr >> 22) == 0x191 || (addr >> 16) == 0xA9FE;
}

std::string device_id() {
  uint8_t mac[6] = {};
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  char id[13];
  snprintf(id, sizeof(id), "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return id;
}

std::string local_url() {
  char ip[48];
  network::get_ip_addresses()[0].str_to(ip);
  return std::string("http://") + ip + "/";
}

std::string airplay_name() {
  const auto name = str(parse(config_text()).get(), "name");
  return name.empty() ? "C-LightSync " + device_id().substr(6) : name;
}

void set_stream_connected(bool value) {
  const bool was_connected = connected.exchange(value);
  if (value && !was_connected) stream_epoch.fetch_add(1);
  if (!value) { last_pcm_ms.store(0); suppress_party.store(false); generation.fetch_add(1); }
}

void set_airplay_volume(float decibels) {
  if (std::isfinite(decibels))
    airplay_volume.store(int(std::lround((std::clamp(decibels, -30.0f, 0.0f) + 30.0f) * 100.0f / 30.0f)));
}

void submit_pcm(const int16_t *samples, size_t frames, uint32_t rate, int64_t playback_us) {
  if (!pcm_queue || !rate) return;
  last_pcm_ms.store(uint32_t(esp_timer_get_time() / 1000));
  for (size_t start = 0; start < frames; start += BLOCK) {
    PcmBlock block;
    block.rate = rate;
    block.due = playback_us + start * 1000000ULL / rate;
    block.count = std::min(frames - start, BLOCK);
    for (size_t i = 0; i < block.count; ++i) {
      const auto a = samples[(start + i) * 2], b = samples[(start + i) * 2 + 1];
      // Preserve polarity when channels oppose instead of canceling a bass tone.
      block.samples[i] = ((a < 0) != (b < 0)) ? (std::abs(int(a)) >= std::abs(int(b)) ? a : b)
                                            : (int(a) + int(b)) / 2;
    }
    xQueueSend(pcm_queue, &block, 0);
  }
}

Spectrum latest_spectrum() {
  std::lock_guard lock(spectrum_mutex);
  if (!playback_active.load() && !fading.load()) return {};
  return latest;
}

void Bridge::change_wifi(const std::string &ssid, const std::string &password) {
  this->defer([ssid, password]() { wifi::global_wifi_component->save_wifi_sta(ssid, password); });
}

void Bridge::setup() {
  cJSON_Hooks hooks{
      .malloc_fn = [](size_t size) -> void * { return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); },
      .free_fn = heap_caps_free,
  };
  cJSON_InitHooks(&hooks);
  config = read_nvs("config");
  if (!valid_config(parse(config).get())) {
    auto defaults = parse(DEFAULT_CONFIG);
    const auto suffix = device_id().substr(4);
    const auto port = 20000 + std::strtoul(suffix.c_str(), nullptr, 16) % 40000;
    cJSON_SetNumberValue(cJSON_GetObjectItemCaseSensitive(defaults.get(), "port"), port);
    config = encode(defaults.get());
  }
  void *analysis_storage = heap_caps_malloc(sizeof(Analyzer), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!analysis_storage) {
    ESP_LOGE("lightsync", "PSRAM unavailable for the FFT workspace");
    this->mark_failed();
    return;
  }
  analyzer = new (analysis_storage) Analyzer();
  pcm_queue = xQueueCreate(20, sizeof(PcmBlock));
  if (!pcm_queue || xTaskCreatePinnedToCore(analyzer_task, "lightsync_fft", 6144, nullptr, 3, nullptr, 0) != pdPASS) {
    ESP_LOGE("lightsync", "Audio analysis resources unavailable");
    if (pcm_queue) vQueueDelete(pcm_queue);
    pcm_queue = nullptr;
    analyzer->~Analyzer();
    heap_caps_free(analysis_storage);
    analyzer = nullptr;
    this->mark_failed();
    return;
  }
  init_live_look();
  init_ui(this);
  start_wled_control();
}
}  // namespace esphome::light_sync
