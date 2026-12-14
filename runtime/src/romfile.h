/* ROM files (romfile.c): reading one, also from inside a .zip, and finding them in a folder.
 * Shared by the game and Setup. */
#ifndef ROMFILE_H
#define ROMFILE_H

#include <stdbool.h>
#include <stdint.h>

#define ROM_FILE_SIZE 0x300000          /* every version of the cartridge */
#define ROM_PATH_MAX 1024

/* Reads the ROM at path (the file itself, or the first file of the cartridge's size in a .zip)
 * into buf (ROM_FILE_SIZE bytes) with its SHA-1; false with *why set if there is none. */
bool rom_file_read(const char *path, uint8_t *buf, char sha1[41], const char **why);

/* The files in dir (not its subfolders) that could be the ROM, by name and size: up to max
 * paths in out. Returns how many. */
int rom_files_in(const char *dir, char (*out)[ROM_PATH_MAX], int max);

/* folders.c: the player's Downloads folder; and, the first time the game runs from base, the
 * settings, saves and save states of a build in base's build\cmake. */
bool downloads_folder(char *out, int n);
void bring_over_old_build(const char *base);

#endif
