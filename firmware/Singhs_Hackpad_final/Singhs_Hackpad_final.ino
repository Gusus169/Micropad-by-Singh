/*
  Singh's Hackpad v2 - smoother RGBW and responsive controls

  Board: Seeed XIAO RP2040, Earle Philhower Arduino-Pico core.
  Libraries: Adafruit GFX, SSD1306 and NeoPixel (plus built-in Wire).

  RGB knob: turn = brightness; its own button = next RGB effect.
  Key knob: turn = key mode 1/2/3; its own button = next key mode.
  Push-button pins are swapped from v1 to match the physical rotation pairs.
  Keys: Serial messages plus an OLED key number and live 4x4 key grid.
  Key modes are labelled slots for now, with identical Serial-only behavior.
  Settings reset on reboot. No USB keyboard/HID commands are sent.

  RGB: Clouds, Rainbow, Breathe, Reactive, Aurora, Ocean, Lava, Plasma,
       Ripples, Warm white, Off. Mode changes crossfade for 650 ms.
  Keys are transposed to match physical row-major numbering (1-16).
  LED_MAP preserves the key-to-LED association from v1 after that transpose.
  Change LED_MAP if your physical LED chain uses a different order.
  High precision fades and temporal dithering reduce visible brightness steps.
  If an encoder turns backwards, change its ENCODER_DIRECTION to -1.
  If it takes two detents per action, change its ENCODER_STEPS to 2.
*/

#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_NeoPixel.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>

constexpr uint8_t OLED_SDA = 28;
constexpr uint8_t OLED_SCL = 29;
constexpr uint8_t OLED_ADDRESS = 0x3C;
constexpr uint8_t RGB_PIN = 2;
constexpr uint8_t NUM_LEDS = 16;
constexpr uint16_t SCREEN_WIDTH = 128;
constexpr uint16_t SCREEN_HEIGHT = 64;

// MCP23017 pins, not microcontroller GPIO numbers.
const uint8_t rows[4] = {8, 9, 10, 11};
const uint8_t cols[4] = {12, 13, 14, 15};
constexpr uint8_t RE1_A = 4, RE1_B = 3, RE1_S = 2;
constexpr uint8_t RE2_A = 7, RE2_B = 6, RE2_S = 5;
constexpr uint8_t MCP_ADDRESS = 0x20;

// Logical physical key position -> existing LED chain index.
const uint8_t LED_MAP[16] = {
   0,  4,  8, 12,
   1,  5,  9, 13,
   2,  6, 10, 14,
   3,  7, 11, 15
};
constexpr int8_t ENCODER_DIRECTION[2] = {1, 1};
constexpr uint8_t ENCODER_STEPS[2] = {4, 4};
constexpr uint8_t BRIGHTNESS_STEP = 8;
constexpr uint8_t KEY_MODE_COUNT = 3;
constexpr uint16_t KEY_DEBOUNCE_MS = 12;
constexpr uint16_t BUTTON_DEBOUNCE_MS = 25;
constexpr uint16_t BOOT_DURATION_MS = 1800;
constexpr uint16_t OLED_INTERVAL_MS = 75;
constexpr uint16_t LED_INTERVAL_MS = 8;
constexpr uint16_t MODE_FADE_MS = 650;
constexpr uint16_t I2C_RETRY_MS = 500;
constexpr uint8_t I2C_TIMEOUT_MS = 4;

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire1, -1);
Adafruit_NeoPixel strip(NUM_LEDS, RGB_PIN, NEO_GRBW + NEO_KHZ800);

struct KeyState {
  bool raw = false;
  bool pressed = false;
  bool seen = false;
  uint32_t changedAt = 0;
  uint32_t pulseAt = 0;
};
struct ButtonState {
  bool raw = false;
  bool pressed = false;
  uint32_t changedAt = 0;
};
struct EncoderState {
  uint8_t previous = 0;
  int8_t movement = 0;
};
struct Pixel {
  uint16_t r, g, b, w;
};
enum RgbMode : uint8_t {
  CLOUDS, RAINBOW, BREATHE, REACTIVE, AURORA, OCEAN, LAVA, PLASMA,
  RIPPLES, WARM_WHITE, RGB_OFF, RGB_MODE_COUNT
};
const char *const RGB_NAMES[] = {
  "Clouds", "Rainbow", "Breathe", "Reactive", "Aurora", "Ocean", "Lava",
  "Plasma", "Ripples", "Warm white", "Off"
};

