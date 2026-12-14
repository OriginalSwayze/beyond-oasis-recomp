/* Beyond Oasis Recomp Setup: the installer.
 *
 * One page in the launcher's look: the player's own ROM (looked for next to Setup and in
 * Downloads, checked by its SHA-1), how to play, and the folder. Then the install, and done.
 *   Play from the ROM: the ready-made BeyondOasis.exe, which has no game code in it, is copied
 *     into <folder>; nothing is downloaded.
 *   Build the game first: the source is unpacked into <folder>\source and tools\install.ps1
 *     runs there, hidden, showing its progress lines ("@@ <percent> <what>", "@@error <why>").
 * Both travel inside Setup.exe, a zip appended to the program with an 8-byte length and the tag
 * BOAPAYLD after it (the release workflow appends it): the source, with the ready-made game in
 * its play folder. The ROMs are copied into <folder>\rom, where the game finds them, so it
 * keeps working if the originals move.
 *
 * Setup.exe copies itself into the folder and registers the game under HKCU\...\Uninstall:
 * Modify runs it again (to rebuild, e.g. after an update), Uninstall runs it with
 * --uninstall. Run without a payload, --source DIR uses that folder in place (for testing). --shot PAGE F.png renders a page to a PNG; --install-test installs
 * into --folder (with --build, builds first) without a window, shortcuts or registry entry,
 * printing the progress. */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <commdlg.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "png.h"
#include "romfile.h"
#include "ui.h"

#define APP_NAME   "Beyond Oasis"
#define GAME_EXE   "BeyondOasis.exe"
#define UNINST_KEY "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\BeyondOasisRecomp"
#define VERSION    "1.9"
#define ROM_NAME   "Beyond Oasis (USA)"

/* ---- The ROMs --------------------------------------------------------------------------- *
 * Each version of the cartridge is a language (config/versions.json); any of them builds. */
#define VERSIONS 6
static const struct { const char *name, *language, *sha1; } versions[VERSIONS] = {
    { "Beyond Oasis (USA)", "English", "2944910c07c02eace98c17d78d07bef7859d386a" },
    { "Story of Thor, The (Europe)", "English (Europe)", "178ef742dad227d4128fa81dddb116bad0cabe1d" },
    { "Legende de Thor, La (France)", "Fran\xC3\xA7" "ais", "677e1fbf2f6f90dd5a016f3bd5f305547249205a" },
    { "Story of Thor, The (Germany)", "Deutsch", "a82ffb7c4bf4b0f89f42a9cdc6600bc5bac1c854" },
    { "Story of Thor, The (Spain)", "Espa\xC3\xB1" "ol", "0fcc02355176e1c96043f4d827a3ff88d2d272df" },
    { "Story of Thor, The - Hikari o Tsugumono (Japan)", "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E", "54296f5cf1917c568bb29b0086641c282b8884bd" },
};
static char picked[VERSIONS][MAX_PATH]; /* each version's ROM file to install (or a .zip with it) */
static const char *found_in;            /* where the ROM was found by itself, or NULL */
static char problem[200];               /* why the last pick was not taken */

static int picked_count(void) {
    int n = 0;
    for (int v = 0; v < VERSIONS; v++) n += picked[v][0] != 0;
    return n;
}
static bool installed;                  /* the game is already in the folder */

/* Runs a command line hidden and waits; its exit code, or -1. */
static int run_hidden(const char *cmd, const char *dir) {
    STARTUPINFOA si = { .cb = sizeof si, .dwFlags = STARTF_USESHOWWINDOW, .wShowWindow = SW_HIDE };
    PROCESS_INFORMATION pi;
    char line[4096];
    snprintf(line, sizeof line, "%s", cmd);
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, dir, &si, &pi)) return -1;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return (int)code;
}

static const char *tar_exe(void) {
    static char p[MAX_PATH];
    GetSystemDirectoryA(p, MAX_PATH);
    strcat(p, "\\tar.exe");             /* Windows' own: Git's reads C:\ as a host */
    return p;
}

/* A ROM picked, dropped or found: checked, and kept if it is a version of the game. */
static bool take_rom(const char *path) {
    static uint8_t rom[ROM_FILE_SIZE];
    char sum[41];
    const char *why;
    int v = 0;
    if (!rom_file_read(path, rom, sum, &why)) v = VERSIONS;
    while (v < VERSIONS && strcmp(sum, versions[v].sha1)) v++;
    if (v == VERSIONS) {
        snprintf(problem, sizeof problem, "That file is not Beyond Oasis or The Story of Thor. It must be an unchanged copy of the cartridge.");
        return false;
    }
    snprintf(picked[v], MAX_PATH, "%s", path);
    problem[0] = 0;
    return true;
}

/* Looks for ROMs in a folder, without a word about files that are something else. */
static void look_in(const char *dir, const char *name) {
    static char files[32][ROM_PATH_MAX];
    int n = rom_files_in(dir, files, 32);
    for (int k = 0; k < n; k++) if (take_rom(files[k]) && !found_in) found_in = name;
    problem[0] = 0;
}

/* ---- Pages ---------------------------------------------------------------------------- */
enum { PAGE_START, PAGE_INSTALL, PAGE_DONE, PAGE_FAILED, PAGE_UNINSTALL, PAGE_REMOVED };
static int page;
static char folder[MAX_PATH], source_dir[MAX_PATH];
static bool desktop_icon = true, keep_saves = true, reinstall;
static bool build_first;                /* how to play: build the game first, or from the ROM */
static int focus;                       /* the focused control on the page */
static char exe_path[MAX_PATH];

/* The install's progress, from the installer thread. */
static SDL_mutex *lock;
static struct { int percent; char what[200]; char log[6][200]; int nlog; bool done, failed; char error[300]; } prog;
static HANDLE child;

