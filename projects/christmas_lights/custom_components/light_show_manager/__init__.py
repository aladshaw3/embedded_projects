from pathlib import Path
import re

import esphome.codegen as cg
from esphome.components import esp32, mqtt, select, text_sensor, web_server_base
import esphome.config_validation as cv
from esphome.const import CONF_ID
from esphome.core import CORE

AUTO_LOAD = ["select"]

light_scripting_engine_ns = cg.esphome_ns.namespace("light_scripting_engine")
LightScriptingEngineComponent = light_scripting_engine_ns.class_(
    "LightScriptingEngineComponent"
)

light_controller_ns = cg.esphome_ns.namespace("light_controller")
LightControllerComponent = light_controller_ns.class_(
    "LightControllerComponent", cg.Component
)

light_show_ns = cg.esphome_ns.namespace("light_show")
LightShowManager = light_show_ns.class_("LightShowManager", cg.Component)
LightShowWebHandler = light_show_ns.class_("LightShowWebHandler", cg.Component)
LightShowScriptSelect = light_show_ns.class_(
    "LightShowScriptSelect", select.Select, cg.Component
)
LightShowMqttHandler = light_show_ns.class_("LightShowMqttHandler", cg.Component)
LightShowSdcardStorage = light_show_ns.class_(
    "LightShowSdcardStorage", cg.Component
)

CONF_LIGHT_SCRIPTING_ENGINE_ID = "light_scripting_engine_id"
CONF_LIGHT_CONTROLLER_ID = "light_controller_id"
CONF_MAX_SCRIPT_SIZE = "max_script_size"
CONF_MAX_VRAM_SNAP_SIZE = "max_vram_snap_size"

CONF_WEB_HANDLER = "web_handler"
CONF_WEB_SERVER_ID = "web_server_id"
CONF_STUDIO_LINK_ID = "studio_link_id"
CONF_SCRIPT_SELECT_ID = "script_select_id"

CONF_MQTT_HANDLER = "mqtt_handler"
CONF_MQTT_ID = "mqtt_id"
CONF_BASE_TOPIC = "base_topic"

CONF_SDCARD_STORAGE = "sdcard_storage"
CONF_MOUNT_PATH = "mount_path"

SCRIPT_SELECT_SCHEMA = select.select_schema(LightShowScriptSelect)

WEB_HANDLER_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(LightShowWebHandler),
        cv.Required(CONF_WEB_SERVER_ID): cv.use_id(web_server_base.WebServerBase),
        cv.Optional(CONF_STUDIO_LINK_ID): cv.use_id(text_sensor.TextSensor),
        cv.Optional(CONF_SCRIPT_SELECT_ID): cv.Any(
            cv.declare_id(LightShowScriptSelect),
            SCRIPT_SELECT_SCHEMA,
        ),
    }
).extend(cv.COMPONENT_SCHEMA)

MQTT_HANDLER_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(LightShowMqttHandler),
        cv.Required(CONF_MQTT_ID): cv.use_id(mqtt.MQTTClientComponent),
        cv.Optional(CONF_BASE_TOPIC, default="light_show"): cv.string,
    }
).extend(cv.COMPONENT_SCHEMA)

SDCARD_STORAGE_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(LightShowSdcardStorage),
        cv.Required(CONF_MOUNT_PATH): cv.string,
    }
).extend(cv.COMPONENT_SCHEMA)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(LightShowManager),
        cv.Required(CONF_LIGHT_SCRIPTING_ENGINE_ID): cv.use_id(
            LightScriptingEngineComponent
        ),
        cv.Optional(CONF_LIGHT_CONTROLLER_ID): cv.use_id(LightControllerComponent),
        cv.Optional(CONF_MAX_SCRIPT_SIZE, default=1048576): cv.int_range(
            min=1024, max=16777216
        ),
        cv.Optional(CONF_MAX_VRAM_SNAP_SIZE, default=262144): cv.int_range(
            min=1024, max=16777216
        ),
        cv.Optional(CONF_WEB_HANDLER): WEB_HANDLER_SCHEMA,
        cv.Optional(CONF_MQTT_HANDLER): MQTT_HANDLER_SCHEMA,
        cv.Optional(CONF_SDCARD_STORAGE): SDCARD_STORAGE_SCHEMA,
    }
).extend(cv.COMPONENT_SCHEMA)


def _compact_html(html: str) -> str:
  no_comments = re.sub(r"<!--(?!\[if).*?-->", "", html, flags=re.DOTALL)
  collapsed = re.sub(r">\s+<", "><", no_comments)
  return re.sub(r"[ \t\r\n]+", " ", collapsed).strip()