KeyState keys[16];
ButtonState buttons[2];
EncoderState encoders[2];
RgbMode rgbMode = CLOUDS;
uint8_t brightness = 80;
uint8_t keyMode = 0;
int8_t lastKeyPressed = -1;
bool oledReady = false;
bool screenDirty = true;
bool oledSending = false;
uint16_t oledOffset = 0;
uint32_t bootStartedAt = 0;
uint32_t lastOledAt = 0;
uint32_t lastLedAt = 0;
bool booting = true;
bool mcpReady = false;
bool controlsSynced = false;
uint32_t lastMcpAttemptAt = 0;
uint32_t lastOledErrorAt = 0;
bool oledBackingOff = false;
uint32_t modeChangedAt = 0;
bool modeFading = false;
uint16_t smoothBrightness = 80 * 257U;
uint16_t pressGlow[16] = {};
Pixel frameColors[16] = {};
Pixel fadeFrom[16] = {};
uint8_t ditherError[16][4] = {};
uint16_t gammaTable[257];
uint16_t keyDistance[16][16];

// Explicit prototypes keep custom types compatible with Arduino preprocessing.
bool updateButton(ButtonState &button, bool pressed, uint32_t now);
int8_t readEncoder(EncoderState &encoder, uint8_t state, uint8_t steps);
void scanMatrix();
void updateOLED(uint32_t now);
void updateLEDs(uint32_t now);
Pixel hsv16(uint16_t hue, uint8_t saturation, uint16_t value);
Pixel blendPixel(Pixel from, Pixel to, uint16_t amount);
Pixel renderPixel(uint8_t i, uint32_t now, float breatheLevel);

void logMessage(const char *format, ...) {
  // Debug output must not wait for a disconnected or slow Serial Monitor.
  if (!Serial) return;
  char line[80];
  va_list args;
  va_start(args, format);
  int length = vsnprintf(line, sizeof(line), format, args);
  va_end(args);
  if (length > 0 && length < int(sizeof(line)) && Serial.availableForWrite() >= length) {
    Serial.write(reinterpret_cast<const uint8_t *>(line), size_t(length));
  }
}

// Checked MCP23017 bank-0 register access; no allocations on recovery.
bool writeMcp(uint8_t reg, uint8_t value) {
  Wire.beginTransmission(MCP_ADDRESS);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

bool readMcpInputs(uint16_t &value) {
  Wire.beginTransmission(MCP_ADDRESS);
  Wire.write(0x12); // GPIOA, followed by GPIOB with sequential addressing.
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(MCP_ADDRESS, uint8_t(2)) != 2) return false;
  uint8_t a = Wire.read();
  uint8_t b = Wire.read();
  value = uint16_t(a) | (uint16_t(b) << 8);
  return true;
}

bool initializeMcp() {
  Wire.clearTimeoutFlag();
  // IOCON: BANK=0, SEQOP=0. Preload output latch before enabling row outputs.
  bool ok = writeMcp(0x0A, 0x00) && writeMcp(0x15, 0xFF) &&
    writeMcp(0x00, 0xFF) && writeMcp(0x01, 0xF0) && // IODIRA / IODIRB
    writeMcp(0x0C, 0xFF) && writeMcp(0x0D, 0xF0) && // GPPUA / GPPUB
    writeMcp(0x04, 0x00) && writeMcp(0x05, 0x00);   // GPINTENA / GPINTENB
  controlsSynced = false;
  mcpReady = ok;
  screenDirty = true;
  return ok;
}

void inputBusFailed(uint32_t now) {
  mcpReady = false;
  controlsSynced = false;
  lastMcpAttemptAt = now;
  // Do not leave a stale key shown as held after a failed read.
  for (uint8_t i = 0; i < 16; ++i) {
    keys[i].raw = false;
    keys[i].pressed = false;
    keys[i].changedAt = keys[i].pulseAt = now;
  }
  screenDirty = true;
  logMessage("Input I2C error; retrying\n");
}

uint8_t encoderAB(uint8_t gpio, uint8_t pinA, uint8_t pinB) {
  return (((gpio >> pinA) & 1U) << 1) | ((gpio >> pinB) & 1U);
}