/* The launcher's look: dark brushed metal, gold lettering, an ember accent. */
#define C_GOLD    rgb_hex(0xD9B567)
#define C_GOLD_HI rgb_hex(0xFBEBB8)
#define C_GOLD_LO rgb_hex(0xC08A2C)
#define C_EMBER   rgb_hex(0xC8642C)
#define C_TEXT    rgb_hex(0xE6E9EF)
#define C_DIM     rgb_hex(0x8C93A3)
#define HEAD      "Palatino Linotype"
#define BODY      "Segoe UI"

typedef struct { float x, y, w, h; int id; } Button;
static Button buttons[16];
static int nbuttons;
static float mouse_x, mouse_y;

static bool hovering(const Button *b) { return mouse_x >= b->x && mouse_x < b->x + b->w && mouse_y >= b->y && mouse_y < b->y + b->h; }

static void title_text(const char *s, float px, float tr, float x, float y) {
    ui_draw_text(s, HEAD, px, 700, tr, x + 2, y + 3, rgb(0, 0, 0), rgb(0, 0, 0), .6f);
    ui_draw_text(s, HEAD, px, 700, tr, x, y, C_GOLD_HI, C_GOLD_LO, 1);
}

static float wrap(const char *s, float x, float y, float w, float px, Rgb c, float a) {
    char line[400] = "", word[200];
    const char *p = s;
    while (*p) {
        int n = 0;
        while (*p == ' ') p++;
        while (*p && *p != ' ' && *p != '\n' && n < 199) word[n++] = *p++;
        word[n] = 0;
        char trial[600];
        snprintf(trial, sizeof trial, "%s%s%s", line, line[0] ? " " : "", word);
        if (ui_text_width(trial, BODY, px, 400, 0) > w && line[0]) {
            ui_draw_text(line, BODY, px, 400, 0, x, y, c, c, a);
            y += px * 1.45f;
            snprintf(line, sizeof line, "%s", word);
        } else snprintf(line, sizeof line, "%s", trial);
        if (*p == '\n') { ui_draw_text(line, BODY, px, 400, 0, x, y, c, c, a); y += px * 1.45f; line[0] = 0; p++; }
    }
    if (line[0]) { ui_draw_text(line, BODY, px, 400, 0, x, y, c, c, a); y += px * 1.45f; }
    return y;
}

/* A button; `kind` 0 plain, 1 primary (gold), 2 disabled. */
static void button(float x, float y, float w, float h, const char *label, int kind, int id) {
    Button *b = &buttons[nbuttons < 16 ? nbuttons++ : 15];
    *b = (Button){ x, y, w, h, id };
    bool hot = kind != 2 && (hovering(b) || focus == id);
    Rgb top = kind == 1 ? rgb_hex(0xF3DDA4) : kind == 2 ? rgb_hex(0x15181F) : rgb_hex(0x232836);
    Rgb bottom = kind == 1 ? rgb_hex(0xB8862E) : kind == 2 ? rgb_hex(0x111319) : rgb_hex(0x161A24);
    if (hot) { top = add(top, rgb(1, 1, 1), .08f); bottom = add(bottom, rgb(1, 1, 1), .08f); }
    ui_panel(x, y, w, h, 10, top, bottom, 1, hot ? C_GOLD_HI : kind == 1 ? C_GOLD : rgb_hex(0x3A4252), 1);
    float tw = ui_text_width(label, HEAD, 20, 700, 5);
    Rgb tc = kind == 1 ? rgb_hex(0x2A1C08) : kind == 2 ? rgb_hex(0x4A505E) : C_TEXT;
    ui_draw_text(label, HEAD, 20, 700, 5, x + w / 2 - tw / 2, y + h / 2 - 14, tc, tc, 1);
}

static void checkbox(float x, float y, const char *label, bool on, int id) {
    Button *b = &buttons[nbuttons < 16 ? nbuttons++ : 15];
    *b = (Button){ x, y, 30 + ui_text_width(label, BODY, 17, 400, 0) + 10, 26, id };
    bool hot = hovering(b) || focus == id;
    ui_panel(x, y + 2, 22, 22, 5, rgb_hex(0x232836), rgb_hex(0x161A24), 1, hot ? C_GOLD_HI : rgb_hex(0x5A6272), 1);
    if (on) ui_fill_rect(x + 6, y + 8, 10, 10, C_GOLD, 1);
    ui_draw_text(label, BODY, 17, 400, 0, x + 32, y + 2, C_TEXT, C_TEXT, 1);
}

enum { B_NEXT = 1, B_BACK, B_CANCEL, B_BROWSE_DIR, B_ROM, B_DESKTOP, B_LAUNCH, B_KEEP, B_FINISH, B_REMOVE, B_PLAY, B_BUILD, B_OPEN };

/* One of the two ways to play: a card to click, gold when chosen. */
static void choice(float x, float y, float w, float h, const char *title, const char *text, const char *note, bool on, int id) {
    Button *b = &buttons[nbuttons < 16 ? nbuttons++ : 15];
    *b = (Button){ x, y, w, h, id };
    bool hot = hovering(b) || focus == id;
    ui_panel(x, y, w, h, 14, rgb_hex(on ? 0x2A2A2C : 0x1C2130), rgb_hex(0x12151D), 1, hot ? C_GOLD_HI : on ? C_GOLD : rgb_hex(0x3A4252), 1);
    if (on) ui_panel(x + 2, y + 2, w - 4, h - 4, 12, rgb_hex(0x2A2A2C), rgb_hex(0x12151D), 1, C_GOLD, 1);
    ui_panel(x + 22, y + 22, 22, 22, 11, rgb_hex(0x0B0D12), rgb_hex(0x0B0D12), 1, on ? C_GOLD_HI : rgb_hex(0x6D7585), 1);
    if (on) ui_panel(x + 28, y + 28, 10, 10, 5, C_GOLD_HI, C_GOLD, 1, C_GOLD, 1);
    title_text(title, 22, 2, x + 58, y + 17);
    float ty = wrap(text, x + 58, y + 56, w - 80, 17, C_TEXT, 1);
    ui_draw_text(note, BODY, 16, on ? 700 : 400, 0, x + 58, ty + 6, on ? C_GOLD_HI : C_DIM, on ? C_GOLD_HI : C_DIM, 1);
}

