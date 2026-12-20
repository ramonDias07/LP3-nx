// lp3-nx (2026-12-11, players' request via memenim, the user: "as gears-nx"): gyro aiming. gears-nx writes the motion
// straight onto the PlayerController's rotation (gears_gyro.cpp, docs/gyro.md); LP3's PlayerController and its offsets
// are not known yet, so here the motion is added to the right stick of the guest's XInput state instead, right after
// each XamInputGetState (the SDK's g_after_input_state, on the game's input thread): the controller's turn speed,
// scaled by lp3_gyro_sensitivity, becomes stick travel past the game's dead zone (lp3_gyro_deadzone), full travel at
// lp3_gyro_full_speed degrees a second. The sensor and the axes as gears-nx: libnx's six-axis sensor of the console
// in handheld, the Pro Controller, the right Joy-Con of a pair or a single Joy-Con; the horizontal turn about the real
// vertical (the accelerometer's gravity), the vertical one about the controller's own left-right axis; the Joy-Cons'
// and the Pro Controller's horizontal sign reversed (gears-nx's checks of 2026-11-21 and 2026-12-01).
#include <switch.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

#include <rex/cvar.h>
#include <rex/input/input.h>
#include <rex/logging.h>

REXCVAR_DEFINE_STRING(lp3_gyro_aiming, "off", "LP3/Input",
                      "Gyro aiming: \"aim\" (the controller's motion turns the view while ZL is held), \"always\" or "
                      "\"off\"");
// lp3-nx (2026-12-16, modelo-menu-port 16/12): sensitivity 300% by default, full stick at 120 degrees a second.
REXCVAR_DEFINE_INT32(lp3_gyro_sensitivity, 300, "LP3/Input", "Gyro aiming: sensitivity in percent");
REXCVAR_DEFINE_BOOL(lp3_gyro_invert_x, false, "LP3/Input", "Gyro aiming: the horizontal turn reversed");
REXCVAR_DEFINE_BOOL(lp3_gyro_invert_y, false, "LP3/Input", "Gyro aiming: the vertical turn reversed");
REXCVAR_DEFINE_INT32(lp3_gyro_deadzone, 24, "LP3/Input",
                     "Gyro aiming: percent of stick travel the game ignores; any turn starts past it");
REXCVAR_DEFINE_INT32(lp3_gyro_full_speed, 120, "LP3/Input",
                     "Gyro aiming: the controller's turn speed (degrees a second, before the sensitivity) that gives "
                     "the full stick");
REXCVAR_DEFINE_BOOL(lp3_gyro_log, false, "LP3/Diagnostics",
                    "Gyro aiming: log the sensor and the stick it gives every 2 s");

namespace rex::kernel::xam {
extern void (*g_after_input_state)(uint32_t user, rex::input::X_INPUT_STATE *state);
}

