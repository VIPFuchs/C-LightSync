#include "runtime.h"
#include "light_sync.h"
#include "dashboard.h"
#include <cstring>
#include <esp_http_server.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <esp_app_format.h>
#include <esp_app_desc.h>
#include <esp_image_format.h>
#include <esp_ota_ops.h>
#include <esp_timer.h>
#include <mdns.h>

#include <lwip/sockets.h>
#include "esphome/core/preferences.h"
#include "esphome/core/application.h"
#include "esphome/components/network/util.h"
#include "esphome/core/log.h"

namespace esphome::light_sync {
namespace {
Bridge *wifi_manager;
httpd_handle_t dashboard_server = nullptr;
int64_t next_start = 0;

bool valid_web_host(httpd_req_t *request) {
  // Restrict browser requests to this device's own addresses.
  char header[128]{};
  if (httpd_req_get_hdr_value_str(request, "Host", header, sizeof(header)) != ESP_OK) return false;
  std::string host(header);
  if (host.ends_with(":80")) host.resize(host.size() - 3);
  const auto url = local_url();
  return host == url.substr(7, url.size() - 8) ||
         host == std::string(App.get_name().c_str()) + ".local" ||
         host == std::string(App.get_name().c_str());
}

esp_err_t send_json(httpd_req_t *request, const std::string &text) {
  httpd_resp_set_hdr(request, "Cache-Control", "no-store");
  httpd_resp_set_type(request, "application/json");
  return httpd_resp_send(request, text.data(), text.size());
}

esp_err_t invalid(httpd_req_t *request, const char *why) {
  return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, why);
}

std::string body(httpd_req_t *request) {
  char type[64]{};
  if (request->content_len <= 0 || request->content_len > 12000 ||
      httpd_req_get_hdr_value_str(request, "Content-Type", type, sizeof(type)) != ESP_OK ||
      std::strncmp(type, "application/json", 16) != 0) return {};
  std::string result(request->content_len, '\0');
  size_t offset = 0;
  while (offset < result.size()) {
    const int count = httpd_req_recv(request, result.data() + offset, result.size() - offset);
    if (count <= 0) return {};
    offset += count;
  }
  return result;
}

esp_err_t discover(httpd_req_t *request) {
  mdns_result_t *results = nullptr;
  Json array(cJSON_CreateArray());
  if (mdns_query_ptr("_wled", "_tcp", 1600, 16, &results) == ESP_OK) {
    for (auto *r = results; r; r = r->next) {
      for (auto *a = r->addr; a; a = a->next) {
        if (a->addr.type != ESP_IPADDR_TYPE_V4) continue;
        char ip[16];
        inet_ntop(AF_INET, &a->addr.u_addr.ip4, ip, sizeof(ip));
        if (!valid_target(ip)) continue;
        auto *device = cJSON_CreateObject();
        cJSON_AddStringToObject(device, "name", r->instance_name ? r->instance_name : r->hostname ? r->hostname : ip);
        cJSON_AddStringToObject(device, "ip", ip);
        cJSON_AddItemToArray(array.get(), device);
        break;
      }
    }
  }
  if (results) mdns_query_results_free(results);
  return send_json(request, encode(array.get()));
}

esp_err_t send_live_look(httpd_req_t *request) {
  const auto look = live_look();
  Json response(cJSON_CreateObject());
  cJSON_AddStringToObject(response.get(), "effect", look.effect.c_str());
  cJSON_AddStringToObject(response.get(), "palette", look.palette.c_str());
  cJSON_AddStringToObject(response.get(), "color", look.color.c_str());
  cJSON_AddNumberToObject(response.get(), "revision", look.revision);
  cJSON_AddBoolToObject(response.get(), "bass", bass_strobe_enabled());
  cJSON_AddBoolToObject(response.get(), "white", look.white);
  return send_json(request, encode(response.get()));
}

esp_err_t get(httpd_req_t *request) {
  if (!valid_web_host(request)) return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN, "Dashboard-Adresse ungültig");
  const std::string uri = request->uri;
  if (uri == "/") {
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    httpd_resp_set_hdr(request, "Content-Security-Policy", "default-src 'self'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; frame-ancestors 'none'");
    return httpd_resp_send(request, DASHBOARD, sizeof(DASHBOARD) - 1);
  }
  if (uri == "/api/discover") return discover(request);
  if (uri == "/api/live") return send_live_look(request);
  if (uri.starts_with("/api/catalog?")) {
    char query[80], ip[24];
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "ip", ip, sizeof(ip)) != ESP_OK || !valid_target(ip))
      return invalid(request, "Ungültige lokale IPv4-Adresse");
    auto result = wled_catalog(ip);
    if (!result) return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, "WLED nicht erreichbar");
    std::unique_ptr<char, decltype(&cJSON_free)> encoded(cJSON_PrintUnformatted(result.get()), cJSON_free);
    if (!encoded) return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Speicher für WLED-Katalog fehlt");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_type(request, "application/json");
    return httpd_resp_sendstr(request, encoded.get());
  }
  if (uri == "/api/config") {
    auto root = parse(config_text());
    cJSON_DeleteItemFromObjectCaseSensitive(cJSON_GetObjectItemCaseSensitive(root.get(), "mqtt"), "password");
    return send_json(request, encode(root.get()));
  }
  if (uri == "/api/status") {
    const auto frame = latest_spectrum();
    Json root(cJSON_CreateObject());
    cJSON_AddStringToObject(root.get(), "name", airplay_name().c_str());
    cJSON_AddStringToObject(root.get(), "id", device_id().c_str());
    cJSON_AddStringToObject(root.get(), "version", "0.1.0");
    cJSON_AddBoolToObject(root.get(), "connected", connected.load());
    cJSON_AddBoolToObject(root.get(), "playing", playback_active.load());
    cJSON_AddBoolToObject(root.get(), "party", selected_devices.load() > 0);
    cJSON_AddBoolToObject(root.get(), "manual", manual.load());
    cJSON_AddNumberToObject(root.get(), "devices", selected_devices.load());
    cJSON_AddNumberToObject(root.get(), "reachable", reachable_devices.load());
    cJSON_AddNumberToObject(root.get(), "pending_restore", pending_restores.load());
    cJSON_AddNumberToObject(root.get(), "level", frame.smoothed);
    cJSON_AddNumberToObject(root.get(), "airplay_volume_pct", airplay_volume.load());
    cJSON_AddNumberToObject(root.get(), "live_revision", live_look().revision);
    cJSON_AddBoolToObject(root.get(), "bass_strobe", bass_strobe_enabled());
    cJSON_AddNumberToObject(root.get(), "bass", frame.bass);
    cJSON_AddBoolToObject(root.get(), "beat", frame.beat);
    cJSON_AddNumberToObject(root.get(), "uptime", esp_timer_get_time() / 1000000);
    cJSON_AddNumberToObject(root.get(), "free_heap", esp_get_free_heap_size());
    cJSON_AddNumberToObject(root.get(), "free_internal", heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(root.get(), "largest_internal", heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    auto *bands = cJSON_AddArrayToObject(root.get(), "bands");
    for (const auto bin : frame.bands) cJSON_AddItemToArray(bands, cJSON_CreateNumber(bin));
    return send_json(request, encode(root.get()));
  }
  return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, "Unbekannter Pfad");
}