static void draw_frame(float t) {
    for (int y = 0; y < ui_h; y++) {
        uint32_t v = pack(mix(rgb_hex(0x10131B), rgb_hex(0x06070A), (float)y / ui_h));
        for (int x = 0; x < ui_w; x++) ui_px[y * ui_w + x] = v;
    }
    /* A few slow embers drifting up behind the panel. */
    for (int k = 0; k < 24; k++) {
        float sx = fmodf(k * 211.7f + sinf(t * .3f + k) * 30, 1280), sy = 720 - fmodf(t * (12 + k % 5 * 6) + k * 97.3f, 760);
        ui_fill_rect(sx, sy, 2, 2, C_EMBER, .35f + .25f * sinf(t * 2 + k));
    }
    ui_panel(60, 40, 1160, 640, 18, rgb_hex(0x171B26), rgb_hex(0x0B0D12), 1, C_GOLD, .45f);
    title_text("BEYOND OASIS", 44, 8, 100, 62);
    float tw = ui_text_width("BEYOND OASIS", HEAD, 44, 700, 8);
    ui_draw_text("SETUP", HEAD, 18, 700, 6, 122 + tw, 86, C_TEXT, C_DIM, 1);
    ui_fill_rect(102, 124, 160, 2, C_GOLD, .9f);
}

static void draw_page(float t) {
    nbuttons = 0;
    draw_frame(t);
    float x = 102, y = 160, w = 1076;
    switch (page) {
    case PAGE_START: {
        int n = picked_count();
        y = 152;
        ui_panel(x, y, w, 116, 14, rgb_hex(0x1C2130), rgb_hex(0x12151D), 1, n ? C_GOLD : rgb_hex(0x3A4252), n ? .9f : 1);
        title_text("Your game", 22, 2, x + 24, y + 12);
        char line[400] = "", under[400];
        for (int v = 0; v < VERSIONS; v++)
            if (picked[v][0]) snprintf(line + strlen(line), sizeof line - strlen(line), "%s%s", line[0] ? ", " : "\xE2\x9C\x93  ", n == 1 ? versions[v].name : versions[v].language);
        if (!n) snprintf(line, sizeof line, "Choose your Beyond Oasis or Story of Thor ROM");
        if (n && found_in) snprintf(under, sizeof under, "Found %s. You can add other languages, or drop files on this window.", found_in);
        else if (n) snprintf(under, sizeof under, "You can add other countries' versions to play in their language.");
        else snprintf(under, sizeof under, "A .md, .bin, .gen or .zip file, from any country. You can also drop it on this window.");
        ui_draw_text(line, BODY, 18, 400, 0, x + 24, y + 48, n ? rgb_hex(0x9FDCA6) : C_TEXT, n ? rgb_hex(0x9FDCA6) : C_TEXT, 1);
        ui_draw_text(problem[0] ? problem : under, BODY, 16, 400, 0, x + 24, y + 78, problem[0] ? rgb_hex(0xF09A86) : C_DIM, problem[0] ? rgb_hex(0xF09A86) : C_DIM, 1);
        button(x + w - 184, y + 14, 160, 44, n ? "ADD" : "CHOOSE", n ? 0 : 1, B_ROM);

        ui_draw_text("How do you want to play?", BODY, 18, 400, 0, x, y + 136, C_TEXT, C_TEXT, 1);
        choice(x, y + 168, 530, 150, "Play from the ROM", "Ready in seconds. Nothing to download.", "Recommended", !build_first, B_PLAY);
        choice(x + 546, y + 168, 530, 150, "Build the game first", "Turns your ROM into a PC program. It plays the same.",
               "A few minutes, 260 MB to download, 700 MB on disk", build_first, B_BUILD);

        ui_draw_text(reinstall ? "Updates" : "Installs to", BODY, 16, 400, 0, x, y + 345, C_DIM, C_DIM, 1);
        float fx = x + ui_text_width(reinstall ? "Updates" : "Installs to", BODY, 16, 400, 0) + 10;
        char dir[MAX_PATH + 8];
        snprintf(dir, sizeof dir, "%s", folder);
        while (strlen(dir) > 8 && ui_text_width(dir, BODY, 16, 400, 0) > 640) {     /* a long one: its end matters most */
            size_t len = strlen(dir);
            memmove(dir + 3, dir + 4 + (dir[0] == '.' ? 0 : 3), len - 3 - (dir[0] == '.' ? 0 : 3));
            memcpy(dir, "...", 3);
        }
        ui_draw_text(dir, BODY, 16, 400, 0, fx, y + 345, C_TEXT, C_TEXT, 1);
        button(x + w - 160, y + 334, 160, 40, "CHANGE", 0, B_BROWSE_DIR);
        if (reinstall) ui_draw_text("Your settings, saves and save states are kept.", BODY, 16, 400, 0, x, 614, C_DIM, C_DIM, 1);
        else ui_draw_text("No administrator rights needed.", BODY, 16, 400, 0, x, 614, C_DIM, C_DIM, 1);
        button(960, 596, 218, 56, reinstall ? "UPDATE" : "INSTALL", n ? 1 : 2, B_NEXT);
        break;
    }
    case PAGE_INSTALL: case PAGE_DONE: case PAGE_FAILED: {
        SDL_LockMutex(lock);
        bool done = page == PAGE_DONE, failed = page == PAGE_FAILED;
        title_text(done ? "READY TO PLAY" : failed ? "THE INSTALL STOPPED" : "INSTALLING", 32, 5, x, y);
        if (!done) {
            float bar = prog.percent / 100.f;
            ui_panel(x, y + 70, w, 30, 10, rgb_hex(0x0B0D12), rgb_hex(0x0B0D12), 1, rgb_hex(0x3A4252), 1);
            if (bar > 0) ui_panel(x + 3, y + 73, (w - 6) * bar, 24, 8, failed ? rgb_hex(0x7A2A20) : C_GOLD_HI,
                                  failed ? rgb_hex(0x5A1A10) : C_GOLD_LO, 1, C_GOLD_LO, 0);
            if (!failed) {                 /* a sheen running along the bar while it works */
                float sx = x + 3 + fmodf(t * 260, (w - 6) * bar + 1);
                ui_fill_rect(sx, y + 73, 40, 24, rgb(1, 1, .9f), .22f);
            }
            char pct[16];
            snprintf(pct, sizeof pct, "%d%%", prog.percent);
            ui_draw_text(pct, HEAD, 20, 700, 2, x + w - 60, y + 112, C_GOLD_HI, C_GOLD, 1);
            ui_draw_text(failed ? prog.error : prog.what, BODY, 19, 400, 0, x, y + 112, failed ? rgb_hex(0xF09A86) : C_TEXT,
                         failed ? rgb_hex(0xF09A86) : C_TEXT, 1);
            for (int k = 0; k < prog.nlog; k++)
                ui_draw_text(prog.log[k], "Consolas", 14, 400, 0, x, y + 170 + k * 22, rgb_hex(0x5E6574), rgb_hex(0x5E6574), 1);
            if (failed) {
                button(1010, 596, 170, 52, "CLOSE", 1, B_CANCEL);
                button(820, 596, 170, 52, "BACK", 0, B_BACK);
            } else button(1010, 596, 170, 52, "CANCEL", 0, B_CANCEL);
        } else {
            y = wrap("Beyond Oasis is in your Start menu.", x, y + 62, w, 19, C_TEXT, 1);
            checkbox(x, y + 24, "Put a shortcut on the desktop", desktop_icon, B_DESKTOP);
            y = wrap("Using a game launcher such as Quiver, LaunchBox or Steam? Point it at BeyondOasis.exe in the game's folder.",
                     x, y + 84, w, 17, C_DIM, 1);
            button(930, 596, 248, 56, "PLAY NOW", 1, B_FINISH);
            button(670, 596, 244, 56, "OPEN FOLDER", 0, B_OPEN);
        }
        SDL_UnlockMutex(lock);
        break;
    }
    case PAGE_UNINSTALL:
        title_text("REMOVE BEYOND OASIS", 32, 5, x, y);
        y = wrap("This removes Beyond Oasis from this PC: the game and its shortcuts. Your ROM file elsewhere is not touched.", x, y + 62, w, 19, C_TEXT, 1);
        ui_draw_text(folder, BODY, 17, 400, 0, x, y + 10, C_DIM, C_DIM, 1);
        checkbox(x, y + 54, "Keep my settings, saves and save states (in the install folder)", keep_saves, B_KEEP);
        button(1010, 596, 170, 52, "REMOVE", 1, B_REMOVE);
        button(820, 596, 170, 52, "CANCEL", 0, B_CANCEL);
        break;
    case PAGE_REMOVED:
        title_text("REMOVED", 32, 5, x, y);
        wrap(keep_saves ? "Beyond Oasis is removed. Your settings and saves are still in the install folder; run Setup again to pick up where you left off."
                        : "Beyond Oasis is removed.", x, y + 62, w, 19, C_TEXT, 1);
        button(1010, 596, 170, 52, "CLOSE", 1, B_CANCEL);
        break;
    }
}

