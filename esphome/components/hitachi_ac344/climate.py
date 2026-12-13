import esphome.codegen as cg
from esphome.components import climate, climate_ir
import esphome.config_validation as cv
from esphome.const import (
    CONF_FAN_MODE,
    CONF_SUPPORTS_COOL,
    CONF_SUPPORTS_HEAT,
    CONF_TEMPERATURE,
)
from esphome.cpp_generator import MockObj, cpp_string_escape
from esphome.types import ConfigType

AUTO_LOAD = ["climate_ir"]

CONF_CUSTOM_COOL = "custom_cool"
CONF_CUSTOM_DRY = "custom_dry"
CONF_CUSTOM_FAN_ONLY = "custom_fan_only"
CONF_CUSTOM_HEAT = "custom_heat"
CONF_HORIZONTAL_POSITION = "horizontal_position"
CONF_MILDEWPROOF = "mildewproof"
CONF_SWING = "swing"

hitachi_ac344_ns = cg.esphome_ns.namespace("hitachi_ac344")
HitachiClimate = hitachi_ac344_ns.class_("HitachiClimate", climate_ir.ClimateIR)
HitachiPreset = hitachi_ac344_ns.struct("HitachiPreset")

HORIZONTAL_POSITIONS = {
    "left_max": hitachi_ac344_ns.HITACHI_AC344_SWINGH_LEFT_MAX,
    "left": hitachi_ac344_ns.HITACHI_AC344_SWINGH_LEFT,
    "middle": hitachi_ac344_ns.HITACHI_AC344_SWINGH_MIDDLE,
    "right": hitachi_ac344_ns.HITACHI_AC344_SWINGH_RIGHT,
    "right_max": hitachi_ac344_ns.HITACHI_AC344_SWINGH_RIGHT_MAX,
}

# The preset name and mode of each key, and the option that turns the mode off
_MODE_PRESETS = (
    (CONF_CUSTOM_COOL, "Cool", "COOL", CONF_SUPPORTS_COOL),
    (CONF_CUSTOM_HEAT, "Heat", "HEAT", CONF_SUPPORTS_HEAT),
    (CONF_CUSTOM_DRY, "Dry", "DRY", None),
    (CONF_CUSTOM_FAN_ONLY, "Fan_only", "FAN_ONLY", None),
)


def _preset_schema(
    *fan_modes: str, fan_mode: str, swing: str, temperature: int | None = None
) -> cv.Schema:
    """The settings of one preset; fan_modes are the speeds the unit has in its mode."""
    schema = cv.Schema(
        {
            cv.Optional(CONF_SWING, default=swing): climate.validate_climate_swing_mode,
            cv.Optional(CONF_FAN_MODE, default=fan_mode): cv.enum(
                {mode: climate.CLIMATE_FAN_MODES[mode] for mode in fan_modes},
                upper=True,
            ),
        }
    )
    if temperature is None:
        return schema
    return schema.extend(
        {
            cv.Optional(CONF_TEMPERATURE, default=temperature): cv.All(
                cv.temperature, cv.int_range(min=16, max=32)
            ),
        }
    )


CONFIG_SCHEMA = climate_ir.climate_ir_with_receiver_schema(HitachiClimate).extend(
    {
        cv.Optional(CONF_HORIZONTAL_POSITION, default="middle"): cv.enum(
            HORIZONTAL_POSITIONS, lower=True
        ),
        cv.Optional(CONF_MILDEWPROOF, default=True): cv.boolean,
        cv.Optional(CONF_CUSTOM_COOL, default={}): _preset_schema(
            "AUTO",
            "QUIET",
            "LOW",
            "MEDIUM",
            "HIGH",
            fan_mode="auto",
            swing="horizontal",
            temperature=28,
        ),
        cv.Optional(CONF_CUSTOM_HEAT, default={}): _preset_schema(
            "AUTO",
            "QUIET",
            "LOW",
            "MEDIUM",
            "HIGH",
            fan_mode="auto",
            swing="off",
            temperature=24,
        ),
        cv.Optional(CONF_CUSTOM_DRY, default={}): _preset_schema(
            "AUTO",
            "QUIET",
            "LOW",
            fan_mode="low",
            swing="horizontal",
            temperature=28,
        ),
        cv.Optional(CONF_CUSTOM_FAN_ONLY, default={}): _preset_schema(
            "QUIET", "LOW", "MEDIUM", "HIGH", fan_mode="low", swing="off"
        ),
    }
)


def _add_presets(var: MockObj, config: ConfigType) -> None:
    """Add the presets that set the mode, then one for each horizontal position."""
    presets: dict[str, tuple[tuple[str, object], ...]] = {
        name: (
            ("temperature", config[key].get(CONF_TEMPERATURE)),
            ("mode", climate.CLIMATE_MODES[mode]),
            ("fan_mode", config[key][CONF_FAN_MODE]),
            ("swing_mode", config[key][CONF_SWING]),
        )
        for key, name, mode, supported in _MODE_PRESETS
        if supported is None or config[supported]
    }
    for position, value in HORIZONTAL_POSITIONS.items():
        presets[position.title()] = (("swing_h", value),)
    table = cg.shared_progmem_array(
        "hitachi_ac344_presets",
        HitachiPreset,
        [
            cg.StructInitializer(
                HitachiPreset,
                ("name", cg.RawExpression(cpp_string_escape(name))),
                *fields,
            )
            for name, fields in presets.items()
        ],
    )
    cg.add(var.set_preset_config(table, len(presets)))
    climate.set_custom_presets(var, list(presets))


async def to_code(config: ConfigType) -> None:
    var = await climate_ir.new_climate_ir(config)
    cg.add(var.set_horizontal_position(config[CONF_HORIZONTAL_POSITION]))
    # The header default is true, so only the false case needs a call
    if not config[CONF_MILDEWPROOF]:
        cg.add(var.set_initial_mildew_proof(False))
    _add_presets(var, config)
