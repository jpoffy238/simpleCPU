#ifndef BLOCKIO_H
#define BLOCKIO_H

#include "bdos.h"

/* Random access by blocks, for as many files at once as the program has
 * BlkFile handles. The block size is chosen at open, as a number of 128-byte
 * records (1 = 128 bytes, 4 = 512, 8 = 1KB ...); buffers must be that many
 * times 128 bytes. Blocks are numbered from 0 and there are no gaps: a write
 * replaces a block or adds one at the end. Every write goes to disk at once.
 *
 * Rules:
 * - A file can be open only once; a second open of it is refused.
 * - file_close() a handle before its memory is reused (a local BlkFile must
 *   be closed before its function returns).
 * - Close a file before deleting or renaming it, and don't write to it
 *   through other BDOS calls while it is open.
 * - All open files are on the selected drive: don't change drives while any
 *   is open.
 *
 * These calls leave a file opened with bdos_find_file() as it was. Link
 * blockio.c into the program. 6502 only. */
typedef struct BlkFile {
	unsigned char state[BDOS_STATE_SIZE];	/* BDOS's, while not in use */
	unsigned char per_block;
	struct BlkFile *next;			/* list of open handles */
} BlkFile;

/* Opens an existing file (make an empty one with bdos_create_file()) on this
 * handle, closing whatever it had. Returns 0 if the file isn't there, is
 * already open, or records_per_block is 0. */
unsigned char file_open(BlkFile *file, const char *name, unsigned char records_per_block);
void file_close(BlkFile *file);

/* Returns 0 if the handle isn't open or the whole block isn't in the file. */
unsigned char file_read(BlkFile *file, unsigned int block, void *buffer);

/* Returns 0 if the handle isn't open, the block is beyond the end of the
 * file, or the disk or directory is full. A full disk can leave a new last
 * block only partly written: file_read() refuses it, and writing it again
 * completes it. */
unsigned char file_write(BlkFile *file, unsigned int block, const void *buffer);

/* The same, for a program that needs only one file: a built-in handle. */
unsigned char blk_open(const char *name, unsigned char records_per_block);
unsigned char blk_read(unsigned int block, void *buffer);
unsigned char blk_write(unsigned int block, const void *buffer);

#endif
