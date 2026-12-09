/*
 * Tetris (sideways)
 *   The well runs the length of the screen: 34 columns long, 8 half rows
 *   across. Pieces enter at the right and fall left; column 0 is the floor,
 *   so a cleared line is a full column. Each column is a bitmask of its 8
 *   halves.
 *   Stick up/down moves, right rotates, left soft drops, button hard drops.
 *   40/100/300/1200 points x level for 1-4 lines, scaled by the pot, which
 *   also sets how fast pieces fall. Level rises every 10 lines.
 */

#include "arcade.h"
#include "games.h"

#define TT_FALL_MS_START 400    // gravity period at level 1, 100% speed
#define TT_FALL_MS_MIN   60
#define TT_FALL_MS_DEC   30     // per level
#define TT_LINES_LEVEL   10     // lines per level
#define TT_SOFT_MS       35     // fall period while soft dropping
#define TT_DAS_MS        170    // hold before up/down auto-repeats
#define TT_ARR_MS        70     // up/down auto-repeat period
#define TT_CLEAR_MS      300    // full lines flash this long before vanishing

#define TT_LEN   PLAY_W
#define TT_WIDE  (LCD_H * 2)

enum { TC_EMPTY, TC_LOCKED, TC_ACTIVE };  // half-cell contents

static const uint8_t ttHalf[2][4] PROGMEM = {
  {0x1F, 0x1F, 0x1F, 0x00},          // locked
  {0x1F, 0x11, 0x1F, 0x00},          // falling
};

static uint8_t tt_glyph_row(uint8_t g, uint8_t row) { return half_glyph_row(ttHalf, g, row); }

// 4x4 piece bitmaps, bit 15 = (row 0, col 0). A piece row maps to the
// distance from the floor (row 0 is farthest), a piece column to the half row.
static const uint16_t ttShapes[7][4] PROGMEM = {
  {0x0F00, 0x2222, 0x00F0, 0x4444},  // I
  {0x44C0, 0x8E00, 0x6440, 0x0E20},  // J
  {0x4460, 0x0E80, 0xC440, 0x2E00},  // L
  {0xCC00, 0xCC00, 0xCC00, 0xCC00},  // O
  {0x06C0, 0x8C40, 0x6C00, 0x4620},  // S
  {0x0E40, 0x4C40, 0x4E00, 0x4640},  // T
  {0x0C60, 0x4C80, 0xC600, 0x2640},  // Z
};

static const uint16_t ttLineScore[5] = { 0, 40, 100, 300, 1200 };

static uint8_t  ttWell[TT_LEN];
static uint8_t  ttPiece, ttRot, ttNext;
static int8_t   ttX, ttY;            // piece origin: distance from floor, half row
static uint8_t  ttLevel;
static uint16_t ttLines;
static uint8_t  ttStick;             // stick direction last loop
static bool     ttSoftOk;            // soft drop needs a fresh push per piece
static bool     ttClearing;
static uint32_t ttLastFallMs, ttRepeatMs, ttClearMs;

// Cell i (0..3) of a piece; returns false once all four are listed.
static bool tt_cell(uint8_t p, uint8_t r, int8_t px, int8_t py, uint8_t i, int8_t &x, int8_t &y) {
  uint16_t s = pgm_read_word(&ttShapes[p][r]);
  for (uint8_t b = 0; b < 16; b++) {
    if (!(s & (0x8000u >> b))) continue;
    if (i-- == 0) {
      x = px + 3 - (b >> 2);
      y = py + (b & 3);
      return true;
    }
  }
  return false;
}

static bool tt_fits(uint8_t p, uint8_t r, int8_t px, int8_t py) {
  int8_t x, y;
  for (uint8_t i = 0; tt_cell(p, r, px, py, i, x, y); i++) {
    if (x < 0 || x >= TT_LEN || y < 0 || y >= TT_WIDE) return false;
    if ((ttWell[x] >> y) & 1) return false;
  }
  return true;
}

static uint16_t tt_fall_ms() {
  uint16_t dec = (uint16_t)(ttLevel - 1) * TT_FALL_MS_DEC;
  return (TT_FALL_MS_START - TT_FALL_MS_MIN > dec) ? TT_FALL_MS_START - dec : TT_FALL_MS_MIN;
}