bool updateButton(ButtonState &button, bool pressed, uint32_t now) {
  if (pressed != button.raw) {
    button.raw = pressed;
    button.changedAt = now;
  }
  if (pressed != button.pressed && uint32_t(now - button.changedAt) >= BUTTON_DEBOUNCE_MS) {
    button.pressed = pressed;
    return pressed; // One action per press; no repeated actions while held.
  }
  return false;
}

int8_t readEncoder(EncoderState &encoder, uint8_t state, uint8_t steps) {
  // Accumulate valid quadrature transitions. Contact bounce reverses itself.
  static const int8_t transitions[16] = {
     0, -1,  1,  0,
     1,  0,  0, -1,
    -1,  0,  0,  1,
     0,  1, -1,  0
  };
  uint8_t previous = encoder.previous;
  encoder.previous = state;
  if ((previous ^ state) == 3) {
    encoder.movement = 0; // Missed/invalid transition: discard partial step.
    return 0;
  }
  encoder.movement += transitions[(previous << 2) | state];
  if (encoder.movement >= int8_t(steps)) {
    encoder.movement = 0;
    return 1;
  }
  if (encoder.movement <= -int8_t(steps)) {
    encoder.movement = 0;
    return -1;
  }
  return 0;
}

void announceKeyMode() {
  screenDirty = true;
  logMessage("Key mode: %u\n", unsigned(keyMode + 1));
}

void nextRgbMode(uint32_t now) {
  for (uint8_t i = 0; i < 16; ++i) fadeFrom[i] = frameColors[i];
  rgbMode = RgbMode((uint8_t(rgbMode) + 1) % RGB_MODE_COUNT);
  modeChangedAt = now;
  modeFading = true;
  screenDirty = true;
  logMessage("RGB: %s\n", RGB_NAMES[rgbMode]);
}

void handleControls(uint8_t gpio, uint32_t now) {
  if (!controlsSynced) {
    encoders[0].previous = encoderAB(gpio, RE1_A, RE1_B);
    encoders[1].previous = encoderAB(gpio, RE2_A, RE2_B);
    encoders[0].movement = encoders[1].movement = 0;
    buttons[0].raw = buttons[0].pressed = !(gpio & (1U << RE1_S));
    buttons[1].raw = buttons[1].pressed = !(gpio & (1U << RE2_S));
    buttons[0].changedAt = buttons[1].changedAt = now;
    controlsSynced = true;
    return;
  }
  int8_t turn1 = readEncoder(encoders[0], encoderAB(gpio, RE1_A, RE1_B), ENCODER_STEPS[0]);
  int8_t turn2 = readEncoder(encoders[1], encoderAB(gpio, RE2_A, RE2_B), ENCODER_STEPS[1]);
  turn1 *= ENCODER_DIRECTION[0];
  turn2 *= ENCODER_DIRECTION[1];

  if (turn1) {
    int next = int(brightness) + turn1 * BRIGHTNESS_STEP;
    if (next < 0) next = 0;
    if (next > 255) next = 255;
    brightness = uint8_t(next);
    screenDirty = true;
    logMessage("Brightness: %u%%\n", unsigned((uint16_t(brightness) * 100 + 127) / 255));
  }
  if (turn2) {
    keyMode = (int(keyMode) + turn2 + KEY_MODE_COUNT) % KEY_MODE_COUNT;
    announceKeyMode();
  }
  if (updateButton(buttons[0], !(gpio & (1U << RE1_S)), now)) {
    nextRgbMode(now);
  }
  if (updateButton(buttons[1], !(gpio & (1U << RE2_S)), now)) {
    keyMode = (keyMode + 1) % KEY_MODE_COUNT;
    announceKeyMode();
  }
}

