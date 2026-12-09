// Timebase, RNG, best scores, shared timing helpers and shared screens.

#include "arcade.h"
#include <avr/interrupt.h>
#include <avr/eeprom.h>
#include <util/atomic.h>

// ---------------------------------------------------------------------------
// Timebase: Timer2 CTC @ 1 kHz (Timer0 is left alone for the Arduino core)
// ---------------------------------------------------------------------------
static volatile uint32_t g_ms;

ISR(TIMER2_COMPA_vect) { g_ms++; }

void timer_init() {
  TCCR2A = (1 << WGM21);             // CTC
  TCCR2B = (1 << CS22);              // clk/64 -> 250 kHz
  OCR2A  = 249;                      // 1 kHz
  TIMSK2 = (1 << OCIE2A);
}

uint32_t now_ms() {
  uint32_t t;
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { t = g_ms; }
  return t;
}

// ---------------------------------------------------------------------------
// RNG: xorshift16 (smaller and faster than rand())
// ---------------------------------------------------------------------------
static uint16_t rng = 0xACE1;

uint8_t rnd(uint8_t n) {  // 0..n-1
  rng ^= rng << 7;
  rng ^= rng >> 9;
  rng ^= rng << 8;
  return ((uint16_t)(uint8_t)(rng >> 8) * n) >> 8;
}

// Stir the RNG with ADC noise and timing until the player commits.
void stir_rng(uint32_t now) {
  rng ^= adc_read(JOY_X_CH) ^ (uint16_t)now;
  if (!rng) rng = 0xACE1;
}

// ---------------------------------------------------------------------------
// Persistent best scores (one slot per game; slot 0 is the original layout)
// ---------------------------------------------------------------------------
#define EE_MAGIC     0x7E52
#define EE_SLOT_SIZE 6               // magic word + best dword

Phase    phase = PH_MENU;
uint8_t  game;
uint32_t score, bests[NUM_GAMES];
bool     newBest;
uint32_t deathMs;

static uint32_t load_best(uint8_t g) {
  uint16_t base = g * EE_SLOT_SIZE;
  if (eeprom_read_word((uint16_t *)base) != EE_MAGIC) return 0;
  uint32_t b = eeprom_read_dword((uint32_t *)(base + 2));
  return (b > SCORE_MAX) ? 0 : b;
}

static void save_best(uint8_t g, uint32_t b) {
  uint16_t base = g * EE_SLOT_SIZE;
  eeprom_update_word((uint16_t *)base, EE_MAGIC);
  eeprom_update_dword((uint32_t *)(base + 2), b);
}

void load_bests() {
  for (uint8_t g = 0; g < NUM_GAMES; g++) bests[g] = load_best(g);
}

void die(uint32_t now) {
  phase = PH_DEAD;
  deathMs = now;
  stick_lock();                      // must release the stick before retrying
  if (score > bests[game]) {
    bests[game] = score;
    newBest = true;
    save_best(game, score);
  }
}

// ---------------------------------------------------------------------------
// Timing
// ---------------------------------------------------------------------------
// Step period for a base period, scaled by the speed pot.
uint16_t scaled_period(uint16_t baseMs) {
  uint16_t period = (uint16_t)baseMs * 100 / speedPct;
  return (period < STEP_MS_FLOOR) ? STEP_MS_FLOOR : period;
}

// Fixed cadence: schedule from the ideal tick, not from "now", so loop
// latency doesn't accumulate into uneven steps. If we fell a whole period
// behind, resync instead of bursting.
bool step_due(uint32_t now, uint32_t &last, uint16_t period) {
  if (now - last < period) return false;
  last += period;
  if (now - last >= period) last = now;
  return true;
}

// ---------------------------------------------------------------------------
// Glyph and screen helpers
// ---------------------------------------------------------------------------
uint8_t half_glyph_row(const uint8_t (*patterns)[4], uint8_t g, uint8_t row) {
  uint8_t code = g + 1;
  uint8_t half = (row < 4) ? code / 3 : code % 3;
  return half ? pgm_read_byte(&patterns[half - 1][row & 3]) : 0x00;
}

// Bottom row shared by every title screen.
void draw_title_footer(uint32_t now, PGM_P go) {
  fb_text_P(3, 1, PSTR("KNOB SPEED:"));
  fb_num(3, 12, speedPct, 3);
  frame[3][15] = '%';
  if ((now >> 9) & 1) fb_text_P(3, 21, go);
  else                fb_text_P(3, 21, PSTR("L/R: BACK TO MENU"));
}

#define OV_COL 5
#define OV_W   24

// Box drawn over the playfield once the death animation is over.
void draw_game_over(uint32_t now) {
  for (uint8_t r = 1; r < LCD_H; r++) fb_fill(r, OV_COL, OV_W, ' ');
  fb_center_P(1, OV_COL, OV_W, PSTR("GAME  OVER!"));
  fb_text_P(2, OV_COL + 1, PSTR("SCORE"));
  fb_num(2, OV_COL + 7, score, 5);
  fb_text_P(2, OV_COL + 13, PSTR("BEST"));
  fb_num(2, OV_COL + 18, bests[game], 5);
  if ((now >> 9) & 1)  fb_center_P(3, OV_COL, OV_W, PSTR("UP: AGAIN   L/R: MENU"));
  else if (newBest)    fb_center_P(3, OV_COL, OV_W, PSTR("** NEW BEST! **"));
}
