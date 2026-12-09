// LCD driver (4-bit, write-only, dual controller) and frame buffer helpers.

#include "arcade.h"
#include <util/delay.h>

// HD44780 needs ~37 us per instruction/data byte. LiquidCrystal waits 100 us
// per nibble; 80 us per byte keeps a safe margin for this older panel.
#define LCD_EXEC_US 80

#define GLYPHS_NONE 0xFF

uint8_t        frame[LCD_H][LCD_W];   // what we want on the glass
static uint8_t shown[LCD_H][LCD_W];   // what is on the glass
static uint8_t cursorAddr[2];         // tracked DDRAM address per controller
static uint8_t glyphSet = GLYPHS_NONE; // which glyphs are in CGRAM

// LCD DB4..DB7 sit on PD5, PD4, PD3, PD2 (reversed order), so each 4-bit
// value is translated through a lookup table instead of a plain shift.
static const uint8_t nibbleToPort[16] = {
  0x00, 0x20, 0x10, 0x30, 0x08, 0x28, 0x18, 0x38,
  0x04, 0x24, 0x14, 0x34, 0x0C, 0x2C, 0x1C, 0x3C,
};

// Sends the upper four bits of v.
static void lcd_nibble(uint8_t v, uint8_t e) {
  DATA_PORT = (DATA_PORT & ~DATA_MASK) | nibbleToPort[v >> 4];
  CTRL_PORT |= e;
  _delay_us(1);                      // E pulse >= 450 ns
  CTRL_PORT &= ~e;
  _delay_us(1);
}

// Clock one byte into a controller without waiting for it to execute.
static void lcd_send(uint8_t v, uint8_t e, uint8_t rs) {
  if (rs) CTRL_PORT |= RS_PIN;
  else    CTRL_PORT &= ~RS_PIN;
  lcd_nibble(v, e);
  lcd_nibble(v << 4, e);
}

static void lcd_write(uint8_t v, uint8_t e, uint8_t rs) {
  lcd_send(v, e, rs);
  _delay_us(LCD_EXEC_US);
}

static inline void lcd_cmd(uint8_t c, uint8_t e) { lcd_write(c, e, 0); }

// Both controllers are initialised in lock-step by strobing E1 and E2 together.
void lcd_init() {
  CTRL_PORT &= ~(RS_PIN | E_BOTH);
  _delay_ms(50);                     // power-on settle

  lcd_nibble(0x30, E_BOTH); _delay_ms(5);
  lcd_nibble(0x30, E_BOTH); _delay_us(150);
  lcd_nibble(0x30, E_BOTH); _delay_us(150);
  lcd_nibble(0x20, E_BOTH); _delay_us(150);   // now in 4-bit mode

  lcd_cmd(0x28, E_BOTH);             // 4-bit, 2 lines, 5x8
  lcd_cmd(0x08, E_BOTH);             // display off
  lcd_cmd(0x01, E_BOTH); _delay_ms(2);
  lcd_cmd(0x06, E_BOTH);             // increment, no shift
  lcd_cmd(0x0C, E_BOTH);             // display on, cursor off

  cursorAddr[0] = cursorAddr[1] = 0;
  memset(shown, ' ', sizeof(shown));
}

// Each game has its own 8 custom characters; swap them in when it opens.
// set identifies the glyphs (the game index) so a reload can be skipped.
void load_glyphs(uint8_t set, GlyphRowFn rowFn) {
  if (set == glyphSet) return;
  glyphSet = set;
  lcd_cmd(0x40, E_BOTH);             // CGRAM address 0
  for (uint8_t g = 0; g < 8; g++) {
    for (uint8_t row = 0; row < 8; row++) lcd_write(rowFn(g, row), E_BOTH, 1);
  }
  lcd_cmd(0x80, E_BOTH);             // back to DDRAM 0
  cursorAddr[0] = cursorAddr[1] = 0;
}

// Rewrite consecutive CGRAM slots starting at slot g (8 bytes each).
void lcd_set_glyphs(uint8_t g, const uint8_t *rows, uint8_t len) {
  lcd_cmd(0x40 | (g << 3), E_BOTH);
  for (uint8_t i = 0; i < len; i++) lcd_write(rows[i], E_BOTH, 1);
  lcd_cmd(0x80, E_BOTH);
  cursorAddr[0] = cursorAddr[1] = 0;
}

// Each controller owns 80 cells (its two rows). They are scanned playfield
// first (row A cols 0..33, row B cols 0..33), then the divider + HUD, so the
// moving objects always land before the score digits.
#define CELLS_PER_CTL (2 * LCD_W)

// Produce the next byte controller k needs: a set-address command when the
// next changed cell isn't where its cursor already is, otherwise the
// character itself (riding auto-increment). Returns false when k is done.
static bool next_op(uint8_t k, uint8_t &pos, uint8_t &val, uint8_t &rs) {
  while (pos < CELLS_PER_CTL) {
    uint8_t sub, c;
    if (pos < 2 * PLAY_W) {
      sub = pos >= PLAY_W;
      c   = pos - (sub ? PLAY_W : 0);
    } else {
      uint8_t p = pos - 2 * PLAY_W;
      sub = p >= SIDE_W;
      c   = PLAY_W + p - (sub ? SIDE_W : 0);
    }
    const uint8_t r = 2 * k + sub;
    if (frame[r][c] != shown[r][c]) {
      const uint8_t addr = (sub ? 0x40 : 0x00) + c;
      if (cursorAddr[k] != addr) {
        val = 0x80 | addr; rs = 0;
        cursorAddr[k] = addr;
        return true;                 // same cell again next call, for its data
      }
      val = frame[r][c]; rs = 1;
      shown[r][c] = val;
      cursorAddr[k] = addr + 1;
      pos++;
      return true;
    }
    pos++;
  }
  return false;
}

// Push only the cells that changed, to both controllers in parallel: while
// one is busy executing a byte the other is being fed, so a full-screen
// update costs about half the time and the top and bottom halves move together.
void lcd_flush() {
  uint8_t pos0 = 0, pos1 = 0, v, rs;
  for (;;) {
    bool a = next_op(0, pos0, v, rs);
    if (a) lcd_send(v, E1_PIN, rs);
    bool b = next_op(1, pos1, v, rs);
    if (b) lcd_send(v, E2_PIN, rs);
    if (!a && !b) break;
    _delay_us(LCD_EXEC_US);          // each controller got at most one byte
  }
}

// ---------------------------------------------------------------------------
// Frame buffer helpers
// ---------------------------------------------------------------------------
void fb_clear() { memset(frame, ' ', sizeof(frame)); }

void fb_fill(uint8_t r, uint8_t c, uint8_t len, uint8_t ch) {
  memset(&frame[r][c], ch, len);
}

void fb_text_P(uint8_t r, uint8_t c, PGM_P s) {
  uint8_t ch;
  while (c < LCD_W && (ch = pgm_read_byte(s++))) frame[r][c++] = ch;
}

void fb_center_P(uint8_t r, uint8_t c, uint8_t width, PGM_P s) {
  uint8_t len = strlen_P(s);
  fb_text_P(r, c + ((len < width) ? (width - len) / 2 : 0), s);
}

// Right-aligned, space-padded decimal.
void fb_num(uint8_t r, uint8_t c, uint32_t v, uint8_t width) {
  for (int8_t i = width - 1; i >= 0; i--) {
    frame[r][c + i] = (v || i == width - 1) ? '0' + (v % 10) : ' ';
    v /= 10;
  }
}
