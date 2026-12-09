/*
 * Shared declarations for ARCADE 40x4: hardware, layout, the LCD driver,
 * input, timing and scores. Each game lives in its own .cpp file and is
 * registered in main.cpp.
 *
 * Wiring (same as the LiquidCrystal(12, 11, 5, 4, 3, 2) / E2 = 10 sketch)
 *   LCD RS  -> D12 (PB4)          LCD R/W -> GND
 *   LCD E1  -> D11 (PB3)  top two lines (controller 1)
 *   LCD E2  -> D10 (PB2)  bottom two lines (controller 2)
 *   LCD DB4 -> D5  (PD5)          LCD DB5 -> D4 (PD4)
 *   LCD DB6 -> D3  (PD3)          LCD DB7 -> D2 (PD2)
 *   LCD DB0..DB3 -> unconnected
 *   Joystick VRy -> A1   (up / down)
 *   Joystick VRx -> A0   (left / right: menu, Snake steering, Temple Run slide)
 *   Speed pot    -> A2   (wiper; outer legs to 5V and GND, swap them to reverse)
 *   Button       -> D8 (PB0) to GND (menu select, start, Temple Run jump)
 */
#pragma once

#include <avr/io.h>
#include <avr/pgmspace.h>
#include <stdint.h>
#include <string.h>

// ---------------------------------------------------------------------------
// Hardware
// ---------------------------------------------------------------------------
#define ENABLE_JUMP  1          // 0 disables the button (and Temple Run jumps)
#define ENABLE_SLIDE 1
#define JOY_X_INVERT 0          // set to 1 if left and right come out swapped

#define RS_PIN   (1 << PORTB4)  // D12
#define E1_PIN   (1 << PORTB3)  // D11
#define E2_PIN   (1 << PORTB2)  // D10
#define BTN_PIN  (1 << PORTB0)  // D8 (only used with ENABLE_JUMP)
#define E_BOTH   (E1_PIN | E2_PIN)

#define DATA_PORT PORTD
#define DATA_DDR  DDRD
#define DATA_MASK 0x3C          // PD2..PD5
#define CTRL_PORT PORTB

#define JOY_X_CH  0             // A0
#define JOY_Y_CH  1             // A1
#define JOY_HI    700
#define JOY_LO    300
#define POT_CH    2             // A2

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------
#define LCD_W      40
#define LCD_H      4
#define PLAY_W     34           // columns 0..33 are the playfield
#define SEP_COL    34           // divider
#define HUD_COL    35           // columns 35..39 are the HUD
#define SIDE_W     (LCD_W - PLAY_W)

// ---------------------------------------------------------------------------
// Shared tuning
// ---------------------------------------------------------------------------
#define SPEED_MIN_PCT  50       // pot fully one way: half speed
#define SPEED_MAX_PCT  200      // pot fully the other way: double speed
#define STEP_MS_FLOOR  30       // never step faster than this
#define SPEED_SHOW_MS  1500     // HUD shows the speed this long after a change
#define DEBOUNCE_MS    25
#define DEATH_MS       900      // death animation before the restart prompt
#define SCORE_MAX      99999UL

// ---------------------------------------------------------------------------
// Games (order must match the registry in main.cpp)
// ---------------------------------------------------------------------------
enum { GAME_TEMPLE, GAME_SNAKE, GAME_FLAPPY, GAME_TETRIS, GAME_FROGGER, NUM_GAMES };

enum Phase : uint8_t { PH_MENU, PH_TITLE, PH_PLAY, PH_DEAD };

#define G_DEAD 'X'              // drawn where the player died

// ---------------------------------------------------------------------------
// LCD and frame buffer (lcd.cpp)
// ---------------------------------------------------------------------------
extern uint8_t frame[LCD_H][LCD_W];  // what we want on the glass

typedef uint8_t (*GlyphRowFn)(uint8_t g, uint8_t row);

void lcd_init();
void load_glyphs(uint8_t set, GlyphRowFn rowFn);  // no-op if set is already loaded
void lcd_set_glyphs(uint8_t g, const uint8_t *rows, uint8_t len);
void lcd_flush();

void fb_clear();
void fb_fill(uint8_t r, uint8_t c, uint8_t len, uint8_t ch);
void fb_text_P(uint8_t r, uint8_t c, PGM_P s);
void fb_center_P(uint8_t r, uint8_t c, uint8_t width, PGM_P s);
void fb_num(uint8_t r, uint8_t c, uint32_t v, uint8_t width);

// ---------------------------------------------------------------------------
// Input (input.cpp)
// ---------------------------------------------------------------------------
// Stick directions double as headings (clockwise from up).
enum { S_UP, S_RIGHT, S_DOWN, S_LEFT, S_NONE };

extern const int8_t dirDx[4];
extern const int8_t dirDy[4];

extern uint8_t  speedPct;
extern uint32_t speedChangedMs;

uint16_t adc_read(uint8_t ch);
bool     button_pressed(uint32_t now);
void     speed_init();
void     read_speed(uint32_t now);
uint8_t  stick_dir();
uint8_t  stick_edge();
void     stick_lock();

// ---------------------------------------------------------------------------
// Core: time, RNG, scores, shared screens (core.cpp)
// ---------------------------------------------------------------------------
extern Phase    phase;
extern uint8_t  game;                // selected / running game
extern uint32_t score, bests[NUM_GAMES];
extern bool     newBest;
extern uint32_t deathMs;

void     timer_init();
uint32_t now_ms();
uint8_t  rnd(uint8_t n);             // 0..n-1
void     stir_rng(uint32_t now);
void     load_bests();
void     die(uint32_t now);
uint16_t scaled_period(uint16_t baseMs);
bool     step_due(uint32_t now, uint32_t &last, uint16_t period);

// Half-cell glyphs (Snake, Tetris): every combination of (top half, bottom
// half) contents, where each half is empty or one of two kinds of block.
// 3*3 - 1 (both empty is a space) = 8. patterns[k] is the 4-row block drawn
// for kind k + 1.
#define HALF_GLYPH(top, bot) ((top) * 3 + (bot) - 1)
uint8_t half_glyph_row(const uint8_t (*patterns)[4], uint8_t g, uint8_t row);

void draw_title_footer(uint32_t now, PGM_P go);
void draw_game_over(uint32_t now);