esp_err_t ota_upload(httpd_req_t *request) {
  if (playback_active.load() || selected_devices.load() || pending_restores.load())
    return invalid(request, "Wiedergabe und Partymodus vor OTA beenden");
  const auto *partition = esp_ota_get_next_update_partition(nullptr);
  constexpr size_t header_size = sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t);
  constexpr size_t descriptor_end = header_size + sizeof(esp_app_desc_t);
  char content_type[64]{};
  if (!partition || request->content_len < descriptor_end || request->content_len > partition->size ||
      httpd_req_get_hdr_value_str(request, "Content-Type", content_type, sizeof(content_type)) != ESP_OK ||
      std::strcmp(content_type, "application/octet-stream") != 0)
    return invalid(request, "C-LightSync-OTA-Binärdatei erforderlich");
  uint8_t buffer[2048];
  size_t used = 0;
  while (used < descriptor_end) {
    int got = httpd_req_recv(request, reinterpret_cast<char *>(buffer) + used, descriptor_end - used);
    if (got <= 0) return invalid(request, "Upload unterbrochen");
    used += got;
  }
  esp_app_desc_t descriptor;
  std::memcpy(&descriptor, buffer + header_size, sizeof(descriptor));
  if (buffer[0] != ESP_IMAGE_HEADER_MAGIC || descriptor.magic_word != ESP_APP_DESC_MAGIC_WORD ||
      std::strncmp(descriptor.project_name, "c-lightsync", sizeof(descriptor.project_name)) != 0)
    return invalid(request, "Falsches Firmware-Image");
  esp_ota_handle_t ota;
  if (esp_ota_begin(partition, request->content_len, &ota) != ESP_OK)
    return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA konnte nicht gestartet werden");
  auto error = esp_ota_write(ota, buffer, used);
  while (error == ESP_OK && used < request->content_len) {
    const size_t remaining = request->content_len - used;
    const int got = httpd_req_recv(request, reinterpret_cast<char *>(buffer),
                                 remaining < sizeof(buffer) ? remaining : sizeof(buffer));
    if (got <= 0) { error = ESP_FAIL; break; }
    error = esp_ota_write(ota, buffer, got);
    used += got;
  }
  if (error != ESP_OK) {
    esp_ota_abort(ota);
    return invalid(request, "OTA-Upload fehlgeschlagen");
  }
  if (esp_ota_end(ota) != ESP_OK || esp_ota_set_boot_partition(partition) != ESP_OK)
    return invalid(request, "OTA-Image konnte nicht aktiviert werden");
  send_json(request, R"({"ok":true})");
  vTaskDelay(pdMS_TO_TICKS(350));
  esp_restart();
  return ESP_OK;
}

