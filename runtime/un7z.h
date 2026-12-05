/*
 * A .7z read the way unzip.h reads a .zip, so every place that takes a mod, a pack or a ROM in a .zip takes one in a
 * .7z too (unzip.c hands a .7z here). The decoding is the LZMA SDK's (Igor Pavlov, public domain; third_party/lzma,
 * see README): LZMA, LZMA2, PPMd, BCJ/BCJ2/ARM and the other filters, solid or not, headers packed or not, every
 * file's CRC checked. Not read: an encrypted .7z (7-Zip's AES), or one split into volumes.
 *
 * The whole archive is in memory (as a .zip is for unzip.c). A file is unpacked with its solid block, so a block is
 * unpacked once for all of its files, and a block bigger than UN7Z_BLOCK_MAX is refused rather than tried.
 */
#ifndef PSIV_UN7Z_H
#define PSIV_UN7Z_H

#include <stddef.h>
#include <stdint.h>

#define UN7Z_BLOCK_MAX ((uint64_t)1 << 30)      /* a solid block unpacked in one piece: 1 GiB at most */

/* a .7z: its signature (7z BC AF 27 1C) */
int un7z_is(const uint8_t *data, size_t n);

/* every file's name (UTF-8, '/' between folders, not NUL-terminated: nlen bytes) and unpacked size, unpacking none;
 * fn returns 0 to stop. Folders are skipped. The number of files handed over, or -1 if it can't be read */
int un7z_names(const uint8_t *data, size_t n, int (*fn)(const char *name, size_t nlen, size_t size, void *ud), void *ud);

/* every file that `want` takes (all of them, with no want), unpacked into buf (cap bytes) in turn and handed to fn
 * (name as above); fn returns 0 to stop. The number of files handed over, or -1 with the reason in err */
int un7z_each(const uint8_t *data, size_t n, uint8_t *buf, size_t cap,
              int (*want)(const char *name, size_t nlen, void *ud),
              int (*fn)(const char *name, size_t nlen, const uint8_t *file, size_t size, void *ud), void *ud,
              char *err, size_t errn);

#endif
