/* The engine's changes to single instructions of the game (config/patches.json) for a version
 * that runs straight from its ROM, through the interpreter. The recompiler
 * (tools/lib/codegen.mjs) writes the same changes into the C it generates; here each one is a
 * hand-written stand-in that the dispatcher (machine.c) calls in place of the instruction.
 * Operands that differ from place to place are read from the instruction itself, and with
 * widescreen, the cheats and the randomizer off each one does exactly what it stands in for. */
#include "game.h"
#include "recomp_rt.h"

static uint32_t rom16(uint32_t a) { return (uint32_t)bus.rom[a] << 8 | bus.rom[a + 1]; }
#define BEGIN CYC(rom16(pc))

/* cmpi.w #limit,Dn */
static uint32_t sprite_cull(uint32_t pc) {
    BEGIN;
    cmpw(rom16(pc + 2) + patch_cull_widen, (D(rom16(pc) & 7) + patch_cull_left) & 0xFFFFu);
    return pc + 4;
}
/* tst.w d1 */
static uint32_t cam_min_test(uint32_t pc) { BEGIN; cmpw(cam_margin(), D(1) & 0xFFFFu); return pc + 2; }
/* clr.w d1 */
static uint32_t cam_min_set(uint32_t pc) { BEGIN; setw(&D(1), cam_margin()); logicw(D(1) & 0xFFFFu); return pc + 2; }
/* move.w ($FF177A).l,d0 */
static uint32_t cam_max_load(uint32_t pc) {
    BEGIN;
    setw(&D(0), rd16(0xFF177A) - cam_margin()); logicw(D(0) & 0xFFFFu);
    return pc + 6;
}
/* sub.w d0,d1 */
static uint32_t player_damage(uint32_t pc) {
    BEGIN;
    setw(&D(1), subw(patch_no_damage ? 0u : (D(0) & 0xFFFFu), D(1) & 0xFFFFu));
    return pc + 2;
}
/* move.w d6,$86(a0) or move.w $90(a6),$86(a0) */
static uint32_t hit(uint32_t pc) {
    BEGIN;
    bool reg = (rom16(pc) & 0x38) == 0;
    uint32_t v = reg ? D(rom16(pc) & 7) & 0xFFFFu : rd16(A(6) + rom16(pc + 2));
    wr16(A(0) + 0x86, hit_damage(A(0), v)); logicw(v);
    return pc + (reg ? 4 : 6);
}
/* move.w $8C(a0),d0 */
static uint32_t item_drop(uint32_t pc) {
    BEGIN;
    uint32_t v = random_drop(rd16(A(0) + 0x8C), rd16(A(0) + 0x8) << 16 | rd16(A(0) + 0xC));
    setw(&D(0), v); logicw(v);
    return pc + 4;
}
/* move.w (a0)+,d1 */
static uint32_t item_place(uint32_t pc) {
    BEGIN;
    uint32_t v = random_drop(rd16(A(0)), A(0));
    A(0) += 2; setw(&D(1), v); logicw(v);
    return pc + 2;
}
/* move.l $72(a6),d0 or move.l $76(a6),d0 */
static uint32_t player_speed(uint32_t pc) {
    BEGIN;
    D(0) = player_move(A(6), rd32(A(6) + rom16(pc + 2)));
    logicl(D(0));
    return pc + 4;
}

RecompBlock patched_fn(uint32_t pc) {
    const GamePatches *p = &game->patches;
    for (int k = 0; k < 10; k++) if (pc == p->sprite_cull[k]) return sprite_cull;
    for (int k = 0; k < 4; k++) if (pc == p->hit_damage[k]) return hit;
    for (int k = 0; k < 4; k++) if (pc == p->player_speed[k]) return player_speed;
    if (pc == p->cam_min_test) return cam_min_test;
    if (pc == p->cam_min_set) return cam_min_set;
    if (pc == p->cam_max_load) return cam_max_load;
    if (pc == p->player_damage) return player_damage;
    if (pc == p->item_drop) return item_drop;
    if (pc == p->item_place) return item_place;
    return NULL;
}
