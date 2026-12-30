/* C-facing declarations for BDOS: the filesystem logic (directory scan, find
 * file, read file content) that used to live inline in ccp.c, now moved to
 * its own ROM so CCP.COM - or any other program - can call it instead of
 * duplicating it. See bdos.c for the real implementation (bdos.c) or
 * bdos_glue.s (every other program) depending on which binary this header
 * ends up linked into.
 *
 * Calling convention, matching bios.h's "stage one value, then trigger"
 * style: every primitive below reuses bios_set_buffer()'s ADDRLO/ADDRHI
 * pair rather than introducing a second pointer ABI, just for a different
 * purpose depending on the call -
 *   bdos_find_file()   ADDRLO/ADDRHI = a null-terminated filename to search
 *                      for (input only - nothing is copied back out, since
 *                      the result is BDOS's own internal state, used by
 *                      bdos_read_record())
 *   bdos_next_entry()  ADDRLO/ADDRHI = a 32-byte destination for the next
 *                      directory entry (output)
 *   bdos_read_record() ADDRLO/ADDRHI = a 128-byte destination for the next
 *                      record of the file found by the last bdos_find_file()
 *   bdos_delete_file() ADDRLO/ADDRHI = a null-terminated filename to delete
 *   bdos_create_file() ADDRLO/ADDRHI = a null-terminated filename to create;
 *                      fails (returns 0) if it already exists or the
 *                      directory is full. Succeeds with a zero-length file,
 *                      same as real CP/M's F_MAKE - immediately visible to
 *                      bdos_next_entry()/bdos_find_file() even before any
 *                      bdos_write_record() call.
 *   bdos_write_record() ADDRLO/ADDRHI = a 128-byte source for the next
 *                      record of the file created by the last
 *                      bdos_create_file(). Rolls over to a new extent on
 *                      its own once the current one (16 blocks, 128
 *                      records) is full; fails (returns 0) only once the
 *                      directory or the disk itself is out of room.
 *   bdos_entry_size()  ADDRLO/ADDRHI = the 32-byte entry buffer
 *                      bdos_next_entry() just filled (no filename needed -
 *                      the name's already in there). Returns the file's
 *                      total record count across every extent sharing
 *                      that name, not just the one bdos_next_entry()
 *                      happened to return.
 *   bdos_rename_file() ADDRLO/ADDRHI = two consecutive null-terminated
 *                      strings, "NEWNAME\0OLDNAME\0" (matching real CP/M's
 *                      own "REN new=old" argument order) - a rename needs
 *                      two names and ADDRLO/ADDRHI only carries one
 *                      pointer, so the caller stages both in one buffer
 *                      rather than BDOS needing a second pointer ABI.
 *   bdos_run_file()    ADDRLO/ADDRHI = a null-terminated filename to load
 *                      to BOOTADDR and run - see bdos.c's file comment for
 *                      why this can only safely be called by a program
 *                      already running at BOOTADDR (CCP.COM, today), and
 *                      why - unlike every other primitive here - it does
 *                      not return normally if the file was found: control
 *                      goes to the loaded program instead, and on that
 *                      program's own return, BDOS reloads CCP.COM fresh
 *                      (real CP/M's "warm boot") rather than returning to
 *                      a caller whose own code may no longer exist. Only
 *                      returns 0 (not found) if nothing was ever
 *                      overwritten in the first place.
 * Every primitive above returns unsigned char (1 = succeeded/found, 0 =
 * not found/no more/failed) via cc65's standard single-byte return in A -
 * no different from bios_getch()'s existing return-a-value-in-A precedent -
 * except bdos_entry_size()/bdos_free_blocks(), which return unsigned int (a
 * count that can exceed 255) via the standard 16-bit A(low)/X(high) return.
 *
 *   bdos_free_blocks() no parameters - rescans the directory itself (unlike
 *                      every primitive above, which operates on whatever
 *                      file bdos_find_file()/bdos_create_file() last named)
 *                      and returns how many of BDOS_TOTAL_BLOCKS are free. */
#ifndef BDOS_H
#define BDOS_H

void bdos_rewind_dir(void);
unsigned char bdos_next_entry(void);
unsigned char bdos_find_file(void);
unsigned char bdos_read_record(void);
unsigned char bdos_delete_file(void);
unsigned char bdos_create_file(void);
unsigned char bdos_write_record(void);
unsigned int bdos_entry_size(void);
unsigned char bdos_rename_file(void);
unsigned char bdos_run_file(void);
unsigned int bdos_free_blocks(void);

/* Random access to the file opened by bdos_find_file(), by 128-byte record
 * number from 0. bdos_seek() sets the position (0 if past the end of the
 * file - the record just after the last is allowed); bdos_read_record()
 * reads from there, and bdos_update_record() writes the buffer there,
 * replacing a record or appending one, and moves on. No gaps, no close call.
 * 6502 only so far. */
unsigned char bdos_seek(unsigned int record);
unsigned char bdos_update_record(void);

/* Copy the open file's state out to, or back from, a BDOS_STATE_SIZE buffer
 * given with bios_set_buffer(). Programs normally use blockio.h instead. The
 * first 11 bytes are the file's name as the directory stores it. 6502 only. */
#define BDOS_STATE_SIZE 40	/* 38 used on the 6502 */
void bdos_save_file(void);
void bdos_load_file(void);

/* The disk's total allocation block count - a compile-time constant for the
 * one disk geometry this project supports (IBM3740), so it costs nothing to
 * expose directly rather than through a jump-table call. Must stay in sync
 * with bdos.c's own (internal) TOTAL_BLOCKS and CpmFileSystem.totalBlockCount()
 * - same "duplicated constant across toolchains" precedent as the jump
 * table addresses themselves. */
#define BDOS_TOTAL_BLOCKS 243

#endif