static void tt_spawn(uint32_t now) {
  ttPiece = ttNext;
  ttNext = rnd(7);
  ttRot = 0;
  ttX = TT_LEN - 4;
  ttY = (TT_WIDE - 4) / 2;
  ttSoftOk = (ttStick != S_LEFT);
  ttLastFallMs = now;
  if (!tt_fits(ttPiece, ttRot, ttX, ttY)) die(now);  // stacked out
}

void tt_open() { load_glyphs(GAME_TETRIS, tt_glyph_row); }

void tt_start(uint32_t now) {
  memset(ttWell, 0, sizeof(ttWell));
  ttLevel = 1;
  ttLines = 0;
  ttClearing = false;
  ttStick = S_UP;                    // the start push must not also move the piece
  score = 0;
  newBest = false;
  ttNext = rnd(7);
  phase = PH_PLAY;
  tt_spawn(now);
}

static void tt_lock(uint32_t now) {
  int8_t x, y;
  for (uint8_t i = 0; tt_cell(ttPiece, ttRot, ttX, ttY, i, x, y); i++) ttWell[x] |= 1 << y;
  for (uint8_t c = 0; c < TT_LEN; c++) {
    if (ttWell[c] == 0xFF) {         // flash full lines before removing them
      ttClearing = true;
      ttClearMs = now;
      return;
    }
  }
  tt_spawn(now);
}

static void tt_clear_lines(uint32_t now) {
  uint8_t n = 0, dst = 0;
  for (uint8_t src = 0; src < TT_LEN; src++) {
    if (ttWell[src] == 0xFF) n++;
    else                     ttWell[dst++] = ttWell[src];
  }
  while (dst < TT_LEN) ttWell[dst++] = 0;

  score += (uint32_t)ttLineScore[n] * ttLevel * speedPct / 100;
  if (score > SCORE_MAX) score = SCORE_MAX;
  ttLines += n;
  ttLevel = 1 + ttLines / TT_LINES_LEVEL;
  ttClearing = false;
  tt_spawn(now);
}

// Gravity: one step toward the floor, locking if it can't move.
static void tt_fall(uint32_t now) {
  if (tt_fits(ttPiece, ttRot, ttX - 1, ttY)) ttX--;
  else                                       tt_lock(now);
}

// Rotate with simple kicks: try shifting across, then away from the floor.
static void tt_rotate() {
  static const int8_t kicks[][2] = { {0, 0}, {0, -1}, {0, 1}, {0, -2}, {0, 2}, {1, 0} };
  uint8_t r = (ttRot + 1) & 3;
  for (uint8_t k = 0; k < sizeof(kicks) / sizeof(kicks[0]); k++) {
    if (tt_fits(ttPiece, r, ttX + kicks[k][0], ttY + kicks[k][1])) {
      ttRot = r;
      ttX += kicks[k][0];
      ttY += kicks[k][1];
      return;
    }
  }
}

// Stick up/down moves across the well (with auto-repeat), right rotates,
// left soft drops, the button hard drops.
static void tt_input(uint32_t now, bool pressed) {
  uint8_t d = stick_dir();
  bool fresh = (d != ttStick);
  if (fresh) {
    ttStick = d;
    ttRepeatMs = now + TT_DAS_MS;
    ttSoftOk = true;
  }
  if (ttClearing) return;

  if (d == S_UP || d == S_DOWN) {
    if (fresh || (int32_t)(now - ttRepeatMs) >= 0) {
      if (!fresh) ttRepeatMs = now + TT_ARR_MS;
      int8_t ny = ttY + ((d == S_UP) ? -1 : 1);
      if (tt_fits(ttPiece, ttRot, ttX, ny)) ttY = ny;
    }
  } else if (d == S_RIGHT && fresh) {
    tt_rotate();
  }

  if (pressed) {
    while (tt_fits(ttPiece, ttRot, ttX - 1, ttY)) ttX--;
    tt_lock(now);
  }
}

static bool tt_soft_dropping() { return ttSoftOk && ttStick == S_LEFT; }