/* ---- Windows' pickers ------------------------------------------------------------------ */
static void browse_folder(void) {
    BROWSEINFOA bi = { 0 };
    bi.lpszTitle = "Where to install Beyond Oasis";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST id = SHBrowseForFolderA(&bi);
    if (!id) return;
    char p[MAX_PATH];
    if (SHGetPathFromIDListA(id, p)) {
        size_t n = strlen(p);
        /* A folder of its own inside the one picked, unless it already is one. */
        if (n < strlen(APP_NAME) || _stricmp(p + n - strlen(APP_NAME), APP_NAME))
            snprintf(folder, sizeof folder, "%s%s%s", p, p[n - 1] == '\\' ? "" : "\\", APP_NAME);
        else snprintf(folder, sizeof folder, "%s", p);
    }
    CoTaskMemFree(id);
}

static void browse_rom(void) {
    found_in = NULL;
    static char files[16 * MAX_PATH];
    files[0] = 0;
    OPENFILENAMEA of = { .lStructSize = sizeof of };
    of.lpstrFilter = "Genesis ROMs (*.md;*.bin;*.gen;*.zip)\0*.md;*.bin;*.gen;*.zip\0All files (*.*)\0*.*\0";
    of.lpstrFile = files;
    of.nMaxFile = sizeof files;
    of.lpstrTitle = "Your Beyond Oasis / Story of Thor ROMs";
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_ALLOWMULTISELECT | OFN_EXPLORER;
    if (!GetOpenFileNameA(&of)) return;
    /* One file: its path. Several: the folder, then each name, each ending in a 0. */
    const char *name = files + strlen(files) + 1;
    if (!*name) { take_rom(files); return; }
    for (; *name; name += strlen(name) + 1) {
        char p[MAX_PATH];
        snprintf(p, sizeof p, "%s\\%s", files, name);
        take_rom(p);
    }
}

/* ---- The install ----------------------------------------------------------------------- */
static bool print_progress;

