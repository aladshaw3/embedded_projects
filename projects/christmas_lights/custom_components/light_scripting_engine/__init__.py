import os
import esphome.codegen as cg
from esphome.components import esp32, light
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_NAME

AUTO_LOAD = ["light"]

CONF_SCRIPT = "script"
CONF_MAX_INSTRUCTIONS = "max_instructions"
CONF_LIGHTS = "lights"

lua_ns = cg.esphome_ns.namespace("light_scripting_engine")
LightScriptingEngineComponent = lua_ns.class_("LightScriptingEngineComponent",
                                   cg.Component)

LIGHT_ENTRY_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_NAME): cv.string,
        cv.Required(CONF_ID): cv.use_id(light.LightState),
    }
)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(LightScriptingEngineComponent),
        cv.Optional(CONF_SCRIPT, default=""): cv.string,
        cv.Optional(CONF_MAX_INSTRUCTIONS, default=100000): cv.int_range(min=0),
        cv.Optional(CONF_LIGHTS, default=[]): cv.ensure_list(LIGHT_ENTRY_SCHEMA),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    lua_dir = os.path.join(os.path.dirname(__file__), "lua")
    esp32.add_idf_component(name="lua", path=lua_dir)

    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    cg.add(var.set_script(config[CONF_SCRIPT]))
    cg.add(var.set_max_instructions(config[CONF_MAX_INSTRUCTIONS]))

    for entry in config[CONF_LIGHTS]:
        light_var = await cg.get_variable(entry[CONF_ID])
        cg.add(var.add_light(entry[CONF_NAME], light_var))
