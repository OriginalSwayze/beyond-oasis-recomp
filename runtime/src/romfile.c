/* ROM files: reading one, also from inside a .zip, and finding them in a folder. */
#include "romfile.h"
#include "png.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

/* ---- SHA-1, only used to verify the user's ROM ---------------------------- */
static uint32_t rol32(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

static void sha1_hex(const uint8_t *data, size_t len, char out[41]) {
    uint32_t h[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    uint64_t bits = (uint64_t)len * 8;
    size_t total = ((len + 9 + 63) / 64) * 64;
    for (size_t off = 0; off < total; off += 64) {
        uint8_t blk[64];
        for (int i = 0; i < 64; i++) {
            size_t p = off + i;
            if (p < len) blk[i] = data[p];
            else if (p == len) blk[i] = 0x80;
            else if (p >= total - 8) blk[i] = (uint8_t)(bits >> (8 * (total - 1 - p)));
            else blk[i] = 0;
        }
        uint32_t w[80];
        for (int i = 0; i < 16; i++)
            w[i] = (uint32_t)blk[i * 4] << 24 | blk[i * 4 + 1] << 16 | blk[i * 4 + 2] << 8 | blk[i * 4 + 3];
        for (int i = 16; i < 80; i++) w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20)      { f = (b & c) | (~b & d);           k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d;                    k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d);  k = 0x8F1BBCDC; }
            else             { f = b ^ c ^ d;                    k = 0xCA62C1D6; }
            uint32_t t = rol32(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol32(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    for (int i = 0; i < 5; i++) sprintf(out + i * 8, "%08x", h[i]);
}

/* ---- Zip files --------------------------------------------------------------------- */
#define ZIP_MAX (16 << 20)              /* a ROM's zip is under its 3 MB; a few may share one */

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }

static long file_size(FILE *f) {
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    return n;
}

/* The whole zip in memory, or NULL. */
static uint8_t *zip_load(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    long n = file_size(f);
    uint8_t *z = n >= 22 && n <= ZIP_MAX ? malloc((size_t)n) : NULL;
    if (z && fread(z, 1, (size_t)n, f) != (size_t)n) { free(z); z = NULL; }
    fclose(f);
    *size = (size_t)n;
    return z;
}

/* The first entry of the cartridge's size, from the zip's directory at its end: unpacked into
 * buf unless that is NULL. */
static bool zip_rom(const uint8_t *z, size_t size, uint8_t *buf) {
    size_t end = size - 22;             /* the end record, before a comment of up to 64 KB */
    while (le32(z + end) != 0x06054B50) if (!end-- || size - end > 22 + 65535) return false;
    uint32_t count = le16(z + end + 10);
    size_t at = le32(z + end + 16);
    while (count--) {
        if (at > size || size - at < 46 || le32(z + at) != 0x02014B50) return false;
        uint32_t method = le16(z + at + 10), packed = le32(z + at + 20), full = le32(z + at + 24);
        size_t local = le32(z + at + 42);
        if (full == ROM_FILE_SIZE && (method == 0 || method == 8) && !(le16(z + at + 8) & 1)) {
            if (!buf) return true;
            if (local > size || size - local < 30 || le32(z + local) != 0x04034B50) return false;
            size_t data = local + 30 + le16(z + local + 26) + le16(z + local + 28);
            if (data > size || packed > size - data) return false;
            if (method == 8) return inflate_raw(z + data, packed, buf, ROM_FILE_SIZE);
            if (packed != ROM_FILE_SIZE) return false;
            memcpy(buf, z + data, ROM_FILE_SIZE);
            return true;
        }
        at += 46 + le16(z + at + 28) + le16(z + at + 30) + le16(z + at + 32);
    }
    return false;
}

static bool has_ext(const char *path, const char *ext) {
    size_t n = strlen(path), k = strlen(ext);
    return n > k && !strcasecmp(path + n - k, ext);
}

bool rom_file_read(const char *path, uint8_t *buf, char sha1[41], const char **why) {
    static char msg[ROM_PATH_MAX + 32];
    if (has_ext(path, ".zip")) {
        size_t n;
        uint8_t *z = zip_load(path, &n);
        bool ok = z && zip_rom(z, n, buf);
        free(z);
        if (!ok) { *why = "no Beyond Oasis or Story of Thor ROM in that .zip"; return false; }
    } else {
        FILE *f = fopen(path, "rb");
        if (!f) { snprintf(msg, sizeof msg, "cannot open %s", path); *why = msg; return false; }
        bool ok = file_size(f) == ROM_FILE_SIZE && fread(buf, 1, ROM_FILE_SIZE, f) == ROM_FILE_SIZE;
        fclose(f);
        if (!ok) { *why = "wrong file size: this is not Beyond Oasis or The Story of Thor"; return false; }
    }
    sha1_hex(buf, ROM_FILE_SIZE, sha1);
    return true;
}

int rom_files_in(const char *dir, char (*out)[ROM_PATH_MAX], int max) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    int n = 0;
    for (struct dirent *e; n < max && (e = readdir(d));) {
        bool zip = has_ext(e->d_name, ".zip");
        if (!zip && !has_ext(e->d_name, ".md") && !has_ext(e->d_name, ".bin") && !has_ext(e->d_name, ".gen")) continue;
        size_t len = strlen(dir);
        const char *sep = len && (dir[len - 1] == '/' || dir[len - 1] == '\\') ? "" : "/";
        if (snprintf(out[n], ROM_PATH_MAX, "%s%s%s", dir, sep, e->d_name) >= ROM_PATH_MAX) continue;
        bool ok = false;
        if (zip) {
            size_t size;
            uint8_t *z = zip_load(out[n], &size);
            ok = z && zip_rom(z, size, NULL);
            free(z);
        } else {
            FILE *f = fopen(out[n], "rb");
            if (f) { ok = file_size(f) == ROM_FILE_SIZE; fclose(f); }
        }
        n += ok;
    }
    closedir(d);
    return n;
}
