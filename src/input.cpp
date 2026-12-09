// Joystick, button and speed pot.

#include "arcade.h"

const int8_t dirDx[4] = { 0, 1, 0, -1 };
const int8_t dirDy[4] = { -1, 0, 1, 0 };

uint16_t adc_read(uint8_t ch) {
  ADMUX = (1 << REFS0) | ch;         // AVcc reference
  ADCSRA |= (1 << ADSC);
  while (ADCSRA & (1 << ADSC));
  return ADC;
}

// Returns true once per debounced press.
bool button_pressed(uint32_t now) {
#if ENABLE_JUMP
  static bool     btnState = true;   // treat a held button at boot as already pressed
  static uint32_t btnChangeMs;
  bool raw = !(PINB & BTN_PIN);
  if (raw != btnState && now - btnChangeMs >= DEBOUNCE_MS) {
    btnState = raw;
    btnChangeMs = now;
    return raw;
  }
#else
  (void)now;
#endif
  return false;
}

static uint16_t potFilt;
uint8_t         speedPct = 100;
uint32_t        speedChangedMs;

// Smoothed pot reading with a little hysteresis so the value doesn't flicker.
void read_speed(uint32_t now) {
  potFilt = (potFilt * 3 + adc_read(POT_CH)) >> 2;
  uint8_t pct = SPEED_MIN_PCT + (uint32_t)potFilt * (SPEED_MAX_PCT - SPEED_MIN_PCT) / 1023;
  if (pct > speedPct + 1 || pct + 1 < speedPct) {
    speedPct = pct;
    speedChangedMs = now;
  }
}

// Start the filter at the real knob position.
void speed_init() {
  potFilt = adc_read(POT_CH);
  read_speed(0);
}

// Dominant stick direction, or S_NONE when centred.
uint8_t stick_dir() {
  int16_t y = (int16_t)adc_read(JOY_Y_CH) - 512;
  int16_t x = (int16_t)adc_read(JOY_X_CH) - 512;
#if JOY_X_INVERT
  x = -x;
#endif
  int16_t ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
  if (ay >= ax) {
    if (y > JOY_HI - 512) return S_UP;
    if (y < JOY_LO - 512) return S_DOWN;
  } else {
    if (x > JOY_HI - 512) return S_RIGHT;
    if (x < JOY_LO - 512) return S_LEFT;
  }
  return S_NONE;
}

static uint8_t stickLast = S_UP;     // treat a stick held at boot as already pushed

// A fresh push out of the centre, once; S_NONE otherwise.
uint8_t stick_edge() {
  uint8_t d = stick_dir();
  uint8_t e = (stickLast == S_NONE) ? d : S_NONE;
  stickLast = d;
  return e;
}

// The stick must return to centre before stick_edge() fires again.
void stick_lock() { stickLast = S_UP; }
