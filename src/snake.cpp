/*
 * Snake
 *   Each character cell is split into a top and bottom half, giving a 34x8
 *   field. Eat food to grow; walls and your own body kill. Food is worth
 *   10 points at 100% speed (scaled by the pot) and every bite speeds you up.
 */

#include "arcade.h"
#include "games.h"

#define SN_START_LEN     4
#define SN_STEP_MS_START 200    // move period at 100% speed
#define SN_STEP_MS_MIN   80
#define SN_STEP_MS_DEC   3      // per food eaten

#define SN_W     PLAY_W
#define SN_H     (LCD_H * 2)
#define SN_CELLS (SN_W * SN_H)

enum { SC_EMPTY, SC_BODY, SC_FOOD };  // half-cell contents

static const uint8_t snHalf[2][4] PROGMEM = {
  {0x1F, 0x1F, 0x1F, 0x00},          // body
  {0x04, 0x0E, 0x04, 0x00},          // food
};

static uint8_t sn_glyph_row(uint8_t g, uint8_t row) { return half_glyph_row(snHalf, g, row); }

// The body is stored as the heading of each link from tail to head, 2 bits
// each, in a ring buffer; snOcc has one bit per row for fast collision tests.
static uint8_t  snOcc[SN_W];
static uint8_t  snLinks[SN_CELLS / 4];
static uint16_t snTailIdx, snHeadIdx;
static uint8_t  snHeadX, snHeadY, snTailX, snTailY, snFoodX, snFoodY;
static uint8_t  snDir, snNext;
static uint16_t snLen;
static uint8_t  snStepMs;
static uint32_t snLastStepMs;
static bool     snArmed;

static uint8_t sn_get_link(uint16_t i) {
  return (snLinks[i >> 2] >> ((i & 3) * 2)) & 3;
}

static void sn_set_link(uint16_t i, uint8_t d) {
  uint8_t sh = (i & 3) * 2;
  snLinks[i >> 2] = (snLinks[i >> 2] & ~(3 << sh)) | (d << sh);
}

static uint16_t sn_next_idx(uint16_t i) { return (i + 1 == SN_CELLS) ? 0 : i + 1; }

static bool sn_occupied(uint8_t x, uint8_t y) { return (snOcc[x] >> y) & 1; }

// Food goes on a random free cell; false when the board is full.
static bool sn_place_food() {
  uint8_t x = rnd(SN_W), y = rnd(SN_H);
  for (uint16_t i = 0; i < SN_CELLS; i++) {
    if (!sn_occupied(x, y)) {
      snFoodX = x;
      snFoodY = y;
      return true;
    }
    if (++x == SN_W) {
      x = 0;
      if (++y == SN_H) y = 0;
    }
  }
  return false;
}

void sn_open() { load_glyphs(GAME_SNAKE, sn_glyph_row); }

void sn_start(uint32_t now) {
  memset(snOcc, 0, sizeof(snOcc));
  snTailX = 2;
  snTailY = snHeadY = SN_H / 2 - 1;
  snHeadX = snTailX + SN_START_LEN - 1;
  for (uint8_t x = snTailX; x <= snHeadX; x++) snOcc[x] |= 1 << snTailY;
  for (uint8_t i = 0; i < SN_START_LEN - 1; i++) sn_set_link(i, S_RIGHT);
  snTailIdx = 0;
  snHeadIdx = SN_START_LEN - 1;
  snLen = SN_START_LEN;
  snDir = snNext = S_RIGHT;
  snArmed = false;                   // ignore the start push until the stick centres
  snStepMs = SN_STEP_MS_START;
  score = 0;
  newBest = false;
  sn_place_food();
  snLastStepMs = now;
  phase = PH_PLAY;
}

static void sn_input() {
  uint8_t d = stick_dir();
  if (d == S_NONE) snArmed = true;
  else if (snArmed && d != ((snDir + 2) & 3)) snNext = d;  // no reversing into yourself
}