esp_err_t post(httpd_req_t *request) {
  if (!valid_web_host(request)) return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN, "Dashboard-Adresse ungültig");
  const std::string uri = request->uri;
  if (uri == "/api/ota") return ota_upload(request);
  const auto data = parse(body(request));
  if (!cJSON_IsObject(data.get())) return invalid(request, "JSON-Objekt erforderlich");
  if (uri == "/api/live") {
    if (!set_live_look(data.get())) return invalid(request, "Live-Auswahl ungültig");
    return send_live_look(request);
  } else if (uri == "/api/strobe") {
    const auto *bass = field(data.get(), "bass");
    if (bass && !cJSON_IsBool(bass)) return invalid(request, "bass benötigt true oder false");
    if (bass) set_bass_strobe(cJSON_IsTrue(bass));
    if (flag(data.get(), "pulse")) request_strobe();
    return send_live_look(request);
  } else if (uri == "/api/config") {
    auto *mqtt = cJSON_GetObjectItemCaseSensitive(data.get(), "mqtt");
    if (cJSON_IsObject(mqtt) && !field(mqtt, "password")) {
      const auto old = parse(config_text());
      const auto *old_mqtt = field(old.get(), "mqtt");
      const auto pass = str(old_mqtt, "password");
      if (!pass.empty() && str(mqtt, "uri") == str(old_mqtt, "uri") && str(mqtt, "user") == str(old_mqtt, "user"))
        cJSON_AddStringToObject(mqtt, "password", pass.c_str());
    }
    if (!update_config(encode(data.get()))) return invalid(request, "Konfiguration ungültig oder Speicher voll");
  } else if (uri == "/api/party") {
    if (!cJSON_IsBool(field(data.get(), "on"))) return invalid(request, "on benötigt true oder false");
    manual.store(flag(data.get(), "on"));
    suppress_party.store(!manual.load());
  } else if (uri == "/api/wifi") {
    const auto ssid = str(data.get(), "ssid"), password = str(data.get(), "password");
    if (ssid.empty() || ssid.size() > 32 || password.size() > 64 ||
        (!password.empty() && password.size() < 8) || selected_devices.load() || pending_restores.load())
      return invalid(request, "WLAN-Daten prüfen oder zuerst den Partymodus beenden");
    wifi_manager->change_wifi(ssid, password);
  } else if (uri == "/api/restart" || uri == "/api/reset") {
    if (selected_devices.load() || pending_restores.load()) return invalid(request, "Erst Partymodus beenden und Wiederherstellung abwarten");
    if (uri == "/api/reset") {
      if (!flag(data.get(), "confirm") || !write_nvs("config", "") || !write_nvs("journal", "") ||
          !write_nvs("last_effects", "") || !write_nvs("white_ch", "") ||
          !global_preferences->reset()) return invalid(request, "Reset konnte nicht abgeschlossen werden");
    }
    send_json(request, R"({"ok":true})");
    vTaskDelay(pdMS_TO_TICKS(350));
    esp_restart();
  } else return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, "Unbekannter Pfad");
  return send_json(request, R"({"ok":true})");
}
}  // namespace

void init_ui(Bridge *bridge) { wifi_manager = bridge; }

void maintain_ui() {
  // The ESPHome Wi-Fi setup portal owns port 80 while its access point is running.
  if (!network::is_connected()) {
    if (dashboard_server && httpd_stop(dashboard_server) == ESP_OK) dashboard_server = nullptr;
    next_start = 0;
    return;
  }
  const int64_t now = esp_timer_get_time();
  if (dashboard_server || now < next_start) return;
  next_start = now + 2000000;
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.server_port = 80;
  config.ctrl_port = 32772;  // Separate from the ESPHome captive portal.
  config.stack_size = 10000;
  config.uri_match_fn = httpd_uri_match_wildcard;
  config.max_open_sockets = 4;
  config.lru_purge_enable = true;
  config.recv_wait_timeout = 4;
  httpd_handle_t server = nullptr;
  if (const auto status = httpd_start(&server, &config); status != ESP_OK) {
    ESP_LOGE("lightsync", "Dashboard start failed: %s", esp_err_to_name(status));
    return;
  }
  ESP_LOGI("lightsync", "Dashboard listening on TCP port %u", config.server_port);
  const httpd_uri_t root{.uri="/", .method=HTTP_GET, .handler=get, .user_ctx=nullptr};
  const httpd_uri_t read{.uri="/api/*", .method=HTTP_GET, .handler=get, .user_ctx=nullptr};
  const httpd_uri_t write{.uri="/api/*", .method=HTTP_POST, .handler=post, .user_ctx=nullptr};
  httpd_register_uri_handler(server, &root);
  httpd_register_uri_handler(server, &read);
  httpd_register_uri_handler(server, &write);
  dashboard_server = server;
}
}  // namespace esphome::light_sync
