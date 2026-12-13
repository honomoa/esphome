import esphome.codegen as cg
from esphome.components import switch
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_CONFIG
import esphome.final_validate as fv
from esphome.types import ConfigType

from .climate import CONF_MILDEWPROOF, HitachiClimate

CONF_HITACHI_AC344_ID = "hitachi_ac344_id"
CONF_MILDEW_PROOF = "mildew_proof"

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_HITACHI_AC344_ID): cv.use_id(HitachiClimate),
        cv.Required(CONF_MILDEW_PROOF): switch.switch_schema(
            switch.ApplySwitch,
            icon="mdi:shield-check-outline",
            entity_category=ENTITY_CATEGORY_CONFIG,
            default_restore_mode="RESTORE_DEFAULT_ON",
        ),
    }
)


def _final_validate(config: ConfigType) -> None:
    """The switch restores its own state at boot, so turning the function off belongs there."""
    if not fv.get_declaring_config(config[CONF_HITACHI_AC344_ID])[CONF_MILDEWPROOF]:
        raise cv.Invalid(
            f"'{CONF_MILDEWPROOF}: false' on the climate has no effect with this switch; "
            "remove it and set 'restore_mode: RESTORE_DEFAULT_OFF' here instead",
            path=[CONF_MILDEW_PROOF],
        )


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config: ConfigType) -> None:
    hub = await cg.get_variable(config[CONF_HITACHI_AC344_ID])
    switches = switch.sub_switches(config, parent=hub)
    await switches(CONF_MILDEW_PROOF, apply="set_mildew_proof(state)")