def _compact_js(js: str) -> str:
  # Strip comments while preserving strings, template literals, and regex literals
  out = []
  i = 0
  n = len(js)
  quote = None
  in_regex = False
  in_regex_class = False

  while i < n:
    ch = js[i]
    nxt = js[i + 1] if i + 1 < n else ""

    if quote is not None:
      out.append(ch)
      if ch == "\\" and i + 1 < n:
        out.append(nxt)
        i += 2
        continue
      if ch == quote:
        quote = None
      i += 1
      continue

    if in_regex:
      out.append(ch)
      if ch == "\\" and i + 1 < n:
        out.append(nxt)
        i += 2
        continue
      if ch == "[" and not in_regex_class:
        in_regex_class = True
      elif ch == "]" and in_regex_class:
        in_regex_class = False
      elif ch == "/" and not in_regex_class:
        in_regex = False
      i += 1
      continue

    if ch in ("'", '"', "`"):
      quote = ch
      out.append(ch)
      i += 1
      continue

    if ch == "/" and nxt == "/":
      while i < n and js[i] != "\n":
        i += 1
      continue

    if ch == "/" and nxt == "*":
      end = js.find("*/", i + 2)
      i = n if end == -1 else end + 2
      out.append("\n")
      continue

    if ch == "/":
      prev_non_ws = ""
      for back in reversed(out):
        if not back.isspace():
          prev_non_ws = back
          break
      if prev_non_ws in (
          "",
          "(",
          "[",
          "{",
          ",",
          ":",
          ";",
          "=",
          "!",
          "&",
          "|",
          "?",
          "+",
          "-",
          "*",
          "/",
          "^",
          "%",
          "~",
          "<",
          ">",
      ):
        in_regex = True
        in_regex_class = False
        out.append(ch)
        i += 1
        continue

    out.append(ch)
    i += 1

  compact = "".join(out)
  result = []
  in_tick = False
  line_buf = []
  for ch in compact:
    if ch == "`":
      in_tick = not in_tick
    if ch == "\n" and not in_tick:
      s = "".join(line_buf).strip()
      if s:
        result.append(s)
      line_buf = []
    else:
      line_buf.append(ch)
  tail = "".join(line_buf).strip()
  if tail:
    result.append(tail)
  return "\n".join(result)


def _write_web_ui_artifact() -> Path:
  component_dir = Path(__file__).resolve().parent
  web_dir = component_dir / "web"
  html_path = web_dir / "studio.html"
  js_path = web_dir / "studio.js"

  html_raw = html_path.read_text(encoding="utf-8") if html_path.exists() else ""
  js_raw = js_path.read_text(encoding="utf-8") if js_path.exists() else ""

  js_compact = _compact_js(js_raw)
  combined_html = html_raw.replace("__STUDIO_JS__", js_compact)
  html_compact = _compact_html(combined_html)

  header_content = f"""#pragma once

namespace esphome {{
namespace lua_web {{

static const char LUA_WEB_UI_HTML[] = R"LSH_UI({html_compact})LSH_UI";

}}  // namespace lua_web
}}  // namespace esphome
"""

  comp_header = component_dir / "light_show_web_ui.h"
  comp_header.write_text(header_content, encoding="utf-8")

  build_header = (
      Path(CORE.build_path)
      / "src"
      / "esphome"
      / "components"
      / "light_show_manager"
      / "light_show_web_ui.h"
  )
  if build_header.parent.exists():
    build_header.write_text(header_content, encoding="utf-8")

  return comp_header


async def to_code(config):
  _write_web_ui_artifact()

  mgr = cg.new_Pvariable(
      config[CONF_ID],
      config[CONF_MAX_SCRIPT_SIZE],
      config[CONF_MAX_VRAM_SNAP_SIZE],
  )
  await cg.register_component(mgr, config)

  engine = await cg.get_variable(config[CONF_LIGHT_SCRIPTING_ENGINE_ID])
  cg.add(mgr.set_scripting_engine(engine))

  if CONF_LIGHT_CONTROLLER_ID in config:
    controller = await cg.get_variable(config[CONF_LIGHT_CONTROLLER_ID])
    cg.add(mgr.set_controller(controller))

  if CONF_SDCARD_STORAGE in config:
    esp32.add_idf_component(name="esp_driver_sdmmc", components=[], path=None)
    storage_cfg = config[CONF_SDCARD_STORAGE]
    storage = cg.new_Pvariable(
        storage_cfg[CONF_ID], config[CONF_MAX_SCRIPT_SIZE]
    )
    await cg.register_component(storage, storage_cfg)
    cg.add(storage.set_mount_path(storage_cfg[CONF_MOUNT_PATH]))
    cg.add(mgr.set_storage(storage))

  if CONF_WEB_HANDLER in config:
    web_cfg = config[CONF_WEB_HANDLER]
    web = cg.new_Pvariable(web_cfg[CONF_ID])
    await cg.register_component(web, web_cfg)
    web_server = await cg.get_variable(web_cfg[CONF_WEB_SERVER_ID])
    cg.add(web.set_web_server(web_server))
    cg.add(web.set_manager(mgr))

    if CONF_STUDIO_LINK_ID in web_cfg:
      link = await cg.get_variable(web_cfg[CONF_STUDIO_LINK_ID])
      cg.add(web.set_studio_link(link))

    if CONF_SCRIPT_SELECT_ID in web_cfg:
      raw_sel = web_cfg[CONF_SCRIPT_SELECT_ID]
      sel_id = raw_sel[CONF_ID] if isinstance(raw_sel, dict) else raw_sel
      sel = cg.new_Pvariable(sel_id)
      cg.add(sel.set_manager(mgr))
      cg.add(web.set_script_select(sel))

  if CONF_MQTT_HANDLER in config:
    mqtt_cfg = config[CONF_MQTT_HANDLER]
    mqtt_h = cg.new_Pvariable(mqtt_cfg[CONF_ID])
    await cg.register_component(mqtt_h, mqtt_cfg)
    mqtt_client = await cg.get_variable(mqtt_cfg[CONF_MQTT_ID])
    cg.add(mqtt_h.set_mqtt_client(mqtt_client))
    cg.add(mqtt_h.set_base_topic(mqtt_cfg[CONF_BASE_TOPIC]))
    cg.add(mqtt_h.set_manager(mgr))