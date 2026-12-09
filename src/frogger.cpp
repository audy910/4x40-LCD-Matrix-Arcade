/*
 * Frogger (sideways)
 *   Hop from the grass on the left to the four lily pads on the right edge.
 *   Each column is a lane: cars drive up and down the roads, logs float up
 *   and down the rivers. Ride the logs (don't get carried off the screen),
 *   never touch the water or a car. Stick hops in any direction, the button
 *   hops forward. Fill all four pads to reach the next, faster level. Three
 *   frogs, 40 seconds each; the pot sets how fast the lanes move.
 *
 *   Each moving lane is a 16-position ring of which rows 0..3 are on screen,
 *   so cars and logs drift in and out of view.
 */

#include "arcade.h"
#include "games.h"

#define FR_LIVES         3
#define FR_TIME_S        40     // seconds per frog
#define FR_SPLAT_MS      700    // a lost frog shows this long before the next one
#define FR_HOP_REPEAT_MS 180    // hop auto-repeat while the stick is held
#define FR_LANE_MS_START 1200   // lane step period at level 1, 100% speed
#define FR_LANE_MS_MIN   500
#define FR_LANE_MS_DEC   60     // per level
#define FR_HOP_POINTS    10     // each new column reached, per frog
#define FR_HOME_POINTS   50
#define FR_TIME_POINTS   2      // per second left on reaching a pad
#define FR_LEVEL_POINTS  200    // all four pads filled

#define FR_RING  16

// Lanes run vertically, so cars are drawn nose up or down.
enum { FG_FROG = 0, FG_CAR_UP, FG_CAR_DN, FG_LOG, FG_WATER, FG_PAD, FG_GRASS, FG_COUNT };

static const uint8_t frGlyphs[FG_COUNT][8] PROGMEM = {
  {0x11, 0x0E, 0x0D, 0x1F, 0x1F, 0x0D, 0x0E, 0x11}, // FROG: facing right
  {0x0A, 0x1F, 0x11, 0x1F, 0x1F, 0x1F, 0x1B, 0x00}, // CAR_UP: windscreen at the top
  {0x00, 0x1B, 0x1F, 0x1F, 0x1F, 0x11, 0x1F, 0x0A}, // CAR_DN
  {0x0E, 0x0E, 0x0A, 0x0E, 0x0E, 0x0E, 0x0A, 0x0E}, // LOG: bark, joins up vertically
  {0x00, 0x08, 0x15, 0x02, 0x00, 0x08, 0x15, 0x02}, // WATER: ripples
  {0x00, 0x0E, 0x1D, 0x1B, 0x1F, 0x1F, 0x0E, 0x00}, // PAD: empty lily pad
  {0x00, 0x0A, 0x04, 0x00, 0x00, 0x0A, 0x04, 0x00}, // GRASS: tufts
};

static uint8_t fr_glyph_row(uint8_t g, uint8_t row) {
  return (g < FG_COUNT) ? pgm_read_byte(&frGlyphs[g][row]) : 0x00;
}

// S = grass (safe), R = road, W = river, H = the four lily pads.
static const char frLayout[PLAY_W + 1] PROGMEM =
  "S" "RRRRRRR" "S" "WWWWWWW" "S" "RRRRRRRR" "S" "WWWWWWW" "H";

static uint16_t frRing[PLAY_W];      // bit r = car / log at ring position r
static int16_t  frSpd[PLAY_W];       // step period in ms, sign = direction (+ is down)
static uint32_t frLast[PLAY_W];
static uint8_t  frCol, frRow, frBestCol;
static uint8_t  frLives, frLevel, frHomes;
static uint8_t  frStick;
static bool     frSplat;
static uint32_t frLifeMs, frSplatMs, frRepeatMs;

static uint8_t fr_lane_type(uint8_t c) { return pgm_read_byte(&frLayout[c]); }

static void fr_add(uint16_t points) {
  score += (uint32_t)points * speedPct / 100;
  if (score > SCORE_MAX) score = SCORE_MAX;
}

