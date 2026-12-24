// SPDX-License-Identifier: GPL-3.0-or-later
/* scene_jungle.c - where Jungle Strike (DOS, CD) keeps its world. See scene.h. */
#include "scene.h"
#include "rec.h"

/* The map: one sheet of tiles of 16x16 pixels, 256 of them; the number's next bits mirror a tile. */
static uint32_t base, width;
static void ids(int tx, int ty, int n, uint16_t *to) { rd_block((uint8_t *)to, ((base + (uint32_t)ty * width / 8) << 4 & 0xfffff) + (uint32_t)tx * 2, (uint32_t)n * 2); }
static uint32_t first(uint32_t n) { return (n & 255) << 8; }
static void draw(uint8_t *to, const uint8_t *p, uint32_t n)
{
    int r, c;
    for (r = 0; r < 16; r++) {
        const uint8_t *q = p + (n & 0x200 ? 15 - r : r) * 16;
        uint8_t *o = to + r * SCENE_W;
        if (!(n & 0x100)) memcpy(o, q, 16);
        else for (c = 0; c < 16; c++) o[c] = q[15 - c];
    }
}
static void map(const SceneGame *g, Scene *s)
{
    const SceneTiles t = {16, (uint32_t)(uint16_t)(scene_map_ptr((uint16_t)scene_word(0x961d)) + 1) << 4, ids, first, draw};
    (void)g;
    base = scene_word(0x961f);
    width = scene_word((uint16_t)(0x17ea + scene_word(0x5b0a) * 2));
    scene_tiles(s, &t);
}

const SceneGame scene_game = {
    .list = 0xe8a0, .list_static = 0xe9bb, .list_moving = 0xebea, .background = 0x1527, .replay = 0x16bd, .replayed = 0x16c2,
    .add_block = 0xe398, .map_ptr = 0x02b9, .sprite = 0x0fbe5c14, .replay_fn = 0x0fbe6530, .static_at = 8,
    .w = 0x93a, .h = 0x93c, .pitch = 0x948, .offset = 0x94a, .seg = 0x94c, .cam_x = 0x51d2, .cam_y = 0x51d4, .org_x = 0x16a3, .org_y = 0x16a5,
    .free_seg = 2, .queue_seg = 0x17d4, .queue_n = 0x17d6, .queue_max = 0x17d8, .sort_n = 0x5dc0, .statics = 0x5d10,
    .head_arg = 0x1fca, .block_arg = 0x1fe0, .blocks = 0x5ce4, .blocks_now = 0x5d1e,
    .emit_static = 0xf090, .emit_moving = 0xf5e0, .map = map};

/* the music device the player chose in the options: 0 none, 1 AdLib, 2 Sound Blaster, 3 MT-32, 4 Sound Canvas */
const struct RecIdle rec_idle[] = {
    {0x160c, false}, {0x1616, false}, {0x1704, false}, {0x18b5, false}, {0x23a0, false}, {0x3865, false}, {0x4711, false},
    {0x0ade, true}, {0x0ae3, true}, {0x0af4, true}, {0x0af9, true}, {0x0b96, true}, {0x0b9b, true}, {0x0f09, true}, {0, false}};
const uint32_t dos_music_at = 0x16d9 * 16 + 0x1dc9;     /* data segment, from where the program is loaded */
