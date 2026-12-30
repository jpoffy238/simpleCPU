/* blockio.c - see blockio.h. */
#include "bios.h"
#include "bdos.h"
#include "blockio.h"

static unsigned char per_block;	/* records in a block; 0 = nothing open */

unsigned char blk_open(const char *name, unsigned char records_per_block) {
	per_block = 0;
	bios_set_buffer((void *) name);
	if (records_per_block == 0 || !bdos_find_file()) {
		return 0;
	}
	per_block = records_per_block;
	return 1;
}

static unsigned char seek_block(unsigned int block) {
	/* the test keeps block * per_block within a record number */
	return per_block != 0 && block <= 32767u / per_block && bdos_seek(block * per_block);
}

unsigned char blk_read(unsigned int block, void *buffer) {
	unsigned char *at = (unsigned char *) buffer;
	unsigned char i;

	if (!seek_block(block)) {
		return 0;
	}
	for (i = 0; i < per_block; i++) {
		bios_set_buffer(at);
		if (!bdos_read_record()) {
			return 0;
		}
		at += 128;
	}
	return 1;
}

unsigned char blk_write(unsigned int block, const void *buffer) {
	unsigned char *at = (unsigned char *) buffer;
	unsigned char i;

	if (!seek_block(block)) {
		return 0;
	}
	for (i = 0; i < per_block; i++) {
		bios_set_buffer(at);
		if (!bdos_update_record()) {
			return 0;
		}
		at += 128;
	}
	return 1;
}
