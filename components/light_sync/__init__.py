import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components.esp32 import include_builtin_idf_component, add_idf_sdkconfig_option
from esphome.const import CONF_ID

DEPENDENCIES = ["wifi", "airplay_receiver"]
light_sync_ns = cg.esphome_ns.namespace("light_sync")
Bridge = light_sync_ns.class_("Bridge", cg.Component)
CONFIG_SCHEMA = cv.Schema({
    cv.GenerateID(): cv.declare_id(Bridge),
}).extend(cv.COMPONENT_SCHEMA)

async def to_code(config):
    for name in ("json", "mqtt", "esp_http_client", "esp_http_server"):
        include_builtin_idf_component(name)
    add_idf_sdkconfig_option("CONFIG_LWIP_MAX_SOCKETS", 32)
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
