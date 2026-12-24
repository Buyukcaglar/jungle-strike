/* SPDX-License-Identifier: GPL-3.0-or-later
 * The table of recompiled blocks (tools/x86/gen.py writes it). */
#pragma once
#include "x86.h"
typedef struct { void (*run)(void); uint16_t seg, off; uint16_t size; } RecBlock;   /* seg from the start of the image */
extern const RecBlock rec_blocks[];
extern const int rec_count;
bool rec_original(uint32_t a);              /* the 8 bytes at this address are as they were loaded */
extern const struct RecIdle { uint16_t off; bool al; } rec_idle[];     /* scene_GAME.c: the waiting loops, ends with 0 */
/* what the game's thread does now, for a look from another core (src/vita/plat.c): the number of a block, or one of these */
extern volatile unsigned rec_now;
enum { NOW_ROW = 65001, NOW_STEP, NOW_EVENTS, NOW_ROM, NOW_SCENE, NOW_SOUND, NOW_LEAVE, NOW_REST, NOW_NEXT, NOW_SKIP, NOW_BORROW, NOW_RETURN, NOW_TILES,
       NOW_SHOWS, NOW_PICTURE, NOW_COPY, NOW_STRING, NOW_MIX, NOW_PARTS, NOW_TEXTS, NOW_LINK, NOW_FRAME, NOW_COUNT };
/* around a function of our own; what was before goes on after it */
#define NOW_BEGIN(what) const unsigned now_was = rec_now; rec_now = (what)
#define NOW_END() (rec_now = now_was)
void rec_name(unsigned n, char *to, int size);
extern uint64_t rec_skipped, rec_ran;
void rec_init(uint16_t load_seg);           /* call it with the program just loaded */
