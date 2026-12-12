#include "runtime.h"
#include "effect_metadata.h"

#include <algorithm>
#include <map>
#include <mutex>
#include <tuple>
#include <vector>
#include <cstring>
#include <esp_http_client.h>
#include <esp_random.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "esphome/components/network/util.h"
#include "esphome/core/log.h"

namespace esphome::light_sync {
namespace {
constexpr size_t MAX_REPLY = 18 * 1024;
struct CachedCatalog {
  int64_t fetched;
  Json json;
};
std::mutex catalog_mutex;
std::map<std::string, CachedCatalog> catalogs;
struct Response {
  std::unique_ptr<char, decltype(&heap_caps_free)> buffer{
      static_cast<char *>(heap_caps_malloc(MAX_REPLY + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)), heap_caps_free};
  size_t used = 0;
  bool overflow = false;
};

Json fetch_wled(const std::string &ip, const char *path, const std::string &body = "");

esp_err_t response_event(esp_http_client_event_t *event) {
  if (event->event_id != HTTP_EVENT_ON_DATA) return ESP_OK;
  auto &reply = *static_cast<Response *>(event->user_data);
  if (event->data_len < 0 || size_t(event->data_len) > MAX_REPLY - reply.used) {
    reply.overflow = true;
    return ESP_FAIL;
  }
  std::memcpy(reply.buffer.get() + reply.used, event->data, event->data_len);
  reply.used += event->data_len;
  return ESP_OK;
}

void copy_field(cJSON *out, const cJSON *item, const char *key) {
  if (const auto *value = field(item, key)) cJSON_AddItemToObject(out, key, cJSON_Duplicate(value, true));
}

Json writable_state(const cJSON *state) {
  Json result(cJSON_CreateObject());
  for (auto *key : {"on", "bri", "transition", "mainseg", "nl", "udpn", "lor"}) copy_field(result.get(), state, key);
  auto *segments = cJSON_AddArrayToObject(result.get(), "seg");
  const cJSON *segment;
  cJSON_ArrayForEach(segment, field(state, "seg")) {
    auto *entry = cJSON_CreateObject();
    for (auto *key : {"id", "n", "start", "stop", "startY", "stopY", "grp", "spc", "of", "on", "frz", "bri",
                      "cct", "col", "fx", "sx", "ix", "pal", "c1", "c2", "c3", "sel", "rev", "mi", "rY", "mY",
                      "tp", "o1", "o2", "o3", "si", "m12"}) copy_field(entry, segment, key);
    cJSON_AddItemToArray(segments, entry);
  }
  return result;
}

const cJSON *option(const cJSON *zone, const cJSON *preset, const char *key) {
  if (const auto *override_ = field(zone, key)) return override_;
  return field(preset, key);
}

struct EffectChoice { uint32_t epoch; int effect; };
std::map<std::string, EffectChoice> session_effects;
std::map<std::string, int> previous_effects;

int volume_intensity() { return (airplay_volume.load() * 255 + 50) / 100; }

int choose_effect(const std::string &ip, const cJSON *effects, std::string_view wanted,
                  uint32_t epoch, bool shuffle, bool follows_volume, bool follows_color) {
  const auto already = session_effects.find(ip);
  const auto previous = previous_effects.find(ip);
  int fallback = -1, alternative = -1, color_alternative = -1, random_effect = -1;
  unsigned choices = 0;
  const cJSON *item;
  cJSON_ArrayForEach(item, effects) {
    const int effect = integer(item, "id", -1);
    if (effect < 0) continue;
    const bool usable = str(item, "flags").find('2') == std::string::npos;
    if (usable && fallback < 0) fallback = effect;
    if (!shuffle && !wanted.empty() && str(item, "name") == wanted) return effect;
    if (!shuffle || !usable) continue;
    const auto metadata = str(item, "metadata");
    const bool color_compatible = !follows_color || has_palette_control(metadata);
    if (color_compatible && already != session_effects.end() && already->second.epoch == epoch && already->second.effect == effect)
      return effect;
    if (previous != previous_effects.end() && previous->second == effect) continue;
    if (alternative < 0) alternative = effect;
    if (!color_compatible) continue;
    if (color_alternative < 0) color_alternative = effect;
    if (follows_volume && !has_intensity_slider(metadata)) continue;
    if (esp_random() % ++choices == 0) random_effect = effect;
  }
  if (random_effect >= 0) return random_effect;
  if (color_alternative >= 0) return color_alternative;
  return alternative >= 0 ? alternative : fallback;
}

void remember_effect(const std::string &ip, uint32_t epoch, int effect) {
  const auto already = session_effects.find(ip);
  if (already != session_effects.end() && already->second.epoch == epoch && already->second.effect == effect) return;
  session_effects[ip] = {epoch, effect};
  if (previous_effects.size() >= 32 && !previous_effects.count(ip)) previous_effects.erase(previous_effects.begin());
  previous_effects[ip] = effect;
  Json record(cJSON_CreateObject());
  for (const auto &[address, id] : previous_effects) cJSON_AddNumberToObject(record.get(), address.c_str(), id);
  write_nvs("last_effects", encode(record.get()));
}

std::string option_string(const cJSON *zone, const cJSON *preset, const char *key) {
  const auto *value = option(zone, preset, key);
  return cJSON_IsString(value) ? value->valuestring : "";
}

int palette_id(const cJSON *catalog, std::string_view name) {
  const auto *list = field(catalog, "palettes");
  if (name.starts_with("* ")) name.remove_prefix(2);
  for (int i = 0; i < cJSON_GetArraySize(list); ++i) {
    const auto *entry = cJSON_GetArrayItem(list, i);
    if (!cJSON_IsString(entry)) continue;
    std::string_view label(entry->valuestring);
    if (label.starts_with("* ")) label.remove_prefix(2);
    if (label == name) return i;
  }
  return 0;
}

int white_value(const cJSON *colors, int slot) {
  const auto *white = cJSON_GetArrayItem(cJSON_GetArrayItem(colors, slot), 3);
  return cJSON_IsNumber(white) ? std::clamp(white->valueint, 0, 255) : 0;
}

void add_rgb_color(cJSON *entry, const std::string &hex, const cJSON *original, bool white) {
  const unsigned rgb = std::strtoul(hex.c_str(), nullptr, 16);
  auto *colors = cJSON_AddArrayToObject(entry, "col");
  int primary[] = {int((rgb >> 16) & 255), int((rgb >> 8) & 255), int(rgb & 255), white ? white_value(original, 0) : 0};
  const int black[] = {0, 0, 0, 0};
  cJSON_AddItemToArray(colors, cJSON_CreateIntArray(primary, 4));
  cJSON_AddItemToArray(colors, cJSON_CreateIntArray(black, 4));
  primary[3] = white ? white_value(original, 2) : 0;
  cJSON_AddItemToArray(colors, cJSON_CreateIntArray(primary, 4));
}

Json party_state(const std::string &ip, const cJSON *before, const cJSON *zone, const cJSON *preset,
                 const LiveLook &live, uint32_t epoch, bool shuffle, bool follows_volume, int &effect, int &intensity) {
  const auto catalog = wled_catalog(ip);
  const auto *effects = field(catalog.get(), "effects");
  const auto color = live.color.empty() ? option_string(zone, preset, "color") : live.color;
  auto palette = live.palette.empty() ? option_string(zone, preset, "palette") : live.palette;
  const auto wanted = live.effect.empty() ? option_string(zone, preset, "effect") : live.effect;
  effect = choose_effect(ip, effects, wanted, epoch, shuffle && live.effect.empty(), follows_volume, valid_rgb(color));
  if (effect < 0) return {};
  const cJSON *item;
  std::string metadata;
  cJSON_ArrayForEach(item, effects) {
    if (integer(item, "id", -1) == effect) { metadata = str(item, "metadata"); break; }
  }
  if (palette.empty() || palette == "Default") {
    if (valid_rgb(color)) palette = "Color 1";
    else if (has_palette_control(metadata) && !has_optimized_palette(metadata)) palette = "Random Cycle";
    else palette = "Default";
  }
  const int palette_number = palette_id(catalog.get(), palette);
  const bool random_cycle = palette_number > 0 && (palette == "Random Cycle" || palette == "* Random Cycle");
  const auto *configured_intensity = option(zone, preset, "intensity");
  intensity = follows_volume ? volume_intensity() :
      cJSON_IsNumber(configured_intensity) ? std::clamp(configured_intensity->valueint, 0, 255) : 128;
  Json result(cJSON_CreateObject());
  cJSON_AddBoolToObject(result.get(), "on", true);
  cJSON_AddNumberToObject(result.get(), "tt", 5);
  const auto *brightness = option(zone, preset, "brightness");
  cJSON_AddNumberToObject(result.get(), "bri", cJSON_IsNumber(brightness) ? std::clamp(brightness->valueint, 1, 255) : 128);
  auto *segments = cJSON_AddArrayToObject(result.get(), "seg");
  cJSON_ArrayForEach(item, field(before, "seg")) {
    auto *entry = cJSON_CreateObject();
    copy_field(entry, item, "id");
    cJSON_AddBoolToObject(entry, "on", true);
    cJSON_AddBoolToObject(entry, "frz", false);
    cJSON_AddNumberToObject(entry, "fx", effect);
    cJSON_AddNumberToObject(entry, "pal", palette_number);
    cJSON_AddNumberToObject(entry, "bri", 255);
    cJSON_AddNumberToObject(entry, "ix", intensity);
    for (const auto &[key, dest, fallback, min, max] :
         {std::tuple{"speed", "sx", 100, 0, 255},
          {"c1", "c1", -1, 0, 255},
          {"c2", "c2", -1, 0, 255}, {"c3", "c3", -1, 0, 31}}) {
      const auto *value = option(zone, preset, key);
      const int requested = cJSON_IsNumber(value) ? value->valueint : fallback;
      if (requested >= 0) cJSON_AddNumberToObject(entry, dest, std::clamp(requested, min, max));
    }
    for (auto *key : {"o1", "o2", "o3"}) {
      const auto *v = option(zone, preset, key);
      if (cJSON_IsBool(v)) cJSON_AddBoolToObject(entry, key, cJSON_IsTrue(v));
    }
    if (valid_rgb(color)) {
      add_rgb_color(entry, color, field(item, "col"), live.white);
    } else if (auto *colors = cJSON_Duplicate(field(item, "col"), true)) {
      if (random_cycle && cJSON_GetArraySize(colors) >= 2) {
        // Effects like Freqmap blend toward slot 2 while fading their pixels.
        constexpr int black[] = {0, 0, 0, 0};
        auto *background = cJSON_CreateIntArray(black, 4);
        if (!cJSON_ReplaceItemInArray(colors, 1, background)) cJSON_Delete(background);
      }
      if (!live.white) {
        cJSON *slot;
        cJSON_ArrayForEach(slot, colors) {
          if (auto *white = cJSON_GetArrayItem(slot, 3)) cJSON_SetNumberValue(white, 0);
        }
      }
      cJSON_AddItemToObject(entry, "col", colors);
    }
    cJSON_AddItemToArray(segments, entry);
  }
  return cJSON_GetArraySize(segments) ? std::move(result) : Json{};
}

struct Saved {
  std::string before;
  std::string expected;
  uint16_t port = 0;
  bool active = false;
  std::string resume;
  int intensity = -1;
  bool manual_override = false;
  unsigned live_revision = 0;
};
std::map<std::string, Saved> saved;

bool persist() {
  Json all(cJSON_CreateObject());
  for (const auto &[ip, record] : saved) {
    auto *item = cJSON_AddObjectToObject(all.get(), ip.c_str());
    cJSON_AddStringToObject(item, "before", record.before.c_str());
    cJSON_AddStringToObject(item, "expected", record.expected.c_str());
  }
  return write_nvs("journal", saved.empty() ? "" : encode(all.get()));
}

void load_journal() {
  const auto value = parse(read_nvs("journal"));
  const cJSON *item;
  cJSON_ArrayForEach(item, value.get()) {
    if (!item->string || !valid_target(item->string)) continue;
    auto before = str(item, "before");
    if (before.empty() || !parse(before)) continue;
    saved.emplace(item->string, Saved{std::move(before), str(item, "expected")});
  }
}

bool restore(const std::string &ip, const Saved &record) {
  const auto actual = fetch_wled(ip, "/json/state");
  if (!actual) return false;
  const auto cleaned = writable_state(actual.get());
  const auto expected = parse(record.expected);
  // A changed device is left under manual control instead of overwriting it.
  if (expected && !cJSON_Compare(cleaned.get(), expected.get(), true)) {
    ESP_LOGI("lightsync", "Keeping external changes on %s", ip.c_str());
    return true;
  }
  return bool(fetch_wled(ip, "/json/state", record.before));
}

bool enter(const std::string &ip, uint16_t port, const cJSON *zone, const cJSON *preset,
           const LiveLook &live, uint32_t epoch, bool shuffle, bool follows_volume) {
  const auto state = fetch_wled(ip, "/json/state");
  if (!state || !cJSON_IsArray(field(state.get(), "seg"))) return false;
  int effect, intensity;
  const auto command = party_state(ip, state.get(), zone, preset, live, epoch, shuffle, follows_volume, effect, intensity);
  if (!command) return false;
  auto &record = saved[ip];
  const auto clean = writable_state(state.get());
  if (integer(state.get(), "pl", -1) >= 0) {
    // WLED cannot resume a running playlist at its exact previous position.
    saved.erase(ip);
    return false;
  }
  record.before = encode(clean.get());
  if (!persist()) {
    saved.erase(ip);
    return false;
  }
  if (!fetch_wled(ip, "/json/state", encode(command.get()))) return false;
  const auto after = fetch_wled(ip, "/json/state");
  if (after) record.expected = encode(writable_state(after.get()).get());
  record.port = port;
  record.active = true;
  record.intensity = intensity;
  record.live_revision = live.revision;
  persist();
  if (shuffle && live.effect.empty()) remember_effect(ip, epoch, effect);
  return true;
}

void refresh_live(const std::string &ip, Saved &record, const cJSON *zone, const cJSON *preset,
                  const LiveLook &live, uint32_t epoch, bool shuffle, bool follows_volume) {
  if (!record.active || !record.resume.empty() || record.live_revision == live.revision) return;
  const auto current = fetch_wled(ip, "/json/state");
  const auto original = parse(record.before);
  if (!current || !original) return;
  int effect, intensity;
  const auto command = party_state(ip, original.get(), zone, preset, live, epoch, shuffle, follows_volume, effect, intensity);
  if (!command) return;
  cJSON_DeleteItemFromObjectCaseSensitive(command.get(), "on");
  cJSON_DeleteItemFromObjectCaseSensitive(command.get(), "bri");
  auto *segments = cJSON_GetObjectItemCaseSensitive(command.get(), "seg");
  cJSON *segment;
  cJSON_ArrayForEach(segment, segments) {
    cJSON_DeleteItemFromObjectCaseSensitive(segment, "on");
    cJSON_DeleteItemFromObjectCaseSensitive(segment, "bri");
    cJSON_DeleteItemFromObjectCaseSensitive(segment, "frz");
  }
  if (!fetch_wled(ip, "/json/state", encode(command.get()))) return;
  const auto after = fetch_wled(ip, "/json/state");
  record.expected = after ? encode(writable_state(after.get()).get()) : "";
  record.intensity = intensity;
  record.live_revision = live.revision;
  record.manual_override = false;
  persist();
  if (shuffle && live.effect.empty()) remember_effect(ip, epoch, effect);
}

void update_pause(const std::string &ip, Saved &record, bool pause, bool fade) {
  if (!record.active || record.expected.empty() || pause == !record.resume.empty()) return;
  const auto current = fetch_wled(ip, "/json/state");
  const auto expected = parse(record.expected);
  if (!current || !expected || !cJSON_Compare(writable_state(current.get()).get(), expected.get(), true))
    return;
  Json command;
  if (pause) {
    command.reset(cJSON_CreateObject());
    if (fade) {
      cJSON_AddNumberToObject(command.get(), "bri", 1);
      cJSON_AddNumberToObject(command.get(), "tt", 15);
    } else {
      auto *segments = cJSON_AddArrayToObject(command.get(), "seg");
      const cJSON *item;
      cJSON_ArrayForEach(item, field(expected.get(), "seg")) {
        auto *entry = cJSON_CreateObject();
        copy_field(entry, item, "id");
        cJSON_AddBoolToObject(entry, "frz", true);
        cJSON_AddItemToArray(segments, entry);
      }
    }
  } else {
    command = parse(record.resume);
    if (!command) return;
    if (fade) cJSON_AddNumberToObject(command.get(), "tt", 10);
  }
  if (!fetch_wled(ip, "/json/state", encode(command.get()))) return;
  if (pause) record.resume = record.expected;
  else record.resume.clear();
  const auto after = fetch_wled(ip, "/json/state");
  record.expected = after ? encode(writable_state(after.get()).get()) : "";
  persist();
}

void update_intensity(const std::string &ip, Saved &record, int target) {
  if (!record.active || record.manual_override || record.expected.empty() || !record.resume.empty() ||
      (std::abs(record.intensity - target) < 3 && target != 0 && target != 255) || record.intensity == target)
    return;
  const auto current = fetch_wled(ip, "/json/state");
  auto expected = parse(record.expected);
  if (!current || !expected) return;
  const auto clean = writable_state(current.get());
  if (!cJSON_Compare(clean.get(), expected.get(), true)) {
    record.manual_override = true;
    return;
  }
  Json change(cJSON_CreateObject());
  auto *delta = cJSON_AddArrayToObject(change.get(), "seg");
  cJSON *item;
  cJSON_ArrayForEach(item, field(expected.get(), "seg")) {
    auto *entry = cJSON_CreateObject();
    copy_field(entry, item, "id");
    cJSON_AddNumberToObject(entry, "ix", target);
    cJSON_AddItemToArray(delta, entry);
    cJSON_DeleteItemFromObjectCaseSensitive(item, "ix");
    cJSON_AddNumberToObject(item, "ix", target);
  }
  if (!fetch_wled(ip, "/json/state", encode(change.get()))) return;
  record.intensity = target;
  record.expected = encode(expected.get());
  persist();
}

bool still_requested() {
  return connected.load() && !suppress_party.load() && (automatic.load() || manual.load());
}

void controller_task(void *) {
  load_journal();
  const auto previous = parse(read_nvs("last_effects"));
  const cJSON *last_effect;
  cJSON_ArrayForEach(last_effect, previous.get()) {
    if (last_effect->string && valid_target(last_effect->string) && cJSON_IsNumber(last_effect))
      previous_effects.emplace(last_effect->string, last_effect->valueint);
  }
  std::string old_config;
  Json cfg;
  bool party = false;
  uint64_t next_attempt = 0, next_mqtt = 0, next_health = 0, next_volume = 0;
  uint32_t current_epoch = 0;
  bool old_paused = false;
  struct Health { bool enabled, reachable; };
  std::map<std::string, Health> reachability;
  unsigned previous_look = 0;
  size_t health_cursor = 0;
  for (;;) {
    maintain_ui();
    auto text = config_text();
    const bool changed = text != old_config;
    bool lighting_changed = false;
    if (changed) {
      auto next = parse(text);
      const auto lighting_keys = {"zones", "port", "presets", "default_preset", "shuffle_effects", "volume_intensity"};
      for (auto *key : lighting_keys)
        lighting_changed |= encode(field(cfg.get(), key)) != encode(field(next.get(), key));
      const bool automatic_changed = flag(cfg.get(), "automatic", true) != flag(next.get(), "automatic", true);
      old_config = std::move(text);
      cfg = std::move(next);
      automatic.store(flag(cfg.get(), "automatic", true));
      use_agc.store(flag(cfg.get(), "agc", true));
      gain_percent.store(integer(cfg.get(), "gain", 100));
      offset_ms.store(integer(cfg.get(), "offset_ms", 0));
      update_mqtt(cfg.get());
      next_attempt = 0;
      if (automatic_changed) suppress_party.store(false);
      if (lighting_changed) {
        for (auto &[ip, record] : saved) record.active = false;
        reachability.clear();
        clear_strobe_targets();
        const cJSON *zone, *device;
        cJSON_ArrayForEach(zone, field(cfg.get(), "zones")) {
          cJSON_ArrayForEach(device, field(zone, "devices"))
            reachability.emplace(str(device, "ip"), Health{flag(zone, "enabled", true), false});
        }
        health_cursor = 0;
      }
    }
    const auto now = uint64_t(esp_timer_get_time());
    const auto last = last_pcm_ms.load();
    const auto gap = last ? uint32_t(now / 1000) - last : UINT32_MAX;
    const bool playing = connected.load() && gap < 250;
    playback_active.store(playing);
    const auto epoch = stream_epoch.load();
    if (playing && epoch != current_epoch) {
      current_epoch = epoch;
      for (auto &[ip, record] : saved) record.active = false;
      next_attempt = 0;
    }
    const auto live = live_look(playing ? current_epoch : 0);
    if (live.revision != previous_look) { previous_look = live.revision; next_attempt = 0; }
    const bool shuffle = flag(cfg.get(), "shuffle_effects");
    const bool follows_volume = flag(cfg.get(), "volume_intensity");
    const bool wanted = still_requested() && (playing || (party && gap < 300000));
    if (wanted != party) next_attempt = 0;
    party = wanted;
    const bool paused = party && !playing && gap >= unsigned(integer(cfg.get(), "pause_ms", 3000));
    const bool fade = str(cfg.get(), "pause") == "fade";
    fading.store(paused && fade);
    if (paused != old_paused) next_attempt = 0;
    old_paused = paused;
    if (!party || lighting_changed)
      for (auto &slot : ports) slot.store(0);

    if (network::is_connected() && now >= next_attempt) {
      next_attempt = now + 5000000;
      for (auto it = saved.begin(); it != saved.end();) {
        if ((!party || !it->second.active) && restore(it->first, it->second)) {
          it = saved.erase(it);
          persist();
        } else {
          ++it;
        }
      }
      if (party && still_requested()) {
        const cJSON *preset = nullptr, *item;
        const auto name = str(cfg.get(), "default_preset");
        cJSON_ArrayForEach(item, field(cfg.get(), "presets")) {
          if (str(item, "name") == name) { preset = item; break; }
        }
        const cJSON *zone;
        cJSON_ArrayForEach(zone, field(cfg.get(), "zones")) {
          if (!flag(zone, "enabled", true) || !preset) continue;
          const auto port = static_cast<uint16_t>(integer(zone, "port", integer(cfg.get(), "port", 11988)));
          const auto *override_ = field(field(preset, "zones"), str(zone, "name").c_str());
          cJSON_ArrayForEach(item, field(zone, "devices")) {
            if (!still_requested()) break;
            auto ip = str(item, "ip");
            const auto prior = saved.find(ip);
            if (prior == saved.end()) enter(ip, port, override_, preset, live, current_epoch, shuffle, follows_volume);
            else if (!paused) refresh_live(ip, prior->second, override_, preset, live, current_epoch, shuffle, follows_volume);
          }
        }
      }
      int active = 0, restoring = 0;
      std::array<uint16_t, 9> wanted{};
      size_t count = 0;
      for (const auto &[ip, record] : saved) {
        if (!party || !record.active) { ++restoring; continue; }
        ++active;
        if (count < wanted.size() && std::find(wanted.begin(), wanted.begin() + count, record.port) == wanted.begin() + count)
          wanted[count++] = record.port;
      }
      if (party && still_requested()) {
        for (auto &[ip, record] : saved) {
          if (!still_requested()) break;
          update_pause(ip, record, paused, fade);
        }
        for (size_t i = 0; i < ports.size(); ++i) ports[i].store(wanted[i]);
      }
      selected_devices.store(active);
      pending_restores.store(restoring);
    }
    if (playing && party && follows_volume && now >= next_volume) {
      next_volume = now + 650000;
      const int intensity = volume_intensity();
      for (auto &[ip, record] : saved) {
        if (!still_requested()) break;
        update_intensity(ip, record, intensity);
      }
    }
    if (!network::is_connected()) {
      reachable_devices.store(0);
      clear_strobe_targets();
    }
    else if (now >= next_health) {
      next_health = now + 2500000;
      if (!reachability.empty()) {
        auto target = reachability.begin();
        std::advance(target, health_cursor++ % reachability.size());
        const auto info = fetch_wled(target->first, "/json/info");
        target->second.reachable = !str(info.get(), "ver").empty();
        const auto local = local_url();
        const bool available = !flag(info.get(), "live") || str(info.get(), "lip") == local.substr(7, local.size() - 8);
        const bool flash = target->second.enabled && target->second.reachable && available;
        set_strobe_target(target->first, flash ? integer(info.get(), "udpport", 21324) : 0,
                          integer(field(info.get(), "leds"), "count", 0));
      }
      reachable_devices.store(std::count_if(reachability.begin(), reachability.end(),
                                            [](const auto &item) { return item.second.reachable; }));
    }
    if (now >= next_mqtt) { next_mqtt = now + 1000000; publish_mqtt(); }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}
Json fetch_wled(const std::string &ip, const char *path, const std::string &body) {
  if (!valid_target(ip)) return {};
  const std::string url = "http://" + ip + path;
  Response reply;
  if (!reply.buffer) return {};
  esp_http_client_config_t config{};
  config.url = url.c_str();
  config.timeout_ms = 2500;
  config.disable_auto_redirect = true;
  config.event_handler = response_event;
  config.buffer_size = 2048;
  config.user_data = &reply;
  auto handle = esp_http_client_init(&config);
  if (!handle) return {};
  esp_http_client_set_header(handle, "Connection", "close");
  if (!body.empty()) {
    esp_http_client_set_method(handle, HTTP_METHOD_POST);
    esp_http_client_set_header(handle, "Content-Type", "application/json");
    esp_http_client_set_post_field(handle, body.c_str(), body.size());
  }
  const auto ret = esp_http_client_perform(handle);
  const int status = esp_http_client_get_status_code(handle);
  esp_http_client_cleanup(handle);
  if (ret != ESP_OK || status < 200 || status >= 300 || reply.overflow) {
    ESP_LOGW("lightsync", "WLED %s %s: %s, HTTP %d, %u bytes%s", ip.c_str(), path,
             esp_err_to_name(ret), status, unsigned(reply.used), reply.overflow ? " (limit exceeded)" : "");
    return {};
  }
  reply.buffer.get()[reply.used] = '\0';
  Json parsed(cJSON_ParseWithLengthOpts(reply.buffer.get(), reply.used + 1, nullptr, true));
  if (!body.empty() && !flag(parsed.get(), "success") && !field(parsed.get(), "seg")) return {};
  return parsed;
}
}  // namespace

Json wled_catalog(const std::string &ip) {
  if (!valid_target(ip)) return {};
  {
    std::lock_guard lock(catalog_mutex);
    const auto item = catalogs.find(ip);
    if (item != catalogs.end() && item->second.json && esp_timer_get_time() - item->second.fetched < 60000000)
      return Json(cJSON_Duplicate(item->second.json.get(), true));
  }
  const auto dictionary = [&ip](const char *path, bool array) -> Json {
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
      auto data = fetch_wled(ip, path);
      if (array ? cJSON_IsArray(data.get()) : cJSON_IsObject(data.get())) return data;
      if (!attempt) vTaskDelay(pdMS_TO_TICKS(40));
    }
    return {};
  };
  const auto info = dictionary("/json/info", false);
  const auto effects = dictionary("/json/effects", true);
  if (str(info.get(), "ver").empty() || !effects) {
    ESP_LOGW("lightsync", "WLED %s catalog invalid (info %d, effects %d)", ip.c_str(), bool(info), bool(effects));
    return {};
  }
  const auto meta = dictionary("/json/fxdata", true);
  const auto palettes = dictionary("/json/palettes", true);
  Json result(cJSON_CreateObject());
  copy_field(result.get(), info.get(), "name");
  copy_field(result.get(), info.get(), "ver");
  copy_field(result.get(), info.get(), "mac");
  if (palettes) cJSON_AddItemToObject(result.get(), "palettes", cJSON_Duplicate(palettes.get(), true));
  auto *filtered = cJSON_AddArrayToObject(result.get(), "effects");
  for (int i = 0; i < cJSON_GetArraySize(effects.get()); ++i) {
    const auto *entry = cJSON_GetArrayItem(effects.get(), i);
    const auto *descr = cJSON_GetArrayItem(meta.get(), i);
    if (!cJSON_IsString(entry)) continue;
    const std::string entry_text = entry->valuestring;
    const std::string details = cJSON_IsString(descr) ? descr->valuestring : entry_text;
    const auto flags = effect_flags(details);
    if (!is_audio_effect(flags)) continue;
    auto *effect = cJSON_CreateObject();
    cJSON_AddNumberToObject(effect, "id", i);
    cJSON_AddStringToObject(effect, "name", entry_text.substr(0, entry_text.find('@')).c_str());
    cJSON_AddStringToObject(effect, "flags", std::string(flags).c_str());
    cJSON_AddStringToObject(effect, "metadata", details.c_str());
    cJSON_AddItemToArray(filtered, effect);
  }
  if (cJSON_GetArraySize(filtered)) {
    std::lock_guard lock(catalog_mutex);
    if (catalogs.size() >= 16 && !catalogs.count(ip)) catalogs.erase(catalogs.begin());
    catalogs[ip] = {esp_timer_get_time(), Json(cJSON_Duplicate(result.get(), true))};
  }
  return result;
}

void start_wled_control() {
  if (xTaskCreatePinnedToCore(controller_task, "lightsync_wled", 8192, nullptr, 2, nullptr, 1) != pdPASS)
    ESP_LOGE("lightsync", "WLED control task could not be started");
}
}  // namespace esphome::light_sync
