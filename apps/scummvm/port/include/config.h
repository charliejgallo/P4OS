/* P4OS - ScummVM: what ScummVM's configure would write, for this port.
 * The engines (ENABLE_<ENGINE>) come from the build, per module. */
#ifndef CONFIG_H
#define CONFIG_H

#define SCUMM_LITTLE_ENDIAN
#undef SCUMM_BIG_ENDIAN
/* the P4's RISC-V cores trap on misaligned loads (the firmware emulates
 * them, slowly): ScummVM reads unaligned data byte by byte */
#define SCUMM_NEED_ALIGNMENT
#define WITHOUT_SDL
#define DETECTION_STATIC
#define DISABLE_NUKED_OPL
#define USE_SAVEGAME_TIMESTAMP
/* Ogg Vorbis by Tremor (third/: integer only, as the P4 wants) */
#define USE_TREMOR
#define USE_VORBIS
/* MP3 by minimp3 (third/, port/p4os_mp3.cpp in place of libmad's decoder) */
#define USE_MAD
#define P4OS 1

#endif