static void sn_step(uint32_t now) {
  snDir = snNext;
  int8_t nx = (int8_t)snHeadX + dirDx[snDir];
  int8_t ny = (int8_t)snHeadY + dirDy[snDir];
  if (nx < 0 || nx >= SN_W || ny < 0 || ny >= SN_H) { die(now); return; }

  bool eat = (nx == snFoodX && ny == snFoodY);
  if (!eat) {
    // The tail leaves first, so following right behind it is legal.
    snOcc[snTailX] &= ~(1 << snTailY);
    uint8_t d = sn_get_link(snTailIdx);
    snTailX += dirDx[d];
    snTailY += dirDy[d];
    snTailIdx = sn_next_idx(snTailIdx);
  }
  if (sn_occupied(nx, ny)) { die(now); return; }

  sn_set_link(snHeadIdx, snDir);
  snHeadIdx = sn_next_idx(snHeadIdx);
  snHeadX = nx;
  snHeadY = ny;
  snOcc[nx] |= 1 << ny;

  if (eat) {
    snLen++;
    score += speedPct / 10;
    if (score > SCORE_MAX) score = SCORE_MAX;
    if (snStepMs >= SN_STEP_MS_MIN + SN_STEP_MS_DEC) snStepMs -= SN_STEP_MS_DEC;
    if (!sn_place_food()) die(now);  // board full: nothing left to eat
  }
}

void sn_play(uint32_t now, bool pressed) {
  (void)pressed;
  sn_input();
  if (step_due(now, snLastStepMs, scaled_period(snStepMs))) sn_step(now);
}

void sn_draw(uint32_t now) {
  // While dying the body blinks; the food stays put.
  bool body = !(phase == PH_DEAD && now - deathMs < DEATH_MS && ((now - deathMs) & 0x80));
  for (uint8_t r = 0; r < LCD_H; r++) {
    for (uint8_t c = 0; c < SN_W; c++) {
      uint8_t half[2];
      for (uint8_t h = 0; h < 2; h++) {
        uint8_t y = 2 * r + h;
        if (body && sn_occupied(c, y))          half[h] = SC_BODY;
        else if (c == snFoodX && y == snFoodY)  half[h] = SC_FOOD;
        else                                    half[h] = SC_EMPTY;
      }
      frame[r][c] = (half[0] || half[1]) ? HALF_GLYPH(half[0], half[1]) : ' ';
    }
    frame[r][SEP_COL] = '|';
  }

  fb_text_P(0, HUD_COL, PSTR("SCORE"));
  fb_num(1, HUD_COL, score, 5);
  fb_text_P(2, HUD_COL, PSTR("LN"));
  fb_num(2, HUD_COL + 2, snLen, 3);
  fb_num(3, HUD_COL, speedPct, 4);
  frame[3][HUD_COL + 4] = '%';
}

void sn_title(uint32_t now) {
  fb_clear();
  fb_fill(0, 2, 5, HALF_GLYPH(SC_BODY, SC_EMPTY));
  frame[0][8] = HALF_GLYPH(SC_FOOD, SC_EMPTY);
  fb_center_P(0, 0, LCD_W, PSTR("~~~  S N A K E  ~~~"));
  frame[0][31] = HALF_GLYPH(SC_FOOD, SC_EMPTY);
  fb_fill(0, 33, 5, HALF_GLYPH(SC_BODY, SC_EMPTY));
  fb_text_P(1, 1, PSTR("STICK: steer"));
  fb_text_P(1, 21, PSTR("EAT FOOD TO GROW"));
  fb_text_P(2, 1, PSTR("AVOID WALLS & TAIL"));
  fb_text_P(2, 21, PSTR("BEST:"));
  fb_num(2, 27, bests[GAME_SNAKE], 5);
  draw_title_footer(now, PSTR("PUSH UP TO START"));
}
