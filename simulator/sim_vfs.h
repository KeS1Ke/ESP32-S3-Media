/* Virtual SD card for the host simulator.
   The firmware's media/text code opens absolute paths such as
   "/sdcard/SYSTEM/FONT/JP16.BIN". On Windows a leading slash means "root of the
   current drive", so those opens would leave the project. sim_fopen() remaps
   them under the simulator's own directory instead, which also lets the
   simulator run the exact same code path with or without a "card" inserted.
   Firmware sources are not modified: the mapping is injected with /FI and
   -Dfopen=sim_fopen for those translation units only. */
#pragma once

#include <stdbool.h>
#include <stdio.h>

/* root is the host directory that stands in for the card's mount point, for
   example "<simdir>\\sdcard". */
void sim_vfs_init(const char *root);
const char *sim_vfs_root(void);

/* Host path for a firmware path. Never NULL; the returned buffer is
   thread-local. */
const char *sim_vfs_host_path(const char *path);

/* True when the virtual card directory exists: media_sd_ready() reports this. */
bool sim_vfs_card_present(void);

FILE *sim_fopen(const char *path, const char *mode);

/* The MSVC spelling, mapped the same way. dr_flac opens its file with fopen_s(),
   so a translation unit that only remaps fopen() hands the decoder the firmware's
   "/sdcard/..." path unchanged and the host resolves it against the drive root
   (ENOENT). Returns 0 on success, errno otherwise, like fopen_s(). */
int sim_fopen_s(FILE **file, const char *path, const char *mode);