static void progress_line(const char *s) {
    if (print_progress) { printf("%s\n", s); fflush(stdout); }
    SDL_LockMutex(lock);
    if (!strncmp(s, "@@error ", 8)) { prog.failed = true; snprintf(prog.error, sizeof prog.error, "%s", s + 8); }
    else if (!strncmp(s, "@@ ", 3)) {
        char *end;
        long p = strtol(s + 3, &end, 10);
        prog.percent = p < 0 ? 0 : p > 100 ? 100 : (int)p;
        snprintf(prog.what, sizeof prog.what, "%s", *end == ' ' ? end + 1 : end);
    } else if (s[0]) {
        if (prog.nlog == 6) { memmove(prog.log, prog.log + 1, sizeof prog.log[0] * 5); prog.nlog = 5; }
        snprintf(prog.log[prog.nlog++], sizeof prog.log[0], "%.150s", s);
    }
    SDL_UnlockMutex(lock);
}

static bool same_file(const char *a, const char *b) {
    char fa[MAX_PATH], fb[MAX_PATH];
    return GetFullPathNameA(a, MAX_PATH, fa, NULL) && GetFullPathNameA(b, MAX_PATH, fb, NULL) && !_stricmp(fa, fb);
}

/* Copies each ROM picked into <folder>\rom under its version's name; out gets their paths,
 * separated by | for install.ps1. */
static bool copy_roms(char *out, size_t n) {
    char dir[MAX_PATH];
    snprintf(dir, sizeof dir, "%s\\rom", folder);
    CreateDirectoryA(dir, NULL);
    out[0] = 0;
    for (int v = 0; v < VERSIONS; v++) {
        if (!picked[v][0]) continue;
        char to[MAX_PATH];
        snprintf(to, sizeof to, "%s\\%s.md", dir, versions[v].name);
        if (!same_file(to, picked[v])) {    /* out of its .zip, if it is in one */
            static uint8_t data[ROM_FILE_SIZE];
            char sum[41];
            const char *why;
            if (!rom_file_read(picked[v], data, sum, &why) || strcmp(sum, versions[v].sha1)) return false;
            FILE *f = fopen(to, "wb");
            bool ok = f && fwrite(data, 1, sizeof data, f) == sizeof data;
            if (f) ok &= !fclose(f);
            if (!ok) return false;
        }
        snprintf(out + strlen(out), n - strlen(out), "%s%s", out[0] ? "|" : "", to);
    }
    return out[0] != 0;
}

/* Copies the zip appended to this program to a file. */
static bool save_payload(const char *zip) {
    FILE *self = fopen(exe_path, "rb");
    char tag[9] = "";
    uint64_t size = 0;
    bool ok = self && !_fseeki64(self, -16, SEEK_END) && fread(&size, 8, 1, self) == 1 && fread(tag, 1, 8, self) == 8 &&
              !memcmp(tag, "BOAPAYLD", 8) && size > 0;
    FILE *out = ok ? fopen(zip, "wb") : NULL;
    if (out && !_fseeki64(self, -16 - (long long)size, SEEK_END)) {
        static char buf[1 << 16];
        uint64_t left = size;
        while (left && ok) {
            size_t n = fread(buf, 1, left < sizeof buf ? (size_t)left : sizeof buf, self);
            ok = n > 0 && fwrite(buf, 1, n, out) == n;
            left -= n;
        }
    } else ok = false;
    if (out) ok &= !fclose(out);
    if (self) fclose(self);
    return ok;
}

static void remove_tree(const char *path);

/* Play from the ROM: the ready-made game goes into the folder. */
static bool install_play(void) {
    char from[MAX_PATH], to[MAX_PATH], src[MAX_PATH], cmd[3 * MAX_PATH + 128];
    snprintf(to, sizeof to, "%s\\" GAME_EXE, folder);
    if (source_dir[0]) snprintf(from, sizeof from, "%s\\play\\" GAME_EXE, source_dir);
    else {
        char zip[MAX_PATH];
        snprintf(zip, sizeof zip, "%s\\setup.tmp.zip", folder);
        snprintf(src, sizeof src, "%s\\setup.tmp", folder);
        snprintf(from, sizeof from, "%s\\" GAME_EXE, src);
        CreateDirectoryA(src, NULL);
        snprintf(cmd, sizeof cmd, "\"%s\" -xf \"%s\" -C \"%s\" --strip-components=2 src/play/" GAME_EXE, tar_exe(), zip, src);
        bool ok = save_payload(zip) && run_hidden(cmd, NULL) == 0;
        DeleteFileA(zip);
        if (!ok) { remove_tree(src); progress_line("@@error Could not unpack the game. Setup may be damaged: download it again."); return false; }
    }
    progress_line("@@ 70 Copying your ROM");
    static char rom[VERSIONS * MAX_PATH];
    bool roms = copy_roms(rom, sizeof rom);
    progress_line("@@ 90 Installing the game");
    bool ok = roms && CopyFileA(from, to, FALSE);
    if (!source_dir[0]) remove_tree(src);
    if (!roms) { progress_line("@@error Could not copy your ROM into the folder."); return false; }
    if (!ok) { progress_line("@@error Could not replace the game. Close Beyond Oasis if it is running, then try again."); return false; }
    /* An earlier install that built the game left its source and tools: not needed any more. */
    snprintf(src, sizeof src, "%s\\source\\tools\\install.ps1", folder);
    char git[MAX_PATH];                 /* never a checkout of someone's own */
    snprintf(git, sizeof git, "%s\\source\\.git", folder);
    if (GetFileAttributesA(src) != INVALID_FILE_ATTRIBUTES && GetFileAttributesA(git) == INVALID_FILE_ATTRIBUTES) {
        progress_line("@@ 95 Removing the build tools, not needed any more");
        snprintf(src, sizeof src, "%s\\source", folder);
        remove_tree(src);
    }
    progress_line("@@ 100 Done");
    return true;
}

