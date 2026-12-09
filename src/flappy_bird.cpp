/*
 * Flappy Bird
 *   Push the stick up (or press the button) to flap. The bird moves with
 *   pixel precision: its two character cells are redrawn in CGRAM every
 *   frame. Pipe gaps are placed on half rows and narrow after a while.
 *   Each pipe passed is worth 10 points at 100% speed; the pot sets how fast
 *   the pipes scroll.
 */

#include "arcade.h"
#include "games.h"

#define FL_BIRD_COL      6
#define FL_BIRD_H        4      // sprite height in pixels
#define FL_TICK_MS       20     // physics tick (not scaled by the pot)
#define FL_GRAVITY       6      // 1/64 px per tick^2
#define FL_FLAP          68     // upward speed after a flap, 1/64 px per tick
#define FL_VMAX          96     // terminal fall speed
#define FL_SCROLL_MS     150    // pipe scroll period at 100% speed
#define FL_PIPE_SPACING  9      // columns from one pipe to the next
#define FL_RUNWAY        16     // empty columns before the first pipe
#define FL_GAP_START     4      // gap height in half rows
#define FL_GAP_MIN       3
#define FL_GAP_SHRINK_AT 15     // pipes passed before the gap narrows
#define FL_GAP_SHIFT     3      // max gap move between pipes, half rows

#define FL_Y_MAX ((LCD_H * 8 - FL_BIRD_H) * 64)  // bird top at the ground, 1/64 px

// Pipes have a 3-px body and a full-width lip at the gap. The two bird slots
// are rewritten every frame, merged with whatever pipe is behind the bird;
// the icon slot is a static bird for the title screen.
enum {
  F_PIPE = 0, F_PIPE_END_DN, F_PIPE_END_UP, F_PIPE_TOP, F_PIPE_BOT,
  F_BIRD_HI, F_BIRD_LO, F_BIRD_ICON
};

static const uint8_t flGlyphs[5][8] PROGMEM = {
  {0x0E, 0x0E, 0x0E, 0x0E, 0x0E, 0x0E, 0x0E, 0x0E}, // PIPE: body
  {0x0E, 0x0E, 0x0E, 0x0E, 0x0E, 0x0E, 0x1F, 0x1F}, // END_DN: upper pipe ends
  {0x1F, 0x1F, 0x0E, 0x0E, 0x0E, 0x0E, 0x0E, 0x0E}, // END_UP: lower pipe starts
  {0x0E, 0x0E, 0x1F, 0x1F, 0x00, 0x00, 0x00, 0x00}, // TOP: upper pipe ends mid-cell
  {0x00, 0x00, 0x00, 0x00, 0x1F, 0x1F, 0x0E, 0x0E}, // BOT: lower pipe starts mid-cell
};

static const uint8_t birdSprites[2][FL_BIRD_H] PROGMEM = {
  {0x16, 0x1D, 0x1E, 0x0C},          // wing up
  {0x06, 0x1D, 0x1E, 0x1C},          // wing down
};

static uint8_t fl_glyph_row(uint8_t g, uint8_t row) {
  if (g < F_BIRD_HI) return pgm_read_byte(&flGlyphs[g][row]);
  if (g == F_BIRD_ICON && row >= 2 && row < 2 + FL_BIRD_H) return pgm_read_byte(&birdSprites[0][row - 2]);
  return 0x00;
}

static uint8_t  flCols[PLAY_W];      // per column, bit h = half row h is pipe
static int16_t  flY, flVy;           // bird top and speed, 1/64 px
static uint8_t  flSpawn, flLastGap;
static uint16_t flPipes;
static uint32_t flLastTickMs, flLastScrollMs;
static uint8_t  flBirdRows[16];      // what is in the two bird CGRAM slots
static bool     flBirdValid;

void fl_open() {
  load_glyphs(GAME_FLAPPY, fl_glyph_row);
  flBirdValid = false;
}

void fl_start(uint32_t now) {
  memset(flCols, 0, sizeof(flCols));
  flY = (LCD_H * 8 - FL_BIRD_H) / 2 * 64;
  flVy = -FL_FLAP;                   // the start push is the first flap
  flSpawn = FL_RUNWAY;
  flLastGap = (8 - FL_GAP_START) / 2;
  flPipes = 0;
  score = 0;
  newBest = false;
  flLastTickMs = flLastScrollMs = now;
  phase = PH_PLAY;
}

// True if the bird's pixel rows overlap a pipe in its column.
static bool fl_hit() {
  uint8_t m = flCols[FL_BIRD_COL];
  if (!m) return false;
  uint8_t yp = flY >> 6;
  for (uint8_t i = 0; i < FL_BIRD_H; i++) {
    if ((m >> ((yp + i) >> 2)) & 1) return true;
  }
  return false;
}

static void fl_tick(uint32_t now) {
  flVy += FL_GRAVITY;
  if (flVy > FL_VMAX) flVy = FL_VMAX;
  flY += flVy;
  if (flY < 0) {                     // the ceiling just stops you
    flY = 0;
    flVy = 0;
  }
  if (flY >= FL_Y_MAX) {
    flY = FL_Y_MAX;
    die(now);
    return;
  }
  if (fl_hit()) die(now);
}