// Random ring: cars are 1-2 long with wide gaps, logs 1-4 long with short
// gaps. Both get denser as the level rises.
static uint16_t fr_make_lane(bool water) {
  uint16_t m = 0;
  uint8_t pos = rnd(3);
  while (pos < FR_RING) {
    uint8_t len, gapLen;
    if (water) {
      len    = ((frLevel > 3) ? 1 : 2) + rnd(3);
      gapLen = 1 + rnd(2) + (frLevel > 2);
    } else {
      len    = rnd(4) ? 1 : 2;
      gapLen = ((frLevel < 5) ? 5 - frLevel / 2 : 3) + rnd(3);
    }
    for (uint8_t i = 0; i < len && pos < FR_RING; i++) m |= 1u << pos++;
    pos += gapLen;
  }
  return m;
}

static void fr_setup_lanes(uint32_t now) {
  uint16_t dec  = (uint16_t)(frLevel - 1) * FR_LANE_MS_DEC;
  uint16_t base = (FR_LANE_MS_START - FR_LANE_MS_MIN > dec) ? FR_LANE_MS_START - dec : FR_LANE_MS_MIN;
  uint8_t flip = rnd(2);
  for (uint8_t c = 0; c < PLAY_W; c++) {
    uint8_t t = fr_lane_type(c);
    if (t != 'R' && t != 'W') {
      frRing[c] = 0;
      frSpd[c] = 0;
      continue;
    }
    frRing[c] = fr_make_lane(t == 'W');
    int16_t period = base + rnd(base / 20) * 10;  // 1x..1.5x the base period
    frSpd[c] = ((c + flip) & 1) ? period : -period;  // neighbouring lanes go opposite ways
    frLast[c] = now;
  }
}

static void fr_respawn(uint32_t now) {
  frCol = 0;
  frRow = 1;
  frBestCol = 0;
  frSplat = false;
  frLifeMs = now;
}

void fr_open() { load_glyphs(GAME_FROGGER, fr_glyph_row); }

void fr_start(uint32_t now) {
  frLevel = 1;
  frLives = FR_LIVES;
  frHomes = 0;
  frStick = S_UP;                    // the start push must not also hop
  score = 0;
  newBest = false;
  fr_setup_lanes(now);
  fr_respawn(now);
  phase = PH_PLAY;
}

static uint8_t fr_time_left(uint32_t now) {
  uint32_t el = now - frLifeMs, limit = FR_TIME_S * 1000UL;
  return (el >= limit) ? 0 : (limit - el + 999) / 1000;
}

// Lose the current frog; the game ends with the last one.
static void fr_splat(uint32_t now) {
  if (--frLives == 0) {
    die(now);
    return;
  }
  frSplat = true;
  frSplatMs = now;
}

static void fr_reach_pad(uint32_t now) {
  frHomes |= 1 << frRow;
  fr_add(FR_HOME_POINTS + fr_time_left(now) * FR_TIME_POINTS);
  if (frHomes == 0x0F) {
    frHomes = 0;
    frLevel++;
    fr_add(FR_LEVEL_POINTS);
    fr_setup_lanes(now);
  }
  fr_respawn(now);
}

// Whatever is under the frog decides its fate after a hop.
static void fr_check(uint32_t now) {
  bool on = (frRing[frCol] >> frRow) & 1;
  switch (fr_lane_type(frCol)) {
    case 'R': if (on) fr_splat(now); break;
    case 'W': if (!on) fr_splat(now); break;
    case 'H':
      if ((frHomes >> frRow) & 1) fr_splat(now);  // pad already taken
      else                        fr_reach_pad(now);
      break;
  }
}

static void fr_hop(uint32_t now, uint8_t d) {
  int8_t nc = (int8_t)frCol + dirDx[d];
  int8_t nr = (int8_t)frRow + dirDy[d];
  if (nc < 0 || nc >= PLAY_W || nr < 0 || nr >= LCD_H) return;
  frCol = nc;
  frRow = nr;
  if (frCol > frBestCol) {
    frBestCol = frCol;
    fr_add(FR_HOP_POINTS);
  }
  fr_check(now);
}

// One hop per push with auto-repeat while held; the button hops forward.
static void fr_input(uint32_t now, bool pressed) {
  uint8_t d = stick_dir();
  bool fresh = (d != frStick);
  if (fresh) {
    frStick = d;
    frRepeatMs = now + FR_HOP_REPEAT_MS;
  }
  if (frSplat) return;

  if (d != S_NONE && (fresh || (int32_t)(now - frRepeatMs) >= 0)) {
    if (!fresh) frRepeatMs = now + FR_HOP_REPEAT_MS;
    fr_hop(now, d);
  }
  if (pressed && phase == PH_PLAY && !frSplat) fr_hop(now, S_RIGHT);
}