static int stopped(void) {
    SDL_LockMutex(lock);
    prog.done = prog.failed = true;
    SDL_UnlockMutex(lock);
    return 1;
}

static int SDLCALL install_thread(void *arg) {
    (void)arg;
    char src[MAX_PATH], cmd[4 * MAX_PATH + 512];
    SHCreateDirectoryExA(NULL, folder, NULL);
    if (!build_first) {
        progress_line("@@ 10 Unpacking the game");
        if (!install_play()) return stopped();
        SDL_LockMutex(lock);
        prog.done = true;
        SDL_UnlockMutex(lock);
        return 0;
    }
    /* The source: the payload unpacked into <folder>\source, or a folder given for testing. */
    if (source_dir[0]) snprintf(src, sizeof src, "%s", source_dir);
    else {
        progress_line("@@ 1 Unpacking the source");
        snprintf(src, sizeof src, "%s\\source", folder);
        char zip[MAX_PATH];
        snprintf(zip, sizeof zip, "%s\\source.zip", folder);
        SHCreateDirectoryExA(NULL, src, NULL);
        snprintf(cmd, sizeof cmd, "\"%s\" -xf \"%s\" -C \"%s\" --strip-components=1", tar_exe(), zip, src);
        bool ok = save_payload(zip) && run_hidden(cmd, NULL) == 0;
        DeleteFileA(zip);
        if (!ok) { progress_line("@@error Could not unpack the source. Setup may be damaged: download it again."); return stopped(); }
    }
    /* The ROM, copied in, for the installer. */
    static char rom[VERSIONS * MAX_PATH];
    if (!copy_roms(rom, sizeof rom)) { progress_line("@@error Could not copy your ROM into the folder."); return stopped(); }
    snprintf(cmd, sizeof cmd, "powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"%s\\tools\\install.ps1\" -Install \"%s\" -Rom \"%s\"",
             src, folder, rom);
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE rd, wr;
    CreatePipe(&rd, &wr, &sa, 0);
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA si = { .cb = sizeof si, .dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW, .wShowWindow = SW_HIDE };
    si.hStdOutput = si.hStdError = wr;
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, src, &si, &pi)) {
        CloseHandle(rd); CloseHandle(wr);
        progress_line("@@error Could not start PowerShell.");
        return stopped();
    }
    CloseHandle(wr);
    child = pi.hProcess;
    char buf[4096], line[1024];
    int ln = 0;
    DWORD got;
    while (ReadFile(rd, buf, sizeof buf, &got, NULL) && got)
        for (DWORD k = 0; k < got; k++) {
            if (buf[k] == '\n' || ln == (int)sizeof line - 1) { line[ln] = 0; if (ln && line[ln - 1] == '\r') line[ln - 1] = 0; progress_line(line); ln = 0; }
            else line[ln++] = buf[k];
        }
    CloseHandle(rd);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    child = NULL;
    SDL_LockMutex(lock);
    if (code && !prog.failed) { prog.failed = true; snprintf(prog.error, sizeof prog.error, "The install stopped (code %lu).", (unsigned long)code); }
    prog.done = true;
    SDL_UnlockMutex(lock);
    return 0;
}

/* ---- Shortcuts and the Installed apps entry --------------------------------------------- */
static void shortcut(const char *lnk, const char *target, const char *dir) {
    IShellLinkA *sl;
    if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkA, (void **)&sl))) return;
    IShellLinkA_SetPath(sl, target);
    IShellLinkA_SetWorkingDirectory(sl, dir);
    IShellLinkA_SetDescription(sl, APP_NAME);
    IPersistFile *pf;
    if (SUCCEEDED(IShellLinkA_QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
        WCHAR w[MAX_PATH];
        MultiByteToWideChar(CP_ACP, 0, lnk, -1, w, MAX_PATH);
        IPersistFile_Save(pf, w, TRUE);
        IPersistFile_Release(pf);
    }
    IShellLinkA_Release(sl);
}

static void link_path(int csidl, char *out) {
    char base[MAX_PATH] = "";
    SHGetFolderPathA(NULL, csidl, NULL, 0, base);
    snprintf(out, MAX_PATH, "%s\\%s.lnk", base, APP_NAME);
}

