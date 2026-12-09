/*
 * Temple Run
 *   You run along one of 4 lanes. The temple scrolls toward you.
 *     Wall    - solid, change lanes to dodge
 *     Barrier - low fence, jump over it          (ENABLE_JUMP)
 *     Branch  - overhead branch, slide under it  (ENABLE_SLIDE)
 *     Coin    - +10 points
 *   Speed rises every LEVEL_DIST steps, scaled live by the speed pot
 *   (50%..200%). Distance points scale with the pot, so running faster scores
 *   more.
 */

#include "arcade.h"
#include "games.h"

#define PLAYER_COL     4
#define STEP_MS_START  170      // scroll period at level 1
#define STEP_MS_MIN    60
#define STEP_MS_DEC    8        // per level
#define LEVEL_DIST     120      // steps per level
#define MAX_LEVEL      15
#define JUMP_STEPS     3
#define SLIDE_STEPS    3
#define LANE_REPEAT_MS 130      // auto-repeat while the stick is held
#define COIN_POINTS    10

enum {
  G_RUN1 = 0, G_RUN2, G_JUMP, G_SLIDE, G_BARRIER, G_BRANCH, G_WALL, G_COIN
};
#define G_EMPTY ' '

static const uint8_t glyphs[8][8] PROGMEM = {
  {0x06, 0x06, 0x04, 0x0E, 0x15, 0x04, 0x0A, 0x11}, // RUN1: stride
  {0x06, 0x06, 0x04, 0x0E, 0x0E, 0x04, 0x0C, 0x04}, // RUN2: passing step
  {0x06, 0x06, 0x15, 0x0E, 0x04, 0x1B, 0x00, 0x00}, // JUMP: tucked, feet up
  {0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x1F, 0x14}, // SLIDE: flat on ground
  {0x00, 0x00, 0x00, 0x00, 0x00, 0x1F, 0x0A, 0x0A}, // BARRIER: low fence
  {0x1F, 0x1F, 0x04, 0x0A, 0x00, 0x00, 0x00, 0x00}, // BRANCH: overhead
  {0x1F, 0x1B, 0x1B, 0x1F, 0x0E, 0x0E, 0x1F, 0x1B}, // WALL: stone bricks
  {0x00, 0x0E, 0x11, 0x15, 0x15, 0x11, 0x0E, 0x00}, // COIN
};

static uint8_t tr_glyph_row(uint8_t g, uint8_t row) { return pgm_read_byte(&glyphs[g][row]); }

static uint8_t  world[LCD_H][PLAY_W];
static uint8_t  lane;
static uint8_t  airTicks, slideTicks;
static uint8_t  animFrame;
static uint8_t  level;
static uint8_t  stepMs;
static uint8_t  gap;
static uint8_t  coinLane, coinLeft;
static uint32_t distance, coins;
static uint32_t runPoints;           // distance points in hundredths, weighted by speed
static uint32_t lastStepMs, lastMoveMs;
static int8_t   lastDir;
#define DIR_LOCKED 2
static bool     slideHeld;

void tr_open() { load_glyphs(GAME_TEMPLE, tr_glyph_row); }

void tr_start(uint32_t now) {
  memset(world, G_EMPTY, sizeof(world));
  lane = 1;
  airTicks = slideTicks = 0;
  animFrame = 0;
  level = 1;
  stepMs = STEP_MS_START;
  gap = 10;                          // a short runway before the first obstacle
  coinLeft = 0;
  distance = coins = score = runPoints = 0;
  newBest = false;
  lastStepMs = now;
  lastDir = DIR_LOCKED;              // the start push must not also move a lane
  slideHeld = true;                  // ignore a stick already pushed at start
  phase = PH_PLAY;
}

static void update_score() {
  score = runPoints / 100 + coins * COIN_POINTS;
  if (score > SCORE_MAX) score = SCORE_MAX;
}

static void check_collision(uint32_t now) {
  uint8_t &cell = world[lane][PLAYER_COL];
  switch (cell) {
    case G_COIN:    coins++; cell = G_EMPTY; update_score(); break;
    case G_WALL:    die(now); break;
    case G_BARRIER: if (!airTicks)   die(now); break;
    case G_BRANCH:  if (!slideTicks) die(now); break;
  }
}

// Build the column entering on the right edge. At most two walls per
// obstacle column, so there is always a lane you can survive in.
static void spawn_column(uint8_t col[LCD_H]) {
  for (uint8_t r = 0; r < LCD_H; r++) col[r] = G_EMPTY;

  if (gap) {
    gap--;
  } else {
    const uint8_t wallP    = 18 + level * 2;
    const uint8_t barrierP = ENABLE_JUMP ? wallP + 22 : wallP;
    const uint8_t branchP  = ENABLE_SLIDE ? barrierP + 18 : barrierP;
    uint8_t walls = 0, placed = 0;
    uint8_t start = rnd(LCD_H);
    for (uint8_t i = 0; i < LCD_H; i++) {
      uint8_t r = (start + i) & 3;
      uint8_t p = rnd(100);
      if (p < wallP && walls < 2)  { col[r] = G_WALL; walls++; placed++; }
      else if (p < barrierP)       { col[r] = G_BARRIER; placed++; }
      else if (p < branchP)        { col[r] = G_BRANCH;  placed++; }
    }
    if (!placed) col[rnd(LCD_H)] = G_WALL;

    uint8_t minGap = (level < 9) ? 8 - level / 2 : 4;
    gap = minGap + rnd(4);
  }

  // Coin trails weave through whatever lane is free.
  if (coinLeft) {
    if (col[coinLane] == G_EMPTY) col[coinLane] = G_COIN;
    coinLeft--;
  } else if (rnd(100) < 7) {
    coinLane = rnd(LCD_H);
    coinLeft = 3 + rnd(6);
  }
}

