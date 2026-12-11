#include "runtime.h"

#include <algorithm>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <mqtt_client.h>
#include "esphome/components/network/util.h"

namespace esphome::light_sync {
namespace {
struct Entity { const char *kind; const char *key; const char *label; int min = 0, max = 0; };
constexpr Entity ENTITIES[] = {
    {"switch", "party", "Partymodus"}, {"switch", "automatic", "Automatischer Partymodus"},
    {"binary_sensor", "connected", "AirPlay verbunden"}, {"binary_sensor", "playing", "Musikwiedergabe"},
    {"select", "preset", "Aktives Preset"}, {"select", "effect", "Effekt"},
    {"select", "palette", "Farbpalette"}, {"number", "brightness", "Helligkeit", 1, 255},
    {"number", "speed", "Geschwindigkeit", 0, 255}, {"number", "intensity", "Intensität", 0, 255},
    {"sensor", "level", "Audiopegel"}, {"number", "gain", "Audioempfindlichkeit", 10, 500},
    {"number", "offset_ms", "Synchronisations-Offset", 0, 1000}, {"sensor", "devices", "Erreichbare WLED-Controller"},
    {"sensor", "rssi", "WLAN-Signalstärke"}, {"sensor", "version", "Firmwareversion"},
    {"sensor", "uptime", "Betriebszeit"}, {"button", "restart", "Neustart"},
};
esp_mqtt_client_handle_t client = nullptr;
std::atomic<bool> online{false}, rediscover{false};
std::string identity, root, availability, broker_description;
Json options, last_catalog;
uint64_t refresh_catalog_at = 0;

bool is_kind(const Entity &e, const char *kind) { return std::string(e.kind) == kind; }

void send(const std::string &topic, const std::string &value, bool retain = true) {
  if (client && online.load())
    esp_mqtt_client_enqueue(client, topic.c_str(), value.c_str(), value.size(), retain ? 1 : 0, retain, true);
}

cJSON *active_preset(const cJSON *cfg) {
  const auto current = str(cfg, "default_preset");
  cJSON *p;
  cJSON_ArrayForEach(p, field(cfg, "presets")) {
    if (str(p, "name") == current) return p;
  }
  return nullptr;
}

void command(const char *topic, size_t topic_size, const char *data, size_t size) {
  if (size > 64) return;
  const std::string full(topic, topic_size), prefix = root + "/set/";
  if (!full.starts_with(prefix)) return;
  const auto key = full.substr(prefix.size());
  const std::string value(data, size);
  if (key == "party" && (value == "ON" || value == "OFF")) {
    manual.store(value == "ON");
    suppress_party.store(value == "OFF");
    return;
  }
  if (key == "restart" && value == "PRESS" && !selected_devices.load() && !pending_restores.load()) esp_restart();
  auto cfg = parse(config_text());
  cJSON *target = cfg.get(), *object = nullptr;
  std::string destination = key;
  if (key == "automatic" && (value == "ON" || value == "OFF")) {
    suppress_party.store(false);
    object = cJSON_CreateBool(value == "ON");
  } else if (key == "preset") {
    const cJSON *p;
    cJSON_ArrayForEach(p, field(cfg.get(), "presets")) {
      if (str(p, "name") == value) object = cJSON_CreateString(value.c_str());
    }
    destination = "default_preset";
  } else if ((key == "effect" || key == "palette") && !value.empty()) {
    target = active_preset(cfg.get());
    object = cJSON_CreateString(value.c_str());
  } else {
    for (const auto &entity : ENTITIES) {
      if (key != entity.key || !is_kind(entity, "number")) continue;
      char *end = nullptr;
      const long number = std::strtol(value.c_str(), &end, 10);
      if (end != value.c_str() && *end == '\0' && number >= entity.min && number <= entity.max) {
        object = cJSON_CreateNumber(number);
        if (key == "brightness" || key == "speed" || key == "intensity") target = active_preset(cfg.get());
      }
    }
  }
  Json owner(object);
  if (!target || !owner) return;
  cJSON_DeleteItemFromObjectCaseSensitive(target, destination.c_str());
  cJSON_AddItemToObject(target, destination.c_str(), owner.release());
  update_config(encode(cfg.get()));
}

void mqtt_event(void *, esp_event_base_t, int32_t event_id, void *data) {
  auto *event = static_cast<esp_mqtt_event_t *>(data);
  if (event_id == MQTT_EVENT_CONNECTED) {
    online.store(true);
    rediscover.store(true);
    esp_mqtt_client_subscribe(event->client, (root + "/set/+").c_str(), 1);
  } else if (event_id == MQTT_EVENT_DISCONNECTED) {
    online.store(false);
  } else if (event_id == MQTT_EVENT_DATA && event->data_len == event->total_data_len && event->topic) {
    command(event->topic, event->topic_len, event->data, event->data_len);
  }
}

void discovery(const cJSON *cfg) {
  for (const auto &entity : ENTITIES) {
    Json config(cJSON_CreateObject());
    const std::string key = entity.key;
    if ((key == "effect" || key == "palette") && cJSON_GetArraySize(field(options.get(), key.c_str())) == 0) continue;
    cJSON_AddStringToObject(config.get(), "name", entity.label);
    cJSON_AddStringToObject(config.get(), "unique_id", (identity + "_" + key).c_str());
    cJSON_AddStringToObject(config.get(), "availability_topic", availability.c_str());
    if (!is_kind(entity, "button"))
      cJSON_AddStringToObject(config.get(), "state_topic", (root + "/state/" + key).c_str());
    if (is_kind(entity, "switch") || is_kind(entity, "select") || is_kind(entity, "number") || is_kind(entity, "button"))
      cJSON_AddStringToObject(config.get(), "command_topic", (root + "/set/" + key).c_str());
    if (is_kind(entity, "number")) {
      cJSON_AddNumberToObject(config.get(), "min", entity.min);
      cJSON_AddNumberToObject(config.get(), "max", entity.max);
      cJSON_AddNumberToObject(config.get(), "step", 1);
    }
    if (is_kind(entity, "select")) {
      auto *values = cJSON_AddArrayToObject(config.get(), "options");
      if (key == "preset") {
        const cJSON *item;
        cJSON_ArrayForEach(item, field(cfg, "presets")) {
          cJSON_AddItemToArray(values, cJSON_CreateString(str(item, "name").c_str()));
        }
      } else {
        const cJSON *item;
        cJSON_ArrayForEach(item, field(options.get(), key.c_str())) cJSON_AddItemToArray(values, cJSON_Duplicate(item, true));
      }
    }
    if (key == "rssi" || key == "uptime" || key == "offset_ms")
      cJSON_AddStringToObject(config.get(), "unit_of_measurement", key == "rssi" ? "dBm" : key == "uptime" ? "s" : "ms");
    auto *device = cJSON_AddObjectToObject(config.get(), "device");
    cJSON_AddItemToArray(cJSON_AddArrayToObject(device, "identifiers"), cJSON_CreateString(identity.c_str()));
    cJSON_AddStringToObject(device, "name", airplay_name().c_str());
    cJSON_AddStringToObject(device, "model", "AirPlay 2 to WLED Bridge");
    cJSON_AddStringToObject(device, "sw_version", "0.1.0");
    cJSON_AddStringToObject(device, "configuration_url", local_url().c_str());
    send(std::string("homeassistant/") + entity.kind + "/" + identity + "/" + key + "/config", encode(config.get()));
  }
  send(availability, "online");
}

void refresh_options(const cJSON *cfg) {
  refresh_catalog_at = esp_timer_get_time() + 60000000ULL;
  const cJSON *zone, *device;
  cJSON_ArrayForEach(zone, field(cfg, "zones")) {
    cJSON_ArrayForEach(device, field(zone, "devices")) {
      auto catalog = wled_catalog(str(device, "ip"));
      if (!catalog) continue;
      if (last_catalog && cJSON_Compare(catalog.get(), last_catalog.get(), true)) return;
      last_catalog.reset(cJSON_Duplicate(catalog.get(), true));
      options.reset(cJSON_CreateObject());
      auto *effects = cJSON_AddArrayToObject(options.get(), "effect");
      const cJSON *item;
      cJSON_ArrayForEach(item, field(catalog.get(), "effects"))
        cJSON_AddItemToArray(effects, cJSON_CreateString(str(item, "name").c_str()));
      if (auto *p = field(catalog.get(), "palettes"))
        cJSON_AddItemToObject(options.get(), "palette", cJSON_Duplicate(p, true));
      rediscover.store(true);
      return;
    }
  }
}
}  // namespace

void update_mqtt(const cJSON *cfg) {
  const auto *mqtt = field(cfg, "mqtt");
  const auto config = encode(mqtt);
  rediscover.store(true);
  if (config == broker_description) return;
  if (client) {
    if (online.load()) esp_mqtt_client_publish(client, availability.c_str(), "offline", 0, 1, true);
    esp_mqtt_client_stop(client);
    esp_mqtt_client_destroy(client);
    client = nullptr;
    online.store(false);
  }
  broker_description = config;
  const auto uri = str(mqtt, "uri");
  if (uri.empty()) return;
  identity = "c_lightsync_" + device_id();
  root = "c-lightsync/" + device_id();
  availability = root + "/availability";
  auto user = str(mqtt, "user"), password = str(mqtt, "password");
  esp_mqtt_client_config_t settings{};
  settings.broker.address.uri = uri.c_str();
  settings.credentials.client_id = identity.c_str();
  settings.credentials.username = user.empty() ? nullptr : user.c_str();
  settings.credentials.authentication.password = password.empty() ? nullptr : password.c_str();
  settings.session.last_will.topic = availability.c_str();
  settings.session.last_will.msg = "offline";
  settings.session.last_will.retain = true;
  settings.session.last_will.qos = 1;
  client = esp_mqtt_client_init(&settings);
  if (!client) return;
  esp_mqtt_client_register_event(client, MQTT_EVENT_ANY, mqtt_event, nullptr);
  esp_mqtt_client_start(client);
}

void publish_mqtt() {
  if (!online.load()) return;
  auto cfg = parse(config_text());
  if (network::is_connected() && uint64_t(esp_timer_get_time()) >= refresh_catalog_at) refresh_options(cfg.get());
  if (rediscover.exchange(false)) discovery(cfg.get());
  const auto *preset = active_preset(cfg.get());
  const auto frame = latest_spectrum();
  int rssi = 0;
  wifi_ap_record_t ap{};
  if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) rssi = ap.rssi;
  const std::pair<const char *, std::string> values[] = {
      {"party", selected_devices.load() ? "ON" : "OFF"}, {"automatic", automatic.load() ? "ON" : "OFF"},
      {"connected", connected.load() ? "ON" : "OFF"}, {"playing", playback_active.load() ? "ON" : "OFF"},
      {"preset", str(cfg.get(), "default_preset")}, {"effect", str(preset, "effect")}, {"palette", str(preset, "palette")},
      {"brightness", std::to_string(integer(preset, "brightness", 128))},
      {"speed", std::to_string(integer(preset, "speed", 100))},
      {"intensity", std::to_string(integer(preset, "intensity", 128))},
      {"level", std::to_string(int(frame.smoothed))}, {"gain", std::to_string(gain_percent.load())},
      {"offset_ms", std::to_string(offset_ms.load())}, {"devices", std::to_string(reachable_devices.load())},
      {"rssi", std::to_string(rssi)}, {"version", "0.1.0"}, {"uptime", std::to_string(esp_timer_get_time() / 1000000)},
  };
  for (const auto &[key, value] : values)
    if (!value.empty()) send(root + "/state/" + key, value, false);
}
}  // namespace esphome::light_sync