/* The Start menu and the Installed apps entry, as soon as the game is in place. */
static void register_install(void) {
    char app[MAX_PATH], lnk[MAX_PATH], setup[MAX_PATH], cmd[MAX_PATH + 32];
    snprintf(app, sizeof app, "%s\\" GAME_EXE, folder);
    link_path(CSIDL_PROGRAMS, lnk);
    shortcut(lnk, app, folder);
    snprintf(setup, sizeof setup, "%s\\Setup.exe", folder);
    if (_stricmp(setup, exe_path)) CopyFileA(exe_path, setup, FALSE);
    HKEY k;
    if (RegCreateKeyExA(HKEY_CURRENT_USER, UNINST_KEY, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        const char *strs[][2] = { { "DisplayName", APP_NAME " Recomp" }, { "DisplayVersion", VERSION }, { "Publisher", "OriginalSwayze" },
                                  { "InstallLocation", folder }, { "DisplayIcon", app } };
        for (int i = 0; i < 5; i++) RegSetValueExA(k, strs[i][0], 0, REG_SZ, (const BYTE *)strs[i][1], (DWORD)strlen(strs[i][1]) + 1);
        snprintf(cmd, sizeof cmd, "\"%s\" --uninstall", setup);
        RegSetValueExA(k, "UninstallString", 0, REG_SZ, (const BYTE *)cmd, (DWORD)strlen(cmd) + 1);
        snprintf(cmd, sizeof cmd, "\"%s\"", setup);
        RegSetValueExA(k, "ModifyPath", 0, REG_SZ, (const BYTE *)cmd, (DWORD)strlen(cmd) + 1);
        RegCloseKey(k);
    }
}

/* Leaving the last page: the desktop shortcut as chosen, then the game or its folder. */
static void finish_install(bool play, bool open) {
    char app[MAX_PATH], lnk[MAX_PATH];
    snprintf(app, sizeof app, "%s\\" GAME_EXE, folder);
    link_path(CSIDL_DESKTOPDIRECTORY, lnk);
    if (desktop_icon) shortcut(lnk, app, folder);
    else DeleteFileA(lnk);
    if (play) ShellExecuteA(NULL, "open", app, NULL, folder, SW_SHOWNORMAL);
    if (open) ShellExecuteA(NULL, "open", folder, NULL, NULL, SW_SHOWNORMAL);
}

/* Deletes a folder and everything in it (SHFileOperation wants a double-null-ended path). */
static void remove_tree(const char *path) {
    char p[MAX_PATH + 2] = "";
    snprintf(p, MAX_PATH, "%s", path);
    p[strlen(p) + 1] = 0;
    SHFILEOPSTRUCTA op = { .wFunc = FO_DELETE, .pFrom = p, .fFlags = FOF_NO_UI };
    SHFileOperationA(&op);
}

static void uninstall(void) {
    char lnk[MAX_PATH], p[MAX_PATH];
    link_path(CSIDL_PROGRAMS, lnk); DeleteFileA(lnk);
    link_path(CSIDL_DESKTOPDIRECTORY, lnk); DeleteFileA(lnk);
    RegDeleteKeyA(HKEY_CURRENT_USER, UNINST_KEY);
    const char *parts[] = { "source", "rom" };
    for (int i = 0; i < 2; i++) { snprintf(p, sizeof p, "%s\\%s", folder, parts[i]); remove_tree(p); }
    snprintf(p, sizeof p, "%s\\" GAME_EXE, folder); DeleteFileA(p);
    /* With keep_saves, the settings, saves and states next to the game stay; otherwise the
     * rest of the folder goes too (all but Setup.exe, which is still running). */
    if (!keep_saves) {
        WIN32_FIND_DATAA fd;
        char pat[MAX_PATH];
        snprintf(pat, sizeof pat, "%s\\*", folder);
        HANDLE h = FindFirstFileA(pat, &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..") || !_stricmp(fd.cFileName, "Setup.exe")) continue;
                snprintf(p, sizeof p, "%s\\%s", folder, fd.cFileName);
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_tree(p);
                else DeleteFileA(p);
            } while (FindNextFileA(h, &fd));
            FindClose(h);
        }
    }
    /* Setup.exe itself, once this program has closed: a hidden cmd waits, then deletes it
     * (and the folder, if nothing is left in it). */
    char cmd[3 * MAX_PATH];
    snprintf(cmd, sizeof cmd, "cmd.exe /c ping -n 3 127.0.0.1 >nul & del /f /q \"%s\\Setup.exe\" & rmdir \"%s\"", folder, folder);
    STARTUPINFOA si = { .cb = sizeof si, .dwFlags = STARTF_USESHOWWINDOW, .wShowWindow = SW_HIDE };
    PROCESS_INFORMATION pi;
    if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) { CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
}

/* ---- Actions ------------------------------------------------------------------------------ */
static bool act(int id) {
    if (id == B_CANCEL) {
        if (page == PAGE_INSTALL && child) TerminateProcess(child, 1);
        return false;
    }
    if (id == B_NEXT) {
        if (page == PAGE_START) {
            if (!picked_count()) { browse_rom(); return true; }
            prog = (typeof(prog)){ 0 };
            page = PAGE_INSTALL;
            SDL_CreateThread(install_thread, "install", NULL);
        }
    } else if (id == B_BACK) {
        if (page == PAGE_FAILED) page = PAGE_START;
    } else if (id == B_BROWSE_DIR) browse_folder();
    else if (id == B_ROM) browse_rom();
    else if (id == B_DESKTOP) desktop_icon = !desktop_icon;
    else if (id == B_PLAY) build_first = false;
    else if (id == B_BUILD) build_first = true;
    else if (id == B_KEEP) keep_saves = !keep_saves;
    else if (id == B_FINISH) { finish_install(true, false); return false; }
    else if (id == B_OPEN) { finish_install(false, true); return false; }
    else if (id == B_REMOVE) { uninstall(); page = PAGE_REMOVED; }
    return true;
}

static void default_folder(void) {
    HKEY k;
    DWORD n = sizeof folder;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, UNINST_KEY, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        bool ok = RegQueryValueExA(k, "InstallLocation", NULL, NULL, (BYTE *)folder, &n) == ERROR_SUCCESS && folder[0];
        RegCloseKey(k);
        if (ok) { reinstall = true; return; }
    }
    char base[MAX_PATH] = "";
    SHGetFolderPathA(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, base);
    snprintf(folder, sizeof folder, "%s\\Programs\\%s", base, APP_NAME);
}

static void find_installed(void) {
    char p[MAX_PATH];
    snprintf(p, sizeof p, "%s\\" GAME_EXE, folder);
    installed = GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES;
    /* A reinstall offers the ROMs it was built from, if they are still there. */
    for (int v = 0; installed && v < VERSIONS; v++) {
        snprintf(p, sizeof p, "%s\\rom\\%s.md", folder, versions[v].name);
        if (GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES) take_rom(p);
    }
}

