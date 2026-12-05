import os
import esphome.codegen as cg
from esphome.components import esp32
import esphome.config_validation as cv
from esphome.const import CONF_ID

CONF_SCRIPT = "script"
CONF_MAX_INSTRUCTIONS = "max_instructions"
CONF_LIGHT_CONTROLLER = "light_controller"

light_ctrl_ns = cg.esphome_ns.namespace("light_controller")
LightControllerComponent = light_ctrl_ns.class_(
    "LightControllerComponent", cg.Component
)

lua_ns = cg.esphome_ns.namespace("light_scripting_engine")
LightScriptingEngineComponent = lua_ns.class_(
    "LightScriptingEngineComponent", cg.Component
)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(LightScriptingEngineComponent),
        cv.Required(CONF_LIGHT_CONTROLLER): cv.use_id(LightControllerComponent),
        cv.Optional(CONF_SCRIPT, default=""): cv.string,
        cv.Optional(CONF_MAX_INSTRUCTIONS, default=100000): cv.int_range(min=0),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    lua_dir = os.path.join(os.path.dirname(__file__), "lua")
    esp32.add_idf_component(name="lua", path=lua_dir)

    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    ctrl_var = await cg.get_variable(config[CONF_LIGHT_CONTROLLER])
    cg.add(var.set_light_controller(ctrl_var))
    cg.add(var.set_script(config[CONF_SCRIPT]))
    cg.add(var.set_max_instructions(config[CONF_MAX_INSTRUCTIONS]))