// New pipe column with its gap at most FL_GAP_SHIFT half rows from the last.
static uint8_t fl_spawn_column() {
  if (flSpawn) {
    flSpawn--;
    return 0;
  }
  flSpawn = FL_PIPE_SPACING - 1;
  uint8_t gapH = (flPipes < FL_GAP_SHRINK_AT) ? FL_GAP_START : FL_GAP_MIN;
  uint8_t lo = (flLastGap > FL_GAP_SHIFT) ? flLastGap - FL_GAP_SHIFT : 0;
  uint8_t hi = flLastGap + FL_GAP_SHIFT;
  if (hi > 8 - gapH) hi = 8 - gapH;
  flLastGap = lo + rnd(hi - lo + 1);
  return (uint8_t)~(((1 << gapH) - 1) << flLastGap);
}

static void fl_scroll(uint32_t now) {
  memmove(&flCols[0], &flCols[1], PLAY_W - 1);
  flCols[PLAY_W - 1] = fl_spawn_column();
  if (fl_hit()) {
    die(now);
    return;
  }
  if (flCols[FL_BIRD_COL - 1]) {     // a pipe just went past the bird
    flPipes++;
    score += speedPct / 10;
    if (score > SCORE_MAX) score = SCORE_MAX;
  }
}

void fl_play(uint32_t now, bool pressed) {
  if (pressed || stick_edge() == S_UP) flVy = -FL_FLAP;
  if (step_due(now, flLastTickMs, FL_TICK_MS)) fl_tick(now);
  if (phase == PH_PLAY && step_due(now, flLastScrollMs, scaled_period(FL_SCROLL_MS))) fl_scroll(now);
}

// Glyph for character row r of a pipe column with half-row mask m.
static uint8_t fl_pipe_glyph(uint8_t m, uint8_t r) {
  bool top = (m >> (2 * r)) & 1, bot = (m >> (2 * r + 1)) & 1;
  if (top && bot) {
    if (r < LCD_H - 1 && !((m >> (2 * r + 2)) & 1)) return F_PIPE_END_DN;
    if (r > 0 && !((m >> (2 * r - 1)) & 1))         return F_PIPE_END_UP;
    return F_PIPE;
  }
  if (top) return F_PIPE_TOP;
  if (bot) return F_PIPE_BOT;
  return ' ';
}

// Compose the bird sprite over the pipe behind it into the two bird slots,
// uploading only when the pixels change. Returns the pixel offset in the cell.
static uint8_t fl_render_bird(uint8_t spriteFrame) {
  uint8_t yp = flY >> 6, rB = yp >> 3, o = yp & 7;
  uint8_t rows[16];
  for (uint8_t k = 0; k < 2; k++) {
    uint8_t g = (rB + k < LCD_H) ? fl_pipe_glyph(flCols[FL_BIRD_COL], rB + k) : ' ';
    for (uint8_t i = 0; i < 8; i++) rows[k * 8 + i] = (g == ' ') ? 0 : pgm_read_byte(&flGlyphs[g][i]);
  }
  for (uint8_t i = 0; i < FL_BIRD_H; i++) rows[o + i] |= pgm_read_byte(&birdSprites[spriteFrame][i]);

  if (!flBirdValid || memcmp(rows, flBirdRows, sizeof(rows))) {
    lcd_set_glyphs(F_BIRD_HI, rows, sizeof(rows));
    memcpy(flBirdRows, rows, sizeof(rows));
    flBirdValid = true;
  }
  return o;
}

void fl_draw(uint32_t now) {
  for (uint8_t r = 0; r < LCD_H; r++) {
    for (uint8_t c = 0; c < PLAY_W; c++) frame[r][c] = fl_pipe_glyph(flCols[c], r);
    frame[r][SEP_COL] = '|';
  }

  // While dying the bird blinks.
  bool bird = !(phase == PH_DEAD && now - deathMs < DEATH_MS && ((now - deathMs) & 0x80));
  if (bird) {
    uint8_t o = fl_render_bird((phase == PH_PLAY) ? (now >> 7) & 1 : 0);
    uint8_t rB = (flY >> 6) >> 3;
    frame[rB][FL_BIRD_COL] = F_BIRD_HI;
    if (o > 8 - FL_BIRD_H) frame[rB + 1][FL_BIRD_COL] = F_BIRD_LO;
  }

  fb_text_P(0, HUD_COL, PSTR("SCORE"));
  fb_num(1, HUD_COL, score, 5);
  if (now - speedChangedMs < SPEED_SHOW_MS) {
    fb_text_P(2, HUD_COL, PSTR("SPEED"));
    fb_num(3, HUD_COL, speedPct, 4);
    frame[3][HUD_COL + 4] = '%';
  } else {
    fb_text_P(2, HUD_COL, PSTR("PIPES"));
    fb_num(3, HUD_COL, flPipes, 5);
  }
}

void fl_title(uint32_t now) {
  fb_clear();
  frame[0][3] = F_BIRD_ICON;
  fb_center_P(0, 0, LCD_W, PSTR("~~  FLAPPY  BIRD  ~~"));
  frame[0][34] = F_PIPE_TOP;
  frame[0][36] = F_PIPE_TOP;
  fb_text_P(1, 1, PSTR("UP/BUTTON: flap"));
  fb_text_P(1, 21, PSTR("FLY THRU THE PIPES"));
  fb_text_P(2, 1, PSTR("DON'T HIT GROUND"));
  fb_text_P(2, 21, PSTR("BEST:"));
  fb_num(2, 27, bests[GAME_FLAPPY], 5);
  draw_title_footer(now, PSTR("PUSH UP TO FLY"));
}
