#include <gtest/gtest.h>
#include <array>
#include "esphome/components/hitachi_ac344/hitachi_ac344.h"

namespace esphome::hitachi_ac344::testing {

class CapturingTransmitter : public remote_base::RemoteTransmitterBase {
 public:
  CapturingTransmitter() : RemoteTransmitterBase(nullptr) {}
  const remote_base::RemoteTransmitData &data() const { return this->temp_; }

 protected:
  void send_internal(uint32_t send_times, uint32_t send_wait) override {}
};

class HitachiSwingTest : public ::testing::Test {
 protected:
  void SetUp() override {
    this->climate_.set_transmitter(&this->transmitter_);
    this->climate_.mode = climate::CLIMATE_MODE_COOL;
    this->climate_.target_temperature = 24;
    this->climate_.fan_mode = climate::CLIMATE_FAN_AUTO;
    this->climate_.swing_mode = climate::CLIMATE_SWING_OFF;
  }

  // The byte the frame carries at the given position: the header takes two timings and every bit two more.
  uint8_t frame_byte_(size_t index) const {
    const auto &timings = this->transmitter_.data().get_data();
    uint8_t value = 0;
    for (uint8_t bit = 0; bit < 8; bit++) {
      if (timings[2 + (index * 8 + bit) * 2 + 1] == -static_cast<int32_t>(HITACHI_AC344_ONE_SPACE)) {
        value |= 1 << bit;
      }
    }
    return value;
  }

  uint8_t button_after_swing_(climate::ClimateSwingMode mode) {
    auto call = this->climate_.make_call();
    call.set_swing_mode(mode);
    call.perform();
    return this->frame_byte_(HITACHI_AC344_BUTTON_BYTE);
  }

  // Feed the unit's own frame to the receiver: header, 43 bytes least significant bit first, footer mark.
  void receive_(const std::array<uint8_t, HITACHI_AC344_STATE_LENGTH> &frame) {
    remote_base::RawTimings timings{HITACHI_AC344_HDR_MARK, -static_cast<int32_t>(HITACHI_AC344_HDR_SPACE)};
    for (uint8_t byte : frame) {
      for (uint8_t bit = 0; bit < 8; bit++) {
        timings.push_back(HITACHI_AC344_BIT_MARK);
        timings.push_back(
            -static_cast<int32_t>(byte & (1 << bit) ? HITACHI_AC344_ONE_SPACE : HITACHI_AC344_ZERO_SPACE));
      }
    }
    timings.push_back(HITACHI_AC344_BIT_MARK);
    remote_base::RemoteReceiveData data(timings, 25, remote_base::TOLERANCE_MODE_PERCENTAGE);
    ASSERT_TRUE(static_cast<remote_base::RemoteReceiverListener &>(this->climate_).on_receive(data));
  }

