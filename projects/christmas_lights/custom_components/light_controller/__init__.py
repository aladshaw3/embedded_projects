import os
from esphome import automation
import esphome.codegen as cg
from esphome.components import esp32, light
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_NAME

AUTO_LOAD = ["light"]

CONF_LIGHTS = "lights"
CONF_ON_LOOP = "on_loop"

light_controller_ns = cg.esphome_ns.namespace("light_controller")
LightControllerComponent = light_controller_ns.class_("LightControllerComponent", cg.Component)

LIGHT_ENTRY_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_NAME): cv.string,
        cv.Required(CONF_ID): cv.use_id(light.LightState),
    }
)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(LightControllerComponent),
        cv.Optional(CONF_LIGHTS, default=[]): cv.ensure_list(LIGHT_ENTRY_SCHEMA),
        cv.Optional(CONF_ON_LOOP): automation.validate_automation({}),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    for entry in config[CONF_LIGHTS]:
        light_var = await cg.get_variable(entry[CONF_ID])
        cg.add(var.AddLight(entry[CONF_NAME], light_var))
    cg.add(var.FinishedAdding())

    for conf in config.get(CONF_ON_LOOP, []):
        await automation.build_callback_automation(
            var, "add_on_loop_callback", [], conf
        )