// Move every lane that is due. A log carries the frog along; a car that
// arrives on the frog's cell squashes it.
static void fr_lanes(uint32_t now) {
  for (uint8_t c = 0; c < PLAY_W; c++) {
    int16_t s = frSpd[c];
    if (!s) continue;
    if (!step_due(now, frLast[c], scaled_period((s < 0) ? -s : s))) continue;
    uint16_t m = frRing[c];
    frRing[c] = (s > 0) ? (m << 1) | (m >> (FR_RING - 1)) : (m >> 1) | (m << (FR_RING - 1));

    if (c != frCol || frSplat) continue;
    if (fr_lane_type(c) == 'W') {
      int8_t r = (int8_t)frRow + ((s > 0) ? 1 : -1);
      if (r < 0 || r >= LCD_H) fr_splat(now);   // carried off the screen
      else                     frRow = r;
    } else if ((frRing[c] >> frRow) & 1) {
      fr_splat(now);
    }
    if (phase != PH_PLAY) return;
  }
}

static void fr_update(uint32_t now) {
  if (frSplat) {
    if (now - frSplatMs >= FR_SPLAT_MS) fr_respawn(now);
  } else if (!fr_time_left(now)) {
    fr_splat(now);
  }
  if (phase == PH_PLAY) fr_lanes(now);
}

void fr_play(uint32_t now, bool pressed) {
  fr_input(now, pressed);
  if (phase == PH_PLAY) fr_update(now);
}

static uint8_t fr_cell_glyph(uint8_t c, uint8_t r) {
  bool on = (frRing[c] >> r) & 1;
  switch (fr_lane_type(c)) {
    case 'R': return on ? ((frSpd[c] > 0) ? FG_CAR_DN : FG_CAR_UP) : ' ';
    case 'W': return on ? FG_LOG : FG_WATER;
    case 'H': return ((frHomes >> r) & 1) ? FG_FROG : FG_PAD;
    default:  return FG_GRASS;
  }
}

void fr_draw(uint32_t now) {
  for (uint8_t r = 0; r < LCD_H; r++) {
    for (uint8_t c = 0; c < PLAY_W; c++) frame[r][c] = fr_cell_glyph(c, r);
    frame[r][SEP_COL] = '|';
  }

  // A lost frog blinks as an X where it died.
  uint8_t g = FG_FROG;
  if (phase == PH_DEAD || frSplat) {
    uint32_t since = now - ((phase == PH_DEAD) ? deathMs : frSplatMs);
    if ((since & 0x80) || (phase == PH_DEAD && since >= DEATH_MS)) g = G_DEAD;
  }
  frame[frRow][frCol] = g;

  fb_text_P(0, HUD_COL, PSTR("SCORE"));
  fb_num(1, HUD_COL, score, 5);
  frame[2][HUD_COL] = FG_FROG;
  frame[2][HUD_COL + 1] = '0' + frLives;
  frame[2][HUD_COL + 2] = ' ';
  fb_num(2, HUD_COL + 3, fr_time_left(now), 2);
  if (now - speedChangedMs < SPEED_SHOW_MS) {
    fb_num(3, HUD_COL, speedPct, 4);
    frame[3][HUD_COL + 4] = '%';
  } else {
    fb_text_P(3, HUD_COL, PSTR("LV"));
    fb_num(3, HUD_COL + 2, frLevel, 3);
  }
}

void fr_title(uint32_t now) {
  fb_clear();
  frame[0][3] = FG_FROG;
  fb_center_P(0, 0, LCD_W, PSTR(">>>  F R O G G E R  >>>"));
  frame[0][36] = FG_PAD;
  fb_text_P(1, 1, PSTR("STICK: hop  BTN: >"));
  fb_text_P(1, 21, PSTR("FILL ALL 4 PADS ->"));
  fb_text_P(2, 1, PSTR("RIDE LOGS, NO SWIM"));
  fb_text_P(2, 21, PSTR("BEST:"));
  fb_num(2, 27, bests[GAME_FROGGER], 5);
  draw_title_footer(now, PSTR("PUSH UP TO HOP"));
}
