/* rtest.c - checks BDOS random access (bdos_seek()/bdos_update_record()) on
 * the real machine: builds RTEST.DAT, rewrites records in a scattered order,
 * reads everything back, and deletes it again. */
#include "bios.h"
#include "bdos.h"
#include "blockio.h"

#define RECORDS 200	/* more than one 16KB extent */
#define REWRITES 60
#define BLOCK_RECORDS 4	/* 512-byte blocks for the blockio.c half */
#define BLOCKS 40

static const char name[] = "RTEST.DAT";
static unsigned char record[128];
static unsigned char version[RECORDS];	/* what each record should hold */
static unsigned char block[BLOCK_RECORDS * 128];
static unsigned char block_version[BLOCKS];

static void fill(unsigned char n) {
	unsigned char i;
	for (i = 0; i < 128; i++) {
		record[i] = (unsigned char) (n + i + version[n] * 37);
	}
}

static unsigned char matches(unsigned char n) {
	unsigned char i;
	for (i = 0; i < 128; i++) {
		if (record[i] != (unsigned char) (n + i + version[n] * 37)) {
			return 0;
		}
	}
	return 1;
}

static unsigned char open_file(void) {
	bios_set_buffer((void *) name);
	return bdos_find_file();
}

static unsigned char update(unsigned char n) {
	fill(n);
	bios_set_buffer(record);
	return bdos_update_record();
}

static unsigned char read_matches(unsigned char n) {
	bios_set_buffer(record);
	return bdos_read_record() && matches(n);
}

static void fill_block(unsigned char n) {
	unsigned int i;
	for (i = 0; i < sizeof block; i++) {
		block[i] = (unsigned char) (n * 3 + i + (i >> 7) + block_version[n] * 41);
	}
}

static unsigned char write_block(unsigned char n) {
	fill_block(n);
	return blk_write(n, block);
}

static unsigned char read_block_matches(unsigned char n) {
	unsigned int i;
	if (!blk_read(n, block)) {
		return 0;
	}
	for (i = 0; i < sizeof block; i++) {
		if (block[i] != (unsigned char) (n * 3 + i + (i >> 7) + block_version[n] * 41)) {
			return 0;
		}
	}
	return 1;
}

static const char *run_blocks(void) {
	unsigned char i, n;

	bios_putstr("blocks\n");
	bios_set_buffer((void *) name);
	bdos_delete_file();
	if (blk_open(name, BLOCK_RECORDS)) {
		return "opened a missing file";
	}
	bios_set_buffer((void *) name);
	if (!bdos_create_file() || !blk_open(name, BLOCK_RECORDS)) {
		return "cannot create the block file";
	}
	if (blk_write(1, block)) {
		return "block write left a gap";
	}
	for (i = 0; i < BLOCKS; i++) {
		block_version[i] = 0;
		if (!write_block(i)) {
			return "block append failed";
		}
	}
	n = 0;
	for (i = 0; i < 15; i++) {
		n = (unsigned char) ((n + 17) % BLOCKS);
		block_version[n]++;
		if (!write_block(n)) {
			return "block rewrite failed";
		}
	}
	if (!blk_open(name, BLOCK_RECORDS)) {
		return "cannot reopen the block file";
	}
	n = 3;
	for (i = 0; i < BLOCKS; i++) {
		n = (unsigned char) ((n + 23) % BLOCKS);
		if (!read_block_matches(n)) {
			return "wrong block data";
		}
	}
	/* 8192 blocks of 4 records is record 32768 */
	if (blk_read(BLOCKS, block) || blk_read(8192u, block) || bdos_seek(32768u)) {
		return "read past the end";
	}
	return 0;
}

static const char *run(void) {
	unsigned char i, n;

	bios_set_buffer((void *) name);
	bdos_delete_file();
	bios_set_buffer((void *) name);
	if (!bdos_create_file() || !open_file()) {
		return "cannot create the file";
	}

	bios_putstr("append\n");
	for (i = 0; i < RECORDS; i++) {
		version[i] = 0;
		if (!update(i)) {
			return "append failed";
		}
	}

	bios_putstr("rewrite\n");
	n = 0;
	for (i = 0; i < REWRITES; i++) {
		n = (unsigned char) ((n + 73) % RECORDS);
		version[n]++;
		if (!bdos_seek(n) || !update(n)) {
			return "rewrite failed";
		}
	}

	bios_putstr("read at random\n");
	if (!open_file()) {
		return "cannot reopen";
	}
	n = 5;
	for (i = 0; i < RECORDS; i++) {
		n = (unsigned char) ((n + 131) % RECORDS);
		if (!bdos_seek(n) || !read_matches(n)) {
			return "wrong data (random)";
		}
	}

	bios_putstr("read in order\n");
	if (!bdos_seek(0)) {
		return "cannot rewind";
	}
	for (i = 0; i < RECORDS; i++) {
		if (!read_matches(i)) {
			return "wrong data (in order)";
		}
	}
	bios_set_buffer(record);
	if (bdos_read_record()) {
		return "file is too long";
	}

	if (!bdos_seek(RECORDS) || bdos_seek(RECORDS + 1)) {
		return "end of file is in the wrong place";
	}
	return run_blocks();
}

int main(void) {
	const char *error = run();

	if (error) {
		bios_putstr("FAIL: ");
		bios_putstr(error);
		bios_putstr(" (RTEST.DAT kept)\n");
	} else {
		bios_set_buffer((void *) name);
		bdos_delete_file();
		bios_putstr("PASS\n");
	}
	return 0;
}