int main(int argc, char **argv) {
    GetModuleFileNameA(NULL, exe_path, MAX_PATH);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    default_folder();
    const char *shot = NULL;
    bool install_test = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--uninstall")) page = PAGE_UNINSTALL;
        else if (!strcmp(argv[i], "--source") && i + 1 < argc) snprintf(source_dir, sizeof source_dir, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--folder") && i + 1 < argc) snprintf(folder, sizeof folder, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--rom") && i + 1 < argc) take_rom(argv[++i]);
        else if (!strcmp(argv[i], "--shot") && i + 2 < argc) { page = atoi(argv[++i]); shot = argv[++i]; }
        else if (!strcmp(argv[i], "--install-test")) install_test = true;
        else if (!strcmp(argv[i], "--build")) build_first = true;
    }
    if (!shot && !picked_count() && page == PAGE_START) find_installed();
    if (!shot && !install_test && !picked_count() && page == PAGE_START) {
        char dir[MAX_PATH];
        snprintf(dir, sizeof dir, "%s", exe_path);
        *strrchr(dir, '\\') = 0;
        look_in(dir, "next to Setup");
        if (downloads_folder(dir, sizeof dir)) look_in(dir, "in your Downloads folder");
    }
    lock = SDL_CreateMutex();
    if (install_test) {
        print_progress = true;
        if (!picked_count()) { printf("@@error %s\n", problem[0] ? problem : "No ROM: pass --rom FILE."); return 1; }
        install_thread(NULL);
        return prog.failed ? 1 : 0;
    }
    if (shot) {
        ui_begin(1280, 720);
        if (page == PAGE_INSTALL && !build_first) { prog.percent = 70; snprintf(prog.what, sizeof prog.what, "Copying your ROM"); }
        else if (page == PAGE_INSTALL) { prog.percent = 62; snprintf(prog.what, sizeof prog.what, "Recompiling and building (a few minutes)"); prog.nlog = 2;
                                    snprintf(prog.log[0], 200, "[214/347] Building C object CMakeFiles/recomp.dir/generated/recomp_07.c.obj");
                                    snprintf(prog.log[1], 200, "[215/347] Building C object CMakeFiles/recomp.dir/generated/recomp_08.c.obj"); }
        draw_page(1);
        return png_write(shot, ui_px, ui_w, ui_h, ui_w) ? 1 : 0;
    }
    if (SDL_Init(SDL_INIT_VIDEO) != 0) return 1;
    SDL_Window *win = SDL_CreateWindow(page == PAGE_UNINSTALL ? APP_NAME " - Remove" : APP_NAME " Setup", SDL_WINDOWPOS_CENTERED,
                                       SDL_WINDOWPOS_CENTERED, 1120, 630, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    SDL_Texture *tex = NULL;
    int tw = 0, th = 0;
    bool running = true;
    Uint64 t0 = SDL_GetPerformanceCounter();
    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) {
                if (page == PAGE_INSTALL && child) TerminateProcess(child, 1);
                if (page == PAGE_DONE) finish_install(false, false);
                running = false;
            } else if (e.type == SDL_MOUSEMOTION || e.type == SDL_MOUSEBUTTONDOWN) {
                int ww, wh, mx = e.type == SDL_MOUSEMOTION ? e.motion.x : e.button.x, my = e.type == SDL_MOUSEMOTION ? e.motion.y : e.button.y;
                SDL_GetWindowSize(win, &ww, &wh);
                mouse_x = (mx * (float)tw / ww - ui_ox) / ui_s;
                mouse_y = (my * (float)th / wh - ui_oy) / ui_s;
                if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT)
                    for (int k = 0; k < nbuttons; k++)
                        if (hovering(&buttons[k])) { if (!act(buttons[k].id)) running = false; break; }
            } else if (e.type == SDL_KEYDOWN) {
                SDL_Keycode key = e.key.keysym.sym;
                if (key == SDLK_ESCAPE && page == PAGE_DONE) finish_install(false, false);
                if (key == SDLK_TAB || key == SDLK_RIGHT || key == SDLK_DOWN || key == SDLK_LEFT || key == SDLK_UP) {
                    int at = 0, dir = key == SDLK_LEFT || key == SDLK_UP || (key == SDLK_TAB && (SDL_GetModState() & KMOD_SHIFT)) ? -1 : 1;
                    for (int k = 0; k < nbuttons; k++) if (buttons[k].id == focus) at = k;
                    if (nbuttons) focus = buttons[(at + dir + nbuttons) % nbuttons].id;
                } else if (key == SDLK_RETURN || key == SDLK_SPACE) {
                    int id = focus;
                    bool there = false;
                    for (int k = 0; k < nbuttons; k++) there |= buttons[k].id == id;
                    if (!there) id = page == PAGE_DONE ? B_FINISH : page == PAGE_UNINSTALL ? B_REMOVE : B_NEXT;
                    if (!act(id)) running = false;
                } else if (key == SDLK_ESCAPE && page != PAGE_INSTALL) running = false;
            } else if (e.type == SDL_DROPFILE) {    /* a ROM dropped on the window */
                if (page == PAGE_START) { found_in = NULL; take_rom(e.drop.file); }
                SDL_free(e.drop.file);
            }
        }
        SDL_LockMutex(lock);
        if (page == PAGE_INSTALL && prog.done) { page = prog.failed ? PAGE_FAILED : PAGE_DONE; if (!prog.failed) register_install(); }
        SDL_UnlockMutex(lock);
        int w, h;
        SDL_GetRendererOutputSize(ren, &w, &h);
        ui_begin(w, h);
        draw_page((float)(SDL_GetPerformanceCounter() - t0) / SDL_GetPerformanceFrequency());
        if (!tex || tw != ui_w || th != ui_h) {
            if (tex) SDL_DestroyTexture(tex);
            tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, ui_w, ui_h);
            tw = ui_w; th = ui_h;
        }
        SDL_UpdateTexture(tex, NULL, ui_px, ui_w * 4);
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);
    }
    SDL_Quit();
    CoUninitialize();
    return 0;
}