namespace {

struct Sensor {
  HidNpadIdType id{};
  uint32_t style = 0;
  HidSixAxisSensorHandle handle{};
  float yaw_sign = 1.0f;
  bool started = false;
};
Sensor g_sensor;

// The controller in use (handheld first, else player 1's npad); its sensor started when it changes.
bool PickSensor() {
  struct Choice {
    HidNpadIdType id;
    HidNpadStyleTag style;
    int handles, use;
    float yaw_sign;
  };
  static constexpr Choice kStyles[] = {
      {HidNpadIdType_Handheld, HidNpadStyleTag_NpadHandheld, 1, 0, 1.0f},
      {HidNpadIdType_No1, HidNpadStyleTag_NpadFullKey, 1, 0, -1.0f},
      {HidNpadIdType_No1, HidNpadStyleTag_NpadJoyDual, 2, 1, -1.0f},  // the right Joy-Con
      {HidNpadIdType_No1, HidNpadStyleTag_NpadJoyRight, 1, 0, -1.0f},
      {HidNpadIdType_No1, HidNpadStyleTag_NpadJoyLeft, 1, 0, -1.0f},
  };
  for (const Choice &c : kStyles) {
    if (!(hidGetNpadStyleSet(c.id) & c.style)) continue;
    if (g_sensor.started && g_sensor.id == c.id && g_sensor.style == uint32_t(c.style)) return true;
    if (g_sensor.started) hidStopSixAxisSensor(g_sensor.handle);
    g_sensor = Sensor{};
    HidSixAxisSensorHandle handles[2]{};
    if (R_FAILED(hidGetSixAxisSensorHandles(handles, c.handles, c.id, c.style)) ||
        R_FAILED(hidStartSixAxisSensor(handles[c.use])))
      return false;
    g_sensor.id = c.id;
    g_sensor.style = uint32_t(c.style);
    g_sensor.handle = handles[c.use];
    g_sensor.yaw_sign = c.yaw_sign;
    g_sensor.started = true;
    REXLOG_INFO("[LP3 gyro] sensor of npad {} style {:X} started", int(c.id), uint32_t(c.style));
    return true;
  }
  return false;
}

// Degrees a second (positive: right, up) into stick travel (-1..1): nothing below the sensor's noise, else past the
// game's dead zone, growing to the full stick at lp3_gyro_full_speed.
float Shape(float dps, float deadzone, float full) {
  constexpr float kNoise = 1.5f;
  const float m = std::fabs(dps);
  if (m < kNoise) return 0.0f;
  const float t = std::min(1.0f, (m - kNoise) / std::max(1.0f, full - kNoise));
  return std::copysign(deadzone + (1.0f - deadzone) * t, dps);
}

int16_t AddStick(int16_t now, float add) {
  return int16_t(std::clamp(float(now) + add * 32767.0f, -32768.0f, 32767.0f));
}

void AfterInputState(uint32_t user, rex::input::X_INPUT_STATE *state) {
  if (user != 0) return;
  const std::string &mode = REXCVAR_GET(lp3_gyro_aiming);
  const bool always = mode == "always";
  if (!always && mode != "aim") return;
  if (!PickSensor()) return;
  HidSixAxisSensorState s{};
  if (hidGetSixAxisSensorStates(g_sensor.handle, &s, 1) == 0) return;
  // The turn speed (1.0 = one revolution a second): horizontal about gravity (the controller's z in free fall).
  const HidVector w = s.angular_velocity, a = s.acceleration;
  const float len = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
  const float about_up = len > 0.3f ? (w.x * a.x + w.y * a.y + w.z * a.z) / len : w.z;
  const float sens = float(REXCVAR_GET(lp3_gyro_sensitivity)) / 100.0f;
  // A turn to the left (counter-clockwise from above, positive about up) is the stick to the left.
  float yaw_dps = -about_up * g_sensor.yaw_sign * 360.0f * sens;
  float pitch_dps = w.x * 360.0f * sens;
  if (REXCVAR_GET(lp3_gyro_invert_x)) yaw_dps = -yaw_dps;
  if (REXCVAR_GET(lp3_gyro_invert_y)) pitch_dps = -pitch_dps;
  const bool aiming = state->gamepad.left_trigger > 30;
  const float deadzone = std::clamp(float(REXCVAR_GET(lp3_gyro_deadzone)) / 100.0f, 0.0f, 0.9f);
  const float full = float(std::max(10, int(REXCVAR_GET(lp3_gyro_full_speed))));
  float sx = 0.0f, sy = 0.0f;
  if (always || aiming) {
    sx = Shape(yaw_dps, deadzone, full);
    sy = Shape(pitch_dps, deadzone, full);
    if (sx != 0.0f) state->gamepad.thumb_rx = AddStick(int16_t(state->gamepad.thumb_rx), sx);
    if (sy != 0.0f) state->gamepad.thumb_ry = AddStick(int16_t(state->gamepad.thumb_ry), sy);
  }
  if (REXCVAR_GET(lp3_gyro_log)) {
    static uint64_t last = 0;
    const uint64_t now = armGetSystemTick();
    if (now - last >= armNsToTicks(2'000'000'000ull)) {
      last = now;
      REXLOG_INFO("[LP3 gyro] {} aim {}; velocity {:.3f} {:.3f} {:.3f}; accel {:.2f} {:.2f} {:.2f}; dps yaw {:.1f} "
                  "pitch {:.1f}; stick {:.2f} {:.2f}",
                  mode, aiming, w.x, w.y, w.z, a.x, a.y, a.z, yaw_dps, pitch_dps, sx, sy);
    }
  }
}

struct Install {
  Install() { rex::kernel::xam::g_after_input_state = &AfterInputState; }
} g_install;

}  // namespace