void tt_play(uint32_t now, bool pressed) {
  tt_input(now, pressed);
  if (phase != PH_PLAY) return;
  if (ttClearing) {
    if (now - ttClearMs >= TT_CLEAR_MS) tt_clear_lines(now);
  } else {
    uint16_t period = tt_soft_dropping() ? TT_SOFT_MS : scaled_period(tt_fall_ms());
    if (step_due(now, ttLastFallMs, period)) tt_fall(now);
  }
}

void tt_draw(uint32_t now) {
  // Falling piece as a half-row mask per column.
  uint8_t act[TT_LEN];
  memset(act, 0, sizeof(act));
  bool dying = (phase == PH_DEAD && now - deathMs < DEATH_MS && ((now - deathMs) & 0x80));
  if (!ttClearing && !dying) {
    int8_t x, y;
    for (uint8_t i = 0; tt_cell(ttPiece, ttRot, ttX, ttY, i, x, y); i++) act[x] |= 1 << y;
  }
  bool hideFull = ttClearing && ((now - ttClearMs) & 0x40);

  for (uint8_t r = 0; r < LCD_H; r++) {
    for (uint8_t c = 0; c < TT_LEN; c++) {
      uint8_t well = (dying || (hideFull && ttWell[c] == 0xFF)) ? 0 : ttWell[c];
      uint8_t half[2];
      for (uint8_t h = 0; h < 2; h++) {
        uint8_t y = 2 * r + h;
        if ((act[c] >> y) & 1)       half[h] = TC_ACTIVE;
        else if ((well >> y) & 1)    half[h] = TC_LOCKED;
        else                         half[h] = TC_EMPTY;
      }
      frame[r][c] = (half[0] || half[1]) ? HALF_GLYPH(half[0], half[1]) : ' ';
    }
    frame[r][SEP_COL] = '|';
  }

  // HUD: next piece (rows 0-1, same orientation as the well), score, level.
  fb_fill(0, HUD_COL, SIDE_W - 1, ' ');
  fb_fill(1, HUD_COL, SIDE_W - 1, ' ');
  frame[0][HUD_COL] = 'N';
  frame[1][HUD_COL] = 'X';
  uint8_t next[4] = {0, 0, 0, 0};
  int8_t x, y;
  for (uint8_t i = 0; tt_cell(ttNext, 0, 0, 0, i, x, y); i++) next[x] |= 1 << y;
  for (uint8_t r = 0; r < 2; r++) {
    for (uint8_t c = 0; c < 4; c++) {
      bool t = (next[c] >> (2 * r)) & 1, b = (next[c] >> (2 * r + 1)) & 1;
      if (t || b) frame[r][HUD_COL + 1 + c] = HALF_GLYPH(t ? TC_ACTIVE : TC_EMPTY, b ? TC_ACTIVE : TC_EMPTY);
    }
  }
  fb_num(2, HUD_COL, score, 5);
  if (now - speedChangedMs < SPEED_SHOW_MS) {
    fb_num(3, HUD_COL, speedPct, 4);
    frame[3][HUD_COL + 4] = '%';
  } else {
    fb_text_P(3, HUD_COL, PSTR("LV"));
    fb_num(3, HUD_COL + 2, ttLevel, 3);
  }
}

void tt_title(uint32_t now) {
  fb_clear();
  frame[0][2] = HALF_GLYPH(TC_ACTIVE, TC_ACTIVE);
  frame[0][3] = HALF_GLYPH(TC_ACTIVE, TC_EMPTY);
  fb_center_P(0, 0, LCD_W, PSTR("<<<  T E T R I S  <<<"));
  frame[0][35] = HALF_GLYPH(TC_LOCKED, TC_LOCKED);
  frame[0][36] = HALF_GLYPH(TC_EMPTY, TC_LOCKED);
  fb_text_P(1, 1, PSTR("U/D: move  R: turn"));
  fb_text_P(1, 21, PSTR("BLOCKS FALL LEFT"));
  fb_text_P(2, 1, PSTR("L: drop  BTN: slam"));
  fb_text_P(2, 21, PSTR("BEST:"));
  fb_num(2, 27, bests[GAME_TETRIS], 5);
  draw_title_footer(now, PSTR("PUSH UP TO START"));
}
