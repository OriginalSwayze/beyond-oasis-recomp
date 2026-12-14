/* Windows folders: Downloads, and what the player has in an older folder of the game. Apart from
 * the rest because windows.h and the 68000 core's macros do not mix. */
#include "romfile.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include <objbase.h>
#include <shlobj.h>

bool downloads_folder(char *out, int n) {
    PWSTR w = NULL;
    bool ok = SHGetKnownFolderPath(&FOLDERID_Downloads, 0, NULL, &w) == S_OK &&
              WideCharToMultiByte(CP_UTF8, 0, w, -1, out, n, NULL, NULL) > 0;
    CoTaskMemFree(w);
    return ok;
}

/* The folder used to be built by hand into build\\cmake, and the game played there. The first
 * time the game starts from the top of such a folder, the settings, saves and save states are
 * copied up to it (the old ones stay). */
static void bring_over(const char *from_dir, const char *to_dir, const char *pattern) {
    char pat[1200], from[1400], to[1400];
    snprintf(pat, sizeof pat, "%s%s", from_dir, pattern);
    struct _finddata_t fd;
    intptr_t h = _findfirst(pat, &fd);
    if (h == -1) return;
    do {
        if (fd.name[0] == '.') continue;
        snprintf(from, sizeof from, "%s%s", from_dir, fd.name);
        snprintf(to, sizeof to, "%s%s", to_dir, fd.name);
        if (fd.attrib & _A_SUBDIR) {
            strcat(from, "\\"); strcat(to, "\\");
            CreateDirectoryA(to, NULL);
            bring_over(from, to, "*");
        } else CopyFileA(from, to, TRUE);   /* TRUE: never over a file that is there */
    } while (!_findnext(h, &fd));
    _findclose(h);
}

void bring_over_old_build(const char *base) {
    char old[1100], old_ini[1200], ini[1200];
    snprintf(old, sizeof old, "%sbuild\\cmake\\", base);
    snprintf(ini, sizeof ini, "%ssettings.ini", base);
    snprintf(old_ini, sizeof old_ini, "%ssettings.ini", old);
    if (GetFileAttributesA(ini) != INVALID_FILE_ATTRIBUTES || GetFileAttributesA(old_ini) == INVALID_FILE_ATTRIBUTES) return;
    static const char *const what[] = { "save*.srm", "states*", "stats*.ini", "automap*.bin", "texture*", "settings.ini" };
    for (size_t k = 0; k < sizeof what / sizeof *what; k++) bring_over(old, base, what[k]);
}
#else
bool downloads_folder(char *out, int n) { (void)out; (void)n; return false; }
void bring_over_old_build(const char *base) { (void)base; }
#endif
