#ifndef BLOCKIO_H
#define BLOCKIO_H

/* Random access by blocks, on top of BDOS's 128-byte records. The block size
 * is chosen when the file is opened, as a number of records (1 = 128 bytes,
 * 4 = 512, 8 = 1KB ...); buffers must be that many times 128 bytes. Blocks
 * are numbered from 0 and there are no gaps: a write replaces a block or adds
 * one at the end. Nothing needs closing.
 *
 * BDOS keeps one open file, so any other bdos_find_file() (or
 * bdos_entry_size()) call ends this one - call blk_open() again after it.
 * Link blockio.c into the program. 6502 only, like bdos_seek(). */

/* Opens an existing file (make an empty one with bdos_create_file()).
 * Returns 0 if it isn't there or records_per_block is 0. */
unsigned char blk_open(const char *name, unsigned char records_per_block);

/* Returns 0 if the whole block isn't in the file. */
unsigned char blk_read(unsigned int block, void *buffer);

/* Returns 0 if the block is beyond the end of the file, or the disk or
 * directory is full. A full disk can leave a new last block only partly
 * written: blk_read() refuses it, and writing it again completes it. */
unsigned char blk_write(unsigned int block, const void *buffer);

#endif