  HitachiClimate climate_;
  CapturingTransmitter transmitter_;
};

TEST_F(HitachiSwingTest, VerticalSwingIsPressedOnlyWhenItChanges) {
  EXPECT_EQ(this->button_after_swing_(climate::CLIMATE_SWING_VERTICAL), HITACHI_AC344_BUTTON_SWINGV);
  EXPECT_EQ(this->button_after_swing_(climate::CLIMATE_SWING_VERTICAL), HITACHI_AC344_BUTTON_POWER);
  EXPECT_EQ(this->button_after_swing_(climate::CLIMATE_SWING_BOTH), HITACHI_AC344_BUTTON_POWER);
  EXPECT_EQ(this->button_after_swing_(climate::CLIMATE_SWING_HORIZONTAL), HITACHI_AC344_BUTTON_SWINGV);
  EXPECT_EQ(this->button_after_swing_(climate::CLIMATE_SWING_OFF), HITACHI_AC344_BUTTON_POWER);
}

TEST_F(HitachiSwingTest, HorizontalSwingTravelsInTheFrameBits) {
  this->button_after_swing_(climate::CLIMATE_SWING_HORIZONTAL);
  EXPECT_EQ(this->frame_byte_(HITACHI_AC344_SWINGH_BYTE) & 0x07, HITACHI_AC344_SWINGH_AUTO);
  this->button_after_swing_(climate::CLIMATE_SWING_OFF);
  EXPECT_EQ(this->frame_byte_(HITACHI_AC344_SWINGH_BYTE) & 0x07, HITACHI_AC344_SWINGH_MIDDLE);
}

TEST_F(HitachiSwingTest, ReceivedFrameResyncsTheVerticalSwingState) {
  // A cooling frame from the remote with vertical swing on: power on, mode cool, swing bit set.
  std::array<uint8_t, HITACHI_AC344_STATE_LENGTH> frame{};
  frame[HITACHI_AC344_POWER_BYTE] = HITACHI_AC344_POWER_ON;
  frame[HITACHI_AC344_MODE_BYTE] = HITACHI_AC344_MODE_COOL | (HITACHI_AC344_FAN_AUTO << 4);
  frame[HITACHI_AC344_TEMP_BYTE] = 24 << HITACHI_AC344_TEMP_OFFSET;
  frame[HITACHI_AC344_SWINGH_BYTE] = HITACHI_AC344_SWINGH_MIDDLE;
  frame[HITACHI_AC344_SWINGV_BYTE] = 1 << HITACHI_AC344_SWINGV_OFFSET;
  // An on_state automation that transmits from the publish inside on_receive must already see the received frame,
  // so its temperature change goes out as a power press and not another swing press.
  bool transmitted = false;
  uint8_t button_from_callback = 0;
  this->climate_.add_on_state_callback([&](climate::Climate &) {
    if (transmitted)
      return;
    transmitted = true;
    auto call = this->climate_.make_call();
    call.set_target_temperature(22);
    call.perform();
    button_from_callback = this->frame_byte_(HITACHI_AC344_BUTTON_BYTE);
  });
  this->receive_(frame);
  EXPECT_EQ(this->climate_.swing_mode, climate::CLIMATE_SWING_VERTICAL);
  EXPECT_TRUE(transmitted);
  EXPECT_EQ(button_from_callback, HITACHI_AC344_BUTTON_POWER);
  EXPECT_EQ(this->button_after_swing_(climate::CLIMATE_SWING_OFF), HITACHI_AC344_BUTTON_SWINGV);
}

TEST_F(HitachiSwingTest, MildewProofSendsItsOwnButtonAndKeepsTheSwingState) {
  EXPECT_EQ(this->button_after_swing_(climate::CLIMATE_SWING_VERTICAL), HITACHI_AC344_BUTTON_SWINGV);
  this->climate_.set_mildew_proof(true);
  EXPECT_EQ(this->frame_byte_(HITACHI_AC344_BUTTON_BYTE), HITACHI_AC344_BUTTON_MILDEWPROOF);
  EXPECT_TRUE(this->climate_.get_mildew_proof());
  EXPECT_EQ(this->button_after_swing_(climate::CLIMATE_SWING_VERTICAL), HITACHI_AC344_BUTTON_POWER);
}

TEST_F(HitachiSwingTest, QuietFanUsesTheMinimumSpeedBothWays) {
  auto call = this->climate_.make_call();
  call.set_fan_mode(climate::CLIMATE_FAN_QUIET);
  call.perform();
  EXPECT_EQ(this->frame_byte_(HITACHI_AC344_FAN_BYTE) >> 4, HITACHI_AC344_FAN_MIN);

  std::array<uint8_t, HITACHI_AC344_STATE_LENGTH> frame{};
  frame[HITACHI_AC344_POWER_BYTE] = HITACHI_AC344_POWER_ON;
  frame[HITACHI_AC344_MODE_BYTE] = HITACHI_AC344_MODE_COOL | (HITACHI_AC344_FAN_HIGH << 4);
  frame[HITACHI_AC344_TEMP_BYTE] = 24 << HITACHI_AC344_TEMP_OFFSET;
  frame[HITACHI_AC344_SWINGH_BYTE] = HITACHI_AC344_SWINGH_MIDDLE;
  this->receive_(frame);
  EXPECT_EQ(this->climate_.fan_mode, climate::CLIMATE_FAN_HIGH);
  frame[HITACHI_AC344_MODE_BYTE] = HITACHI_AC344_MODE_COOL | (HITACHI_AC344_FAN_MIN << 4);
  this->receive_(frame);
  EXPECT_EQ(this->climate_.fan_mode, climate::CLIMATE_FAN_QUIET);
}

TEST_F(HitachiSwingTest, RestoredVerticalSwingSeedsTheTrackedState) {
  static_cast<Component &>(this->climate_).setup();
  EXPECT_EQ(this->button_after_swing_(climate::CLIMATE_SWING_VERTICAL), HITACHI_AC344_BUTTON_SWINGV);

  // After a reboot the unit still swings vertically, so a temperature change must not press the swing button.
  HitachiClimate rebooted;
  rebooted.set_transmitter(&this->transmitter_);
  static_cast<Component &>(rebooted).setup();
  EXPECT_EQ(rebooted.swing_mode, climate::CLIMATE_SWING_VERTICAL);
  auto call = rebooted.make_call();
  call.set_target_temperature(22);
  call.perform();
  EXPECT_EQ(this->frame_byte_(HITACHI_AC344_BUTTON_BYTE), HITACHI_AC344_BUTTON_POWER);
}

TEST_F(HitachiSwingTest, MildewProofIsOnUnlessTurnedOff) {
  const uint8_t mask = 1 << HITACHI_AC344_MILDEWPROOF_OFFSET;
  this->button_after_swing_(climate::CLIMATE_SWING_OFF);
  EXPECT_EQ(this->frame_byte_(HITACHI_AC344_MILDEWPROOF_BYTE) & mask, mask);

  this->climate_.set_initial_mildew_proof(false);
  this->button_after_swing_(climate::CLIMATE_SWING_OFF);
  EXPECT_EQ(this->frame_byte_(HITACHI_AC344_MILDEWPROOF_BYTE) & mask, 0);
}

TEST_F(HitachiSwingTest, VanesPointAtTheHorizontalPositionWhileNotSwinging) {
  this->climate_.set_horizontal_position(HITACHI_AC344_SWINGH_RIGHT);
  const struct {
    climate::ClimateSwingMode swing_mode;
    uint8_t position;
  } cases[] = {
      {climate::CLIMATE_SWING_OFF, HITACHI_AC344_SWINGH_RIGHT},
      {climate::CLIMATE_SWING_HORIZONTAL, HITACHI_AC344_SWINGH_AUTO},
      {climate::CLIMATE_SWING_VERTICAL, HITACHI_AC344_SWINGH_RIGHT},
      {climate::CLIMATE_SWING_BOTH, HITACHI_AC344_SWINGH_AUTO},
      {climate::CLIMATE_SWING_OFF, HITACHI_AC344_SWINGH_RIGHT},
  };
  for (const auto &test : cases) {
    this->button_after_swing_(test.swing_mode);
    EXPECT_EQ(this->frame_byte_(HITACHI_AC344_SWINGH_BYTE) & 0x07, test.position);
  }
}

TEST_F(HitachiSwingTest, PositionFromTheRemoteIsKept) {
  std::array<uint8_t, HITACHI_AC344_STATE_LENGTH> frame{};
  frame[HITACHI_AC344_POWER_BYTE] = HITACHI_AC344_POWER_ON;
  frame[HITACHI_AC344_MODE_BYTE] = HITACHI_AC344_MODE_COOL | (HITACHI_AC344_FAN_AUTO << 4);
  frame[HITACHI_AC344_TEMP_BYTE] = 24 << HITACHI_AC344_TEMP_OFFSET;
  frame[HITACHI_AC344_SWINGH_BYTE] = HITACHI_AC344_SWINGH_LEFT_MAX;
  this->receive_(frame);
  // Swinging carries no position, so the last one stays
  frame[HITACHI_AC344_SWINGH_BYTE] = HITACHI_AC344_SWINGH_AUTO;
  this->receive_(frame);
  EXPECT_EQ(this->climate_.swing_mode, climate::CLIMATE_SWING_HORIZONTAL);
  this->button_after_swing_(climate::CLIMATE_SWING_OFF);
  EXPECT_EQ(this->frame_byte_(HITACHI_AC344_SWINGH_BYTE) & 0x07, HITACHI_AC344_SWINGH_LEFT_MAX);
}

class MildewProofSwitch : public switch_::Switch {
 protected:
  void write_state(bool state) override {}
};

TEST_F(HitachiSwingTest, RemoteChangesMildewProofOnlyWithTheSwitch) {
  // A cooling frame from the remote with mildew proof off
  std::array<uint8_t, HITACHI_AC344_STATE_LENGTH> frame{};
  frame[HITACHI_AC344_POWER_BYTE] = HITACHI_AC344_POWER_ON;
  frame[HITACHI_AC344_MODE_BYTE] = HITACHI_AC344_MODE_COOL | (HITACHI_AC344_FAN_AUTO << 4);
  frame[HITACHI_AC344_TEMP_BYTE] = 24 << HITACHI_AC344_TEMP_OFFSET;
  frame[HITACHI_AC344_SWINGH_BYTE] = HITACHI_AC344_SWINGH_MIDDLE;
  this->receive_(frame);
  EXPECT_TRUE(this->climate_.get_mildew_proof());

  MildewProofSwitch mildew_proof;
  mildew_proof.publish_state(true);
  this->climate_.set_mildew_proof_switch(&mildew_proof);
  this->receive_(frame);
  EXPECT_FALSE(this->climate_.get_mildew_proof());
  EXPECT_FALSE(mildew_proof.state);
}

TEST_F(HitachiSwingTest, SwitchRestoreModeDecidesMildewProofAtBoot) {
  MildewProofSwitch mildew_proof;
  mildew_proof.set_restore_mode(switch_::SWITCH_ALWAYS_OFF);
  this->climate_.set_mildew_proof_switch(&mildew_proof);
  this->climate_.setup();
  EXPECT_FALSE(this->climate_.get_mildew_proof());
}

class HitachiPresetTest : public HitachiSwingTest {
 protected:
  void SetUp() override {
    HitachiSwingTest::SetUp();
    static constexpr HitachiPreset PRESETS[] = {
        {.name = "Heat",
         .temperature = 26,
         .mode = climate::CLIMATE_MODE_HEAT,
         .fan_mode = climate::CLIMATE_FAN_HIGH,
         .swing_mode = climate::CLIMATE_SWING_VERTICAL},
        {.name = "Fan_only", .mode = climate::CLIMATE_MODE_FAN_ONLY, .fan_mode = climate::CLIMATE_FAN_LOW},
        {.name = "Left", .swing_h = HITACHI_AC344_SWINGH_LEFT},
    };
    this->climate_.set_supported_custom_presets({"Heat", "Fan_only", "Left"});
    this->climate_.set_preset_config(PRESETS, 3);
  }

