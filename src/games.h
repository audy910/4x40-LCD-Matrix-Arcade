// Entry points every game provides; main.cpp wires them into the registry.
//   open  - the game was picked on the menu: load its glyphs
//   start - begin a new round (sets phase = PH_PLAY)
//   title - draw the title screen
//   play  - one loop pass while playing: input and game logic
//   draw  - draw the playfield and HUD (while playing and while dead)
#pragma once

#include <stdint.h>

void tr_open();
void tr_start(uint32_t now);
void tr_title(uint32_t now);
void tr_play(uint32_t now, bool pressed);
void tr_draw(uint32_t now);

void sn_open();
void sn_start(uint32_t now);
void sn_title(uint32_t now);
void sn_play(uint32_t now, bool pressed);
void sn_draw(uint32_t now);

void fl_open();
void fl_start(uint32_t now);
void fl_title(uint32_t now);
void fl_play(uint32_t now, bool pressed);
void fl_draw(uint32_t now);

void tt_open();
void tt_start(uint32_t now);
void tt_title(uint32_t now);
void tt_play(uint32_t now, bool pressed);
void tt_draw(uint32_t now);

void fr_open();
void fr_start(uint32_t now);
void fr_title(uint32_t now);
void fr_play(uint32_t now, bool pressed);
void fr_draw(uint32_t now);