void scanMatrix() {
  uint32_t now = millis();
  if (!mcpReady) {
    if (uint32_t(now - lastMcpAttemptAt) < I2C_RETRY_MS) return;
    lastMcpAttemptAt = now;
    if (!initializeMcp()) return;
  }
  for (uint8_t r = 0; r < 4; ++r) {
    // GPIOB low nibble = row outputs; high nibble = pulled-up column inputs.
    // This changes only GPIOB, leaving encoder pull-ups on GPIOA alone.
    if (!writeMcp(0x15, uint8_t(0xFFU & ~(1U << (rows[r] - 8))))) {
      inputBusFailed(millis());
      return;
    }
    delayMicroseconds(80);
    uint16_t snapshot;
    if (!readMcpInputs(snapshot)) { inputBusFailed(millis()); return; }
    now = millis();
    handleControls(uint8_t(snapshot), now);
    uint8_t gpio = snapshot >> 8;
    for (uint8_t c = 0; c < 4; ++c) {
      uint8_t i = c * 4 + r; // Physical keys run across the old scan columns.
      bool pressed = !(gpio & (1U << (cols[c] - 8)));
      if (pressed != keys[i].raw) {
        keys[i].raw = pressed;
        keys[i].changedAt = now;
      }
      if (pressed != keys[i].pressed && uint32_t(now - keys[i].changedAt) >= KEY_DEBOUNCE_MS) {
        keys[i].pressed = pressed;
        keys[i].pulseAt = now; // Reactive effect fades from the release time.
        screenDirty = true;
        if (pressed) {
          keys[i].seen = true;
          lastKeyPressed = i + 1;
          logMessage("[Mode %u] Key %u Pressed\n", unsigned(keyMode + 1), unsigned(i + 1));
        }
      }
    }
  }
  if (!writeMcp(0x15, 0xFF)) inputBusFailed(millis());
}

// Smooth, two-dimensional value noise. No extra RGB library is needed.
float latticeValue(int32_t x, int32_t y) {
  uint32_t n = uint32_t(x) * 374761393UL + uint32_t(y) * 668265263UL;
  n = (n ^ (n >> 13)) * 1274126177UL;
  n ^= n >> 16;
  return float(n & 0xFFFFU) / 65535.0f;
}

float cloudNoise(float x, float y) {
  int32_t ix = int32_t(floorf(x)), iy = int32_t(floorf(y));
  float fx = x - ix, fy = y - iy;
  fx = fx * fx * (3.0f - 2.0f * fx);
  fy = fy * fy * (3.0f - 2.0f * fy);
  float a = latticeValue(ix, iy), b = latticeValue(ix + 1, iy);
  float c = latticeValue(ix, iy + 1), d = latticeValue(ix + 1, iy + 1);
  float top = a + (b - a) * fx;
  float bottom = c + (d - c) * fx;
  return top + (bottom - top) * fy;
}

uint16_t unit16(float value) {
  if (value <= 0.0f) return 0;
  if (value >= 1.0f) return 65535;
  return uint16_t(value * 65535.0f + 0.5f);
}

uint16_t mix16(uint16_t from, uint16_t to, uint16_t amount) {
  int32_t delta = int32_t(to) - from;
  // Avoid overflowing a signed 32-bit multiply at full-range transitions.
  uint32_t magnitude = uint32_t(delta < 0 ? -delta : delta);
  uint32_t step = (magnitude * amount + 32767U) / 65535U;
  return delta < 0 ? uint16_t(from - step) : uint16_t(from + step);
}

Pixel blendPixel(Pixel from, Pixel to, uint16_t amount) {
  return {mix16(from.r, to.r, amount), mix16(from.g, to.g, amount),
          mix16(from.b, to.b, amount), mix16(from.w, to.w, amount)};
}

Pixel hsv16(uint16_t hue, uint8_t saturation, uint16_t value) {
  uint32_t h = uint32_t(hue) * 6U;
  uint16_t chroma = uint32_t(value) * saturation / 255U;
  uint16_t low = value - chroma;
  uint16_t rise = uint32_t(chroma) * (h & 65535U) / 65535U;
  uint16_t fall = chroma - rise;
  switch (h >> 16) {
    case 0: return {value, uint16_t(low + rise), low, 0};
    case 1: return {uint16_t(low + fall), value, low, 0};
    case 2: return {low, value, uint16_t(low + rise), 0};
    case 3: return {low, uint16_t(low + fall), value, 0};
    case 4: return {uint16_t(low + rise), low, value, 0};
    default: return {value, low, uint16_t(low + fall), 0};
  }
}

void prepareRgbTables() {
  // Expensive gamma and distance calculations happen once, outside the loop.
  for (uint16_t i = 0; i <= 256; ++i) {
    gammaTable[i] = unit16(powf(i / 256.0f, 2.2f));
  }
  for (uint8_t i = 0; i < 16; ++i) {
    for (uint8_t k = 0; k < 16; ++k) {
      int dx = int(i % 4) - int(k % 4);
      int dy = int(i / 4) - int(k / 4);
      keyDistance[i][k] = uint16_t(sqrtf(float(dx * dx + dy * dy)) * 256.0f + 0.5f);
    }
  }
}