  void select_(const char *preset) { this->climate_.make_call().set_preset(preset).perform(); }
};

TEST_F(HitachiPresetTest, ModePresetSetsEverythingInOneFrame) {
  this->select_("Heat");
  EXPECT_EQ(this->climate_.mode, climate::CLIMATE_MODE_HEAT);
  EXPECT_EQ(this->climate_.target_temperature, 26);
  EXPECT_EQ(this->climate_.fan_mode, climate::CLIMATE_FAN_HIGH);
  EXPECT_EQ(this->climate_.swing_mode, climate::CLIMATE_SWING_VERTICAL);
  EXPECT_FALSE(this->climate_.has_custom_preset());
  EXPECT_EQ(this->frame_byte_(HITACHI_AC344_POWER_BYTE), HITACHI_AC344_POWER_ON);
  EXPECT_EQ(this->frame_byte_(HITACHI_AC344_MODE_BYTE), HITACHI_AC344_MODE_HEAT | (HITACHI_AC344_FAN_HIGH << 4));
  EXPECT_EQ(this->frame_byte_(HITACHI_AC344_TEMP_BYTE) >> HITACHI_AC344_TEMP_OFFSET, 26);
  EXPECT_EQ(this->frame_byte_(HITACHI_AC344_BUTTON_BYTE), HITACHI_AC344_BUTTON_SWINGV);
}

TEST_F(HitachiPresetTest, PresetWithoutTemperatureKeepsIt) {
  this->select_("Fan_only");
  EXPECT_EQ(this->climate_.mode, climate::CLIMATE_MODE_FAN_ONLY);
  EXPECT_EQ(this->climate_.target_temperature, 24);
}

TEST_F(HitachiPresetTest, SettingsInTheSameCallWinOverThePreset) {
  this->climate_.make_call().set_preset("Heat").set_target_temperature(20).perform();
  EXPECT_EQ(this->climate_.mode, climate::CLIMATE_MODE_HEAT);
  EXPECT_EQ(this->climate_.target_temperature, 20);
}

TEST_F(HitachiPresetTest, PositionPresetStopsOnlyTheHorizontalSwingAndStays) {
  this->button_after_swing_(climate::CLIMATE_SWING_BOTH);
  this->select_("Left");
  EXPECT_EQ(this->climate_.mode, climate::CLIMATE_MODE_COOL);
  EXPECT_EQ(this->climate_.swing_mode, climate::CLIMATE_SWING_VERTICAL);
  EXPECT_EQ(this->frame_byte_(HITACHI_AC344_SWINGH_BYTE) & 0x07, HITACHI_AC344_SWINGH_LEFT);
  // The vertical swing goes on, so its toggle must not be pressed
  EXPECT_EQ(this->frame_byte_(HITACHI_AC344_BUTTON_BYTE), HITACHI_AC344_BUTTON_POWER);

  this->climate_.make_call().set_target_temperature(22).perform();
  EXPECT_EQ(this->frame_byte_(HITACHI_AC344_SWINGH_BYTE) & 0x07, HITACHI_AC344_SWINGH_LEFT);
}

}  // namespace esphome::hitachi_ac344::testing
