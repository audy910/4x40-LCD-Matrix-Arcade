/*
 * ARCADE 40x4: TEMPLE RUN + SNAKE + FLAPPY BIRD + TETRIS + FROGGER
 * Arduino Uno + Optrex DMC40457 (40x4 character LCD, two HD44780 controllers)
 * + analog joystick module. Wiring is listed in arcade.h.
 *
 * Home screen
 *   Stick up/down picks a game, stick sideways or the button opens it.
 *   On a game's title or game-over screen: up (or button) plays, sideways
 *   goes back to the home screen.
 *
 * Files
 *   arcade.h        hardware, layout, shared declarations
 *   lcd.cpp         LCD driver and frame buffer
 *   input.cpp       joystick, button, speed pot
 *   core.cpp        timebase, RNG, best scores, shared screens
 *   games.h         the entry points each game provides
 *   temple_run.cpp, snake.cpp, flappy_bird.cpp, tetris.cpp, frogger.cpp
 *   main.cpp        game registry, menu, main loop
 *
 * Best scores for every game are kept in EEPROM.
 */

#include "arcade.h"
#include "games.h"
#include <avr/interrupt.h>

// ---------------------------------------------------------------------------
// Game registry (same order as the GAME_* enum in arcade.h)
// ---------------------------------------------------------------------------
struct GameDef {
  PGM_P name;
  void (*open)();
  void (*start)(uint32_t now);
  void (*title)(uint32_t now);
  void (*play)(uint32_t now, bool pressed);
  void (*draw)(uint32_t now);
};

static const char nameTemple[]  PROGMEM = "TEMPLE RUN";
static const char nameSnake[]   PROGMEM = "SNAKE";
static const char nameFlappy[]  PROGMEM = "FLAPPY BIRD";
static const char nameTetris[]  PROGMEM = "TETRIS";
static const char nameFrogger[] PROGMEM = "FROGGER";

static const GameDef games[NUM_GAMES] PROGMEM = {
  { nameTemple,  tr_open, tr_start, tr_title, tr_play, tr_draw },
  { nameSnake,   sn_open, sn_start, sn_title, sn_play, sn_draw },
  { nameFlappy,  fl_open, fl_start, fl_title, fl_play, fl_draw },
  { nameTetris,  tt_open, tt_start, tt_title, tt_play, tt_draw },
  { nameFrogger, fr_open, fr_start, fr_title, fr_play, fr_draw },
};

// The registry lives in flash; copy the running game's entry into RAM.
static GameDef current;

static void select_game() { memcpy_P(&current, &games[game], sizeof(current)); }

// ---------------------------------------------------------------------------
// Screens and navigation
// ---------------------------------------------------------------------------
static void draw_menu(uint32_t now) {
  fb_clear();
  if ((now >> 11) & 1) fb_center_P(0, 0, LCD_W, PSTR("U/D: CHOOSE    L/R OR BUTTON: PLAY"));
  else                 fb_center_P(0, 0, LCD_W, PSTR("====  SELECT A GAME  ===="));
  // Three rows of games; the list scrolls to keep the selection visible.
  static uint8_t top;
  if (game < top)     top = game;
  if (game > top + 2) top = game - 2;
  for (uint8_t i = top; i < NUM_GAMES && i < top + 3; i++) {
    uint8_t r = 1 + i - top;
    if (i == game) {
      frame[r][3] = '>';
      if ((now >> 8) & 1) frame[r][4] = '>';
    }
    fb_text_P(r, 6, (PGM_P)pgm_read_word(&games[i].name));
    fb_text_P(r, 24, PSTR("BEST"));
    fb_num(r, 29, bests[i], 5);
  }
  if (top > 0)             frame[1][37] = '^';
  if (top + 3 < NUM_GAMES) frame[3][37] = 'v';
}

static void open_game() {
  select_game();
  current.open();
  phase = PH_TITLE;
}

// Title and game-over screens: up (or the button) plays, sideways goes back
// to the menu. Returns true if the screen was left.
static bool title_input(uint32_t now, bool pressed) {
  uint8_t e = stick_edge();
  if (e == S_UP || pressed) {
    current.start(now);
    return true;
  }
  if (e == S_LEFT || e == S_RIGHT) {
    phase = PH_MENU;
    return true;
  }
  return false;
}

// ---------------------------------------------------------------------------
// Setup / main loop
// ---------------------------------------------------------------------------
static void init_hardware() {
  DATA_DDR |= DATA_MASK;             // LCD DB4..DB7
  DDRB  |= RS_PIN | E_BOTH;
#if ENABLE_JUMP
  DDRB  &= ~BTN_PIN;
  PORTB |= BTN_PIN;                  // pull-up
#endif

  ADCSRA = (1 << ADEN) | (1 << ADPS2) | (1 << ADPS1) | (1 << ADPS0);  // 125 kHz

  timer_init();
  sei();

  lcd_init();
}

int main() {
  init_hardware();
  load_bests();
  speed_init();

  for (;;) {
    uint32_t now = now_ms();
    bool pressed = button_pressed(now);
    read_speed(now);

    switch (phase) {
      case PH_MENU: {
        stir_rng(now);
        uint8_t e = stick_edge();
        if (e == S_UP && game > 0)                     game--;
        else if (e == S_DOWN && game < NUM_GAMES - 1)  game++;
        if (pressed || e == S_LEFT || e == S_RIGHT) open_game();
        else                                        draw_menu(now);
        break;
      }

      case PH_TITLE:
        stir_rng(now);
        if (!title_input(now, pressed)) current.title(now);
        break;

      case PH_PLAY:
        current.play(now, pressed);
        current.draw(now);
        break;

      case PH_DEAD:
        current.draw(now);
        if (now - deathMs >= DEATH_MS) {
          draw_game_over(now);
          title_input(now, pressed);
        }
        break;
    }

    lcd_flush();
  }
}