uint16_t gamma16(uint16_t value) {
  // value/65535 spans the entire LUT, including an exact full-scale endpoint.
  uint32_t position = uint32_t(value) * 256U;
  uint16_t index = position / 65535U;
  if (index >= 256) return 65535;
  uint16_t fraction = position % 65535U;
  return gammaTable[index] +
    (uint32_t(gammaTable[index + 1] - gammaTable[index]) * fraction + 32767U) / 65535U;
}

uint8_t outputChannel(uint16_t value, uint8_t &error) {
  uint32_t scaled = (uint32_t(gamma16(value)) * smoothBrightness + 32767U) / 65535U;
  // 8.8 fractional output: keep sub-PWM-step energy across successive frames.
  uint32_t total = (scaled * 256U + 128U) / 257U + error;
  error = total & 255U;
  return uint8_t(total >> 8);
}

Pixel renderPixel(uint8_t i, uint32_t now, float breatheLevel) {
  float x = i % 4, y = i / 4;
  float t = now * 0.00010f;
  switch (rgbMode) {
    case CLOUDS: {
      float n = cloudNoise(x * 0.48f + t, y * 0.48f + t * 0.65f);
      float detail = cloudNoise(x * 0.90f - t * 0.4f + 20, y * 0.90f + t * 0.3f + 20);
      n = (n + detail * 0.35f) / 1.35f;
      return hsv16(uint16_t(uint32_t(n * 65535.0f) + now * 2U), 215, unit16(0.57f + n * 0.43f));
    }
    case RAINBOW:
      return hsv16(uint16_t(now * 6U + (i % 4) * 6000U + (i / 4) * 6000U), 255, 65535);
    case BREATHE:
      return hsv16(48000, 180, unit16(0.12f + 0.88f * breatheLevel));
    case REACTIVE: {
      uint32_t age = now - keys[i].pulseAt;
      float level = keys[i].pressed ? 1.0f :
        (keys[i].seen && age < 1000 ? 1.0f - age / 1000.0f : 0.0f);
      level = level * level * (3.0f - 2.0f * level);
      return hsv16(uint16_t(i * 4096U + now * 2U), 220, unit16(level));
    }
    case AURORA: {
      float n = cloudNoise(x * 0.42f + t, y * 0.62f - t * 0.5f + 30);
      float curtain = 0.5f + 0.5f * sinf(y * 0.9f + n * 4.0f + t * 3.0f);
      return hsv16(uint16_t(24000 + n * 18000), 225, unit16(0.16f + 0.84f * curtain));
    }
    case OCEAN: {
      float n = cloudNoise(x * 0.45f + t * 0.65f + 70, y * 0.45f - t * 0.4f);
      Pixel water = hsv16(uint16_t(33000 + n * 10000), 205, unit16(0.20f + n * 0.80f));
      water.w = unit16(n > 0.76f ? (n - 0.76f) * 1.8f : 0.0f);
      return water;
    }
    case LAVA: {
      float n = cloudNoise(x * 0.65f + t * 0.3f + 120, y * 0.65f - t * 1.4f);
      return hsv16(uint16_t(n * 8500), 255, unit16(0.12f + n * 0.88f));
    }
    case PLASMA: {
      float wave = (sinf(x * 1.1f + t * 5.0f) + sinf(y * 1.3f - t * 4.0f) +
        sinf((x + y) * 0.8f + t * 3.0f) + 3.0f) / 6.0f;
      return hsv16(uint16_t(uint32_t(wave * 65535) + now * 3U), 230, 60000);
    }
    case RIPPLES: {
      uint16_t strongest = 0;
      uint16_t hue = 42000;
      for (uint8_t k = 0; k < 16; ++k) {
        uint32_t age = now - keys[k].pulseAt;
        if (!keys[k].seen || age >= 1400) continue;
        int distance = abs(int(keyDistance[i][k]) - int(age * 256U / 280U));
        if (distance >= 210) continue;
        uint32_t energy = uint32_t(210 - distance) * 65535U / 210U;
        energy = energy * (1400 - age) / 1400U;
        if (energy > strongest) {
          strongest = energy;
          hue = uint16_t(k * 4096U + now * 2U);
        }
      }
      return hsv16(hue, 210, strongest);
    }
    case WARM_WHITE:
      return {42000, 14000, 2000, 40000};
    case RGB_OFF:
    default:
      return {0, 0, 0, 0};
  }
}

