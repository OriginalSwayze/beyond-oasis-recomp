/* 68000 memory map: cartridge ROM/SRAM, work RAM, Z80 area, I/O and VDP. */
#include "genesis.h"
#include "game.h"
#include "romfile.h"
#include <stdio.h>
#include <string.h>

Bus bus;
const GameVersion *game;

const GameVersion *game_version_by_id(const char *id) {
    for (int i = 0; i < GAME_VERSION_COUNT; i++)
        if (game_versions[i] && !strcmp(game_versions[i]->id, id)) return game_versions[i];
    return NULL;
}

void game_file_name(char *out, size_t n, const char *name) {
    if (!game || !strcmp(game->id, "us")) { snprintf(out, n, "%s", name); return; }
    const char *dot = strrchr(name, '.');
    int stem = dot ? (int)(dot - name) : (int)strlen(name);
    snprintf(out, n, "%.*s-%s%s", stem, name, game->id, dot ? dot : "");
}

/* Reads a ROM file into buf and finds which of this build's versions it is; NULL with
 * *why set if it is none of them. */
static const GameVersion *read_rom(const char *path, uint8_t *buf, const char **why) {
    char hex[41];
    if (!rom_file_read(path, buf, hex, why)) return NULL;
    for (int i = 0; i < GAME_VERSION_COUNT; i++)
        if (game_versions[i] && !strcmp(hex, game_versions[i]->sha1)) return game_versions[i];
    static char msg[256];
    snprintf(msg, sizeof msg, "SHA-1 %s is not a version of the game", hex);
    *why = msg;
    return NULL;
}

static uint8_t rom_buf[ROM_SIZE];

/* Loads a ROM of one of the versions this build has and makes it `game`. A file that is
 * not one leaves the loaded ROM and `game` as they were. */
const char *bus_load_rom(const char *path) {
    const char *why = NULL;
    const GameVersion *v = read_rom(path, rom_buf, &why);
    if (!v) return why;
    memcpy(bus.rom, rom_buf, ROM_SIZE);
    game = v;
    return NULL;
}

/* The version a ROM file is (of the ones this build has), or NULL; nothing is loaded. */
const GameVersion *bus_rom_version(const char *path) {
    const char *why;
    return read_rom(path, rom_buf, &why);
}

/* ---- Reads ------------------------------------------------------------------ */
static bool in_sram(uint32_t a) { return bus.sram_mapped && a >= 0x200000 && a < 0x200000 + SRAM_SIZE * 2; }

uint8_t bus_read8(uint32_t a) {
    a &= 0xFFFFFF;
    if (a < 0x400000) {
        if (in_sram(a)) return (a & 1) ? bus.sram[(a - 0x200000) >> 1] : 0xFF;
        return a < ROM_SIZE ? bus.rom[a] : 0xFF;
    }
    if (a >= 0xE00000) return bus.ram[a & 0xFFFF];
    if (a >= 0xC00000 && a < 0xC00020) return vdp_read8(a);
    if (a >= 0xA00000 && a < 0xA10000) {
        if (a < 0xA04000) return bus.zram[a & 0x1FFF];
        if (a < 0xA06000) return ym_read();
        return 0xFF;
    }
    if (a >= 0xA10000 && a < 0xA10020) return io_read8(a);
    if (a == 0xA11100 || a == 0xA11101) {
        /* Bit 0 of the high byte reads 0 once the 68000 owns the Z80 bus. */
        uint8_t granted = bus.z80_busreq && !bus.z80_reset;
        return (a & 1) ? 0x00 : (granted ? 0x00 : 0x01);
    }
    return 0xFF;
}

uint16_t bus_read16(uint32_t a) {
    a &= 0xFFFFFE;
    if (a < ROM_SIZE && !in_sram(a)) return (uint16_t)(bus.rom[a] << 8 | bus.rom[a + 1]);
    if (a >= 0xE00000) return (uint16_t)(bus.ram[a & 0xFFFF] << 8 | bus.ram[(a & 0xFFFF) + 1]);
    if (a >= 0xC00000 && a < 0xC00020) return vdp_read16(a);
    if (a >= 0xA00000 && a < 0xA10000) {
        uint8_t v = bus_read8(a);
        return (uint16_t)(v << 8 | v); /* Z80 space is 8-bit: byte appears on both halves */
    }
    return (uint16_t)(bus_read8(a) << 8 | bus_read8(a + 1));
}

/* ---- Writes ----------------------------------------------------------------- */
void bus_write8(uint32_t a, uint8_t v) {
    a &= 0xFFFFFF;
    if (a >= 0xE00000) { bus.ram[a & 0xFFFF] = v; return; }
    if (in_sram(a)) {
        if (a & 1) { bus.sram[(a - 0x200000) >> 1] = v; bus.sram_dirty = true; }
        return;
    }
    if (a >= 0xC00000 && a < 0xC00020) { vdp_write8(a, v); return; }
    if (a >= 0xA00000 && a < 0xA10000) {
        if (a < 0xA04000) bus.zram[a & 0x1FFF] = v;
        else if (a < 0xA06000) ym_write(a & 3, v);
        else if (a == 0xA07F11) psg_write(v);
        return;
    }
    if (a >= 0xA10000 && a < 0xA10020) { io_write8(a, v); return; }
    if (a == 0xA11100) { bus.z80_busreq = v & 1; return; }
    if (a == 0xA11200) { bus.z80_reset = !(v & 1); return; }
    if (a == 0xA130F1) { bus.sram_mapped = v & 1; return; }
}

void bus_write16(uint32_t a, uint16_t v) {
    a &= 0xFFFFFE;
    if (a >= 0xE00000) {
        bus.ram[a & 0xFFFF] = (uint8_t)(v >> 8);
        bus.ram[(a & 0xFFFF) + 1] = (uint8_t)v;
        return;
    }
    if (a >= 0xC00000 && a < 0xC00020) { vdp_write16(a, v); return; }
    if (a == 0xA11100 || a == 0xA11200) { bus_write8(a, (uint8_t)(v >> 8)); return; }
    if (a >= 0xA00000 && a < 0xA10000) { bus_write8(a, (uint8_t)(v >> 8)); return; }
    bus_write8(a, (uint8_t)(v >> 8));
    bus_write8(a + 1, (uint8_t)v);
}

/* ---- Musashi memory callbacks ---------------------------------------------- */
unsigned int m68k_read_memory_8(unsigned int a)  { return bus_read8(a); }
unsigned int m68k_read_memory_16(unsigned int a) { return bus_read16(a); }
unsigned int m68k_read_memory_32(unsigned int a) { return (unsigned)bus_read16(a) << 16 | bus_read16(a + 2); }
void m68k_write_memory_8(unsigned int a, unsigned int v)  { bus_write8(a, (uint8_t)v); }
void m68k_write_memory_16(unsigned int a, unsigned int v) { bus_write16(a, (uint16_t)v); }
void m68k_write_memory_32(unsigned int a, unsigned int v) {
    bus_write16(a, (uint16_t)(v >> 16));
    bus_write16(a + 2, (uint16_t)v);
}
unsigned int m68k_read_disassembler_8(unsigned int a)  { return bus_read8(a); }
unsigned int m68k_read_disassembler_16(unsigned int a) { return bus_read16(a); }
unsigned int m68k_read_disassembler_32(unsigned int a) { return m68k_read_memory_32(a); }
