#include "runtime.h"

#include <algorithm>
#include <array>
#include <mutex>
#include <lwip/sockets.h>

namespace esphome::light_sync {
namespace {
constexpr uint64_t PULSE_US = 85000;
constexpr uint64_t MIN_INTERVAL_US = 500000;
constexpr size_t CHUNK_PIXELS = 480;
constexpr size_t MAX_TARGETS = 16;
struct Target { uint32_t address = 0; uint16_t port = 0, pixels = 0; };
std::mutex live_mutex, targets_mutex;
LiveLook look;
unsigned effect_epoch = 0;
std::array<Target, MAX_TARGETS> targets{};
std::atomic<bool> bass_enabled{false}, manual_pulse{false};

void send_pulse(int socket, const Target &device, bool on) {
  if (!device.port || !device.pixels) return;
  sockaddr_in target{};
  target.sin_family = AF_INET;
  target.sin_port = htons(device.port);
  target.sin_addr.s_addr = device.address;
  const auto *destination = reinterpret_cast<const sockaddr *>(&target);
  if (!on) {
    const uint8_t release[] = {4, 0};
    sendto(socket, release, sizeof(release), MSG_DONTWAIT, destination, sizeof(target));
    return;
  }
  std::array<uint8_t, 4 + 3 * CHUNK_PIXELS> frame;
  frame[0] = 4;
  frame[1] = 1;
  std::fill(frame.begin() + 4, frame.end(), 96);
  for (size_t offset = 0; offset < device.pixels; offset += CHUNK_PIXELS) {
    frame[2] = uint8_t(offset >> 8);
    frame[3] = uint8_t(offset);
    const size_t length = 4 + 3 * std::min(CHUNK_PIXELS, device.pixels - offset);
    sendto(socket, frame.data(), length, MSG_DONTWAIT, destination, sizeof(target));
  }
}
}  // namespace

bool valid_rgb(std::string_view value) {
  return value.size() == 6 && value.find_first_not_of("0123456789abcdefABCDEF") == value.npos;
}

void init_live_look() { look.white = read_nvs("white_ch") == "1"; }

LiveLook live_look(unsigned playing_epoch) {
  std::lock_guard lock(live_mutex);
  if (playing_epoch && !look.effect.empty()) {
    if (effect_epoch && effect_epoch != playing_epoch) {
      look.effect.clear();
      ++look.revision;
    }
    effect_epoch = playing_epoch;
  }
  return look;
}

bool set_live_look(const cJSON *patch) {
  std::lock_guard lock(live_mutex);
  LiveLook next = flag(patch, "clear") ? LiveLook{} : look;
  next.white = look.white;
  if (const auto *white = field(patch, "white")) {
    if (!cJSON_IsBool(white)) return false;
    next.white = cJSON_IsTrue(white);
  }
  for (const auto &[name, value] : {std::pair{"effect", &next.effect}, {"palette", &next.palette}, {"color", &next.color}}) {
    if (const auto *item = field(patch, name)) {
      if (!cJSON_IsString(item)) return false;
      *value = item->valuestring;
      if (value->size() > 64 || (value == &next.color && !value->empty() && !valid_rgb(*value))) return false;
    }
  }
  if (next.white != look.white && !write_nvs("white_ch", next.white ? "1" : "0")) return false;
  if (field(patch, "effect") || flag(patch, "clear"))
    effect_epoch = playback_active.load() ? stream_epoch.load() : 0;
  next.revision = look.revision + 1;
  look = std::move(next);
  return true;
}

bool bass_strobe_enabled() { return bass_enabled.load(); }
void set_bass_strobe(bool enabled) { bass_enabled.store(enabled); }
void request_strobe() { manual_pulse.store(true); }

void clear_strobe_targets() {
  std::lock_guard lock(targets_mutex);
  targets = {};
}

void set_strobe_target(const std::string &ip, int port, int pixels) {
  in_addr address{};
  if (inet_pton(AF_INET, ip.c_str(), &address) != 1) return;
  std::lock_guard lock(targets_mutex);
  auto slot = std::find_if(targets.begin(), targets.end(), [&](const Target &t) { return t.address == address.s_addr; });
  if (slot == targets.end())
    slot = std::find_if(targets.begin(), targets.end(), [](const Target &t) { return !t.port; });
  if (slot == targets.end()) return;
  if (port <= 0 || port > 65535 || pixels <= 0 || pixels > 4096) *slot = {};
  else *slot = {address.s_addr, uint16_t(port), uint16_t(pixels)};
}

void service_strobe(int socket, uint64_t now, bool bass_beat) {
  static uint64_t release_at = 0, next_pulse = 0;
  static std::array<Target, MAX_TARGETS> active{};
  if (release_at && now >= release_at) {
    for (const auto &device : active) send_pulse(socket, device, false);
    release_at = 0;
  }
  if (!(manual_pulse.exchange(false) || (bass_beat && bass_enabled.load())) || now < next_pulse) return;
  {
    std::lock_guard lock(targets_mutex);
    active = targets;
  }
  for (const auto &device : active) send_pulse(socket, device, true);
  release_at = now + PULSE_US;
  next_pulse = now + MIN_INTERVAL_US;
}
}  // namespace esphome::light_sync