void updateLEDs(uint32_t now) {
  uint32_t elapsed = now - lastLedAt;
  if (elapsed < LED_INTERVAL_MS) return;
  lastLedAt = now;
  // Cap smoothing time after an unusually long loop, avoiding a sudden jump.
  uint32_t dt = elapsed > 40 ? 40 : elapsed;
  uint16_t brightnessEase = dt * 65535U / (120U + dt);
  uint16_t pressEase = dt * 65535U / (55U + dt);
  smoothBrightness = mix16(smoothBrightness, uint16_t(brightness) * 257U, brightnessEase);
  // Integer easing must reach the exact endpoint, especially true black.
  if (abs(int(smoothBrightness) - int(brightness) * 257) < 20) smoothBrightness = uint16_t(brightness) * 257U;

  float phase = (now % 6000U) * (6.28318530718f / 6000.0f);
  float breatheLevel = 0.5f - 0.5f * cosf(phase); // One shared six-second breath.
  uint16_t fadeAmount = 65535;
  uint32_t fadeAge = now - modeChangedAt;
  if (modeFading && fadeAge < MODE_FADE_MS) {
    float amount = fadeAge / float(MODE_FADE_MS);
    fadeAmount = unit16(amount * amount * (3.0f - 2.0f * amount));
  } else {
    modeFading = false;
  }
  for (uint8_t i = 0; i < NUM_LEDS; ++i) {
    Pixel target = renderPixel(i, now, breatheLevel);
    pressGlow[i] = mix16(pressGlow[i], keys[i].pressed ? 65535 : 0, pressEase);
    if (pressGlow[i] < 8) pressGlow[i] = 0;
    if (rgbMode != RGB_OFF) {
      Pixel highlight = {uint16_t(target.r / 2), uint16_t(target.g / 2),
                         uint16_t(target.b / 2), uint16_t(target.w > 44000 ? target.w : 44000)};
      target = blendPixel(target, highlight, pressGlow[i]);
    }
    // Include key highlights in the captured frame, so even Off crossfades.
    frameColors[i] = modeFading ? blendPixel(fadeFrom[i], target, fadeAmount) : target;
    Pixel color = frameColors[i];
    strip.setPixelColor(LED_MAP[i], strip.Color(
      outputChannel(color.r, ditherError[i][0]), outputChannel(color.g, ditherError[i][1]),
      outputChannel(color.b, ditherError[i][2]), outputChannel(color.w, ditherError[i][3])));
  }
  strip.show();
}

void drawCentered(const char *text, int16_t y, uint8_t size) {
  display.setTextSize(size);
  int16_t x = (SCREEN_WIDTH - int16_t(strlen(text) * 6 * size)) / 2;
  display.setCursor(x, y);
  display.print(text);
}

void drawBootScreen(uint32_t elapsed) {
  drawCentered("SINGH'S", 8, 2);
  drawCentered("HACKPAD", 27, 2);
  display.drawRoundRect(18, 49, 92, 7, 3, SSD1306_WHITE);
  uint8_t fill = uint32_t(elapsed < BOOT_DURATION_MS ? elapsed : BOOT_DURATION_MS) * 88 / BOOT_DURATION_MS;
  if (fill) display.fillRect(20, 51, fill, 3, SSD1306_WHITE);
}

void drawDashboard() {
  drawCentered("SINGH'S HACKPAD", 0, 1);
  display.drawFastHLine(0, 10, 128, SSD1306_WHITE);
  display.setCursor(0, 15);
  display.print("KEY MODE ");
  display.print(keyMode + 1);
  display.setTextSize(2);
  display.setCursor(0, 29);
  if (lastKeyPressed > 0) {
    display.print("K");
    if (lastKeyPressed < 10) display.print('0');
    display.print(lastKeyPressed);
  } else {
    display.print("Ready");
  }

  // The last key number stays visible; filled squares show currently held keys.
  for (uint8_t i = 0; i < 16; ++i) {
    int16_t x = 86 + (i % 4) * 10;
    int16_t y = 15 + (i / 4) * 8;
    if (keys[i].pressed) display.fillRect(x, y, 8, 6, SSD1306_WHITE);
    else display.drawRect(x, y, 8, 6, SSD1306_WHITE);
  }
  display.setTextSize(1);
  display.setCursor(0, 48);
  display.print(RGB_NAMES[rgbMode]);
  display.setCursor(72, 48);
  display.print("B:");
  display.print((uint16_t(brightness) * 100 + 127) / 255);
  display.print('%');
  display.setCursor(0, 57);
  display.print(mcpReady ? "RGB:BRT/FX KEY:MODE" : "INPUT I2C: RETRYING");
}