static void tr_step(uint32_t now) {
  for (uint8_t r = 0; r < LCD_H; r++) memmove(&world[r][0], &world[r][1], PLAY_W - 1);

  uint8_t col[LCD_H];
  spawn_column(col);
  for (uint8_t r = 0; r < LCD_H; r++) world[r][PLAY_W - 1] = col[r];

  distance++;
  runPoints += speedPct;
  animFrame ^= 1;
  if (distance % LEVEL_DIST == 0 && level < MAX_LEVEL) {
    level++;
    uint8_t dec = (level - 1) * STEP_MS_DEC;
    stepMs = (STEP_MS_START - STEP_MS_MIN > dec) ? STEP_MS_START - dec : STEP_MS_MIN;
  }
  update_score();

  check_collision(now);
  if (airTicks)   airTicks--;
  if (slideTicks) slideTicks--;
}

static void tr_input(uint32_t now, bool pressed) {
  // Lanes: edge-triggered with auto-repeat, never blocks the game loop.
  uint16_t y = adc_read(JOY_Y_CH);
  int8_t dir = (y > JOY_HI) ? -1 : (y < JOY_LO) ? 1 : 0;
  if (dir == 0) {
    lastDir = 0;
  } else if (lastDir == DIR_LOCKED) {
    // wait for the stick to return to centre
  } else if (dir != lastDir || now - lastMoveMs >= LANE_REPEAT_MS) {
    int8_t target = (int8_t)lane + dir;
    if (target >= 0 && target < LCD_H) {
      lane = target;
      check_collision(now);
    }
    lastDir = dir;
    lastMoveMs = now;
  }
  if (phase != PH_PLAY) return;

  if (pressed && !airTicks && !slideTicks) airTicks = JUMP_STEPS;

#if ENABLE_SLIDE
  // Either sideways direction slides, so stick orientation doesn't matter.
  uint16_t x = adc_read(JOY_X_CH);
  bool slide = (x > JOY_HI) || (x < JOY_LO);
  if (slide && !slideHeld && !airTicks && !slideTicks) slideTicks = SLIDE_STEPS;
  slideHeld = slide;
#endif
}

void tr_play(uint32_t now, bool pressed) {
  tr_input(now, pressed);
  if (phase == PH_PLAY && step_due(now, lastStepMs, scaled_period(stepMs))) tr_step(now);
}

void tr_draw(uint32_t now) {
  for (uint8_t r = 0; r < LCD_H; r++) {
    memcpy(frame[r], world[r], PLAY_W);
    frame[r][SEP_COL] = '|';
  }

  uint8_t g;
  if (phase == PH_DEAD)  g = ((now - deathMs) & 0x80) ? G_DEAD : G_RUN1;
  else if (airTicks)     g = G_JUMP;
  else if (slideTicks)   g = G_SLIDE;
  else                   g = animFrame ? G_RUN2 : G_RUN1;
  if (phase == PH_DEAD && now - deathMs >= DEATH_MS) g = G_DEAD;
  frame[lane][PLAYER_COL] = g;

  fb_text_P(0, HUD_COL, PSTR("SCORE"));
  fb_num(1, HUD_COL, score, 5);
  frame[2][HUD_COL] = G_COIN;
  fb_num(2, HUD_COL + 1, coins, 4);
  if (now - speedChangedMs < SPEED_SHOW_MS) {
    fb_num(3, HUD_COL, speedPct, 4);
    frame[3][HUD_COL + 4] = '%';
  } else {
    fb_text_P(3, HUD_COL, PSTR("LV"));
    fb_num(3, HUD_COL + 2, level, 3);
  }
}

void tr_title(uint32_t now) {
  fb_clear();
  frame[0][3] = G_RUN1;
  fb_center_P(0, 0, LCD_W, PSTR("== TEMPLE  RUN  40x4 =="));
  frame[0][36] = G_COIN;
  fb_text_P(1, 1, PSTR("STICK U/D: lane"));
#if ENABLE_JUMP
  fb_text_P(2, 1, PSTR("BUTTON   : jump"));
#endif
#if ENABLE_SLIDE
  fb_text_P(1, 21, PSTR("STICK L/R: slide"));
#endif
  fb_text_P(2, 21, PSTR("BEST:"));
  fb_num(2, 27, bests[GAME_TEMPLE], 5);
  draw_title_footer(now, PSTR("PUSH UP TO RUN >>"));
}
