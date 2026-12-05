import esphome.codegen as cg
from esphome.components import esp32, select, text_sensor, web_server_base
from esphome.components.web_server_base import CONF_WEB_SERVER_BASE_ID
import esphome.config_validation as cv
from esphome.const import CONF_ID, ENTITY_CATEGORY_CONFIG, ENTITY_CATEGORY_DIAGNOSTIC
from ..lua_engine import LuaEngineComponent

AUTO_LOAD = ["text_sensor", "select"]
DEPENDENCIES = ["web_server_base", "lua_engine"]

CONF_LUA_ENGINE_ID = "lua_engine_id"
CONF_MAX_SCRIPT_SIZE = "max_script_size"
CONF_SD_MOUNT_PATH = "sd_mount_path"
CONF_DEFAULT_SCRIPT = "default_script"
CONF_STUDIO_LINK = "studio_link"
CONF_SCRIPT_SELECT = "script_select"

lua_web_ns = cg.esphome_ns.namespace("lua_web")
LuaWebComponent = lua_web_ns.class_("LuaWebComponent", cg.Component)
LuaScriptSelect = lua_web_ns.class_("LuaScriptSelect", select.Select)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(LuaWebComponent),
        cv.GenerateID(CONF_WEB_SERVER_BASE_ID): cv.use_id(web_server_base.WebServerBase),
        cv.Required(CONF_LUA_ENGINE_ID): cv.use_id(LuaEngineComponent),
        cv.Optional(CONF_MAX_SCRIPT_SIZE, default="1MB"): cv.validate_bytes,
        cv.Optional(CONF_SD_MOUNT_PATH): cv.string,
        cv.Optional(CONF_DEFAULT_SCRIPT, default="main.lua"): cv.string,
        cv.Optional(CONF_STUDIO_LINK, default={"name": "Lua Studio"}): text_sensor.text_sensor_schema(
            icon="mdi:code-braces",
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
        cv.Optional(CONF_SCRIPT_SELECT, default={"name": "Lua Active Script"}): select.select_schema(
            LuaScriptSelect,
            icon="mdi:file-code",
            entity_category=ENTITY_CATEGORY_CONFIG,
        ),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    esp32.include_builtin_idf_component("fatfs")
    esp32.include_builtin_idf_component("sdmmc")

    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    web = await cg.get_variable(config[CONF_WEB_SERVER_BASE_ID])
    engine = await cg.get_variable(config[CONF_LUA_ENGINE_ID])

    cg.add(var.set_web_server(web))
    cg.add(var.set_lua_engine(engine))
    cg.add(var.set_max_script_size(config[CONF_MAX_SCRIPT_SIZE]))

    # Auto-register clickable "Lua Studio" URL on the main ESPHome dashboard
    link_sensor = await text_sensor.new_text_sensor(config[CONF_STUDIO_LINK])
    cg.add(var.set_studio_link(link_sensor))

    if CONF_SD_MOUNT_PATH in config:
        cg.add(var.set_sd_mount_path(config[CONF_SD_MOUNT_PATH]))
        cg.add(var.set_default_script(config[CONF_DEFAULT_SCRIPT]))

        # Auto-register script-switcher dropdown when SD card storage is enabled
        sel = await select.new_select(config[CONF_SCRIPT_SELECT], options=[config[CONF_DEFAULT_SCRIPT]])
        cg.add(sel.set_parent(var))
        cg.add(var.set_script_select(sel))