void updateOLED(uint32_t now) {
  if (!oledReady) return;
  if (oledBackingOff) {
    if (uint32_t(now - lastOledErrorAt) < I2C_RETRY_MS) return;
    oledBackingOff = false;
  }
  // Send 32 framebuffer bytes per loop so a full OLED transfer cannot block
  // encoder sampling for an entire frame. Do not redraw the buffer mid-transfer.
  if (!oledSending) {
    if (uint32_t(now - lastOledAt) < OLED_INTERVAL_MS || (!booting && !screenDirty)) return;
    lastOledAt = now;
    display.clearDisplay();
    if (booting) drawBootScreen(now - bootStartedAt);
    else drawDashboard();
    screenDirty = false;
    Wire1.beginTransmission(OLED_ADDRESS);
    Wire1.write(0x00); // Command stream: horizontal column/page address window.
    Wire1.write(SSD1306_MEMORYMODE);
    Wire1.write(0x00);
    Wire1.write(SSD1306_COLUMNADDR);
    Wire1.write(0);
    Wire1.write(SCREEN_WIDTH - 1);
    Wire1.write(SSD1306_PAGEADDR);
    Wire1.write(0);
    Wire1.write(SCREEN_HEIGHT / 8 - 1);
    if (Wire1.endTransmission() != 0) {
      screenDirty = oledBackingOff = true;
      lastOledErrorAt = now;
      return;
    }
    oledOffset = 0;
    oledSending = true;
  }
  Wire1.beginTransmission(OLED_ADDRESS);
  Wire1.write(0x40); // Display RAM data, continuing at the current address.
  Wire1.write(display.getBuffer() + oledOffset, 32);
  if (Wire1.endTransmission() != 0) {
    oledSending = false;
    screenDirty = true;
    oledBackingOff = true;
    lastOledErrorAt = now;
    return;
  }
  oledOffset += 32;
  if (oledOffset >= SCREEN_WIDTH * SCREEN_HEIGHT / 8) oledSending = false;
}

void setup() {
  Serial.begin(115200); // No wait for a Serial Monitor connection.
  strip.begin();
  strip.clear();
  strip.show();

  Wire1.setSDA(OLED_SDA);
  Wire1.setSCL(OLED_SCL);
  Wire1.begin();
  Wire1.setTimeout(I2C_TIMEOUT_MS, true);
  Wire1.beginTransmission(OLED_ADDRESS);
  oledReady = Wire1.endTransmission() == 0;
  if (oledReady) oledReady = display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDRESS);
  Wire1.setClock(400000);
  if (oledReady) {
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextWrap(false);
    display.ssd1306_command(SSD1306_MEMORYMODE);
    display.ssd1306_command(0x00); // Horizontal addressing for sliced transfers.
    drawBootScreen(0);
    display.display();
    Wire1.setClock(400000); // display() restores its own post-transfer clock.
  } else {
    logMessage("OLED failed; continuing without display\n");
  }

  Wire.setSDA(6);
  Wire.setSCL(7);
  Wire.begin();
  Wire.setClock(400000);
  Wire.setTimeout(I2C_TIMEOUT_MS, true);
  lastMcpAttemptAt = millis();
  if (!initializeMcp()) logMessage("MCP unavailable; retrying while RGB continues\n");
  prepareRgbTables();
  bootStartedAt = millis();
  logMessage("Singh's Hackpad v2 ready (Serial test mode)\n");
}

void loop() {
  scanMatrix();
  uint32_t now = millis();
  if (booting && uint32_t(now - bootStartedAt) >= BOOT_DURATION_MS) {
    booting = false;
    screenDirty = true;
  }
  updateLEDs(now);
  updateOLED(now);
}
