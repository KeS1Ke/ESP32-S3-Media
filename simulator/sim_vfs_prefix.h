/* Force-included (/FI) into the firmware translation units the simulator
   compiles, so their "/sdcard/..." opens land in the simulator's virtual card.
   See sim_vfs.h.

   Both spellings are mapped: the firmware's own sources call fopen(), but dr_flac
   (compiled through audio_dec.c, which is why .flac files play) takes the
   _MSC_VER branch and calls fopen_s(). Leaving that one unmapped handed the decoder
   a firmware path the host cannot resolve, so every FLAC open failed with ENOENT. */
#pragma once

#include <stdio.h>

#include "sim_vfs.h"

#define fopen sim_fopen
#define fopen_s sim_fopen_s
