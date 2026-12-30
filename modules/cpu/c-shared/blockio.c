/* blockio.c - see blockio.h. BDOS knows one open file; a handle holds a copy
 * of that state, which is swapped in for the length of each call. */
#include "bios.h"
#include "bdos.h"
#include "blockio.h"

#define NAME_BYTES 11	/* at the start of the state */

static BlkFile *open_files;
static BlkFile single;	/* for blk_open() and friends */
static unsigned char callers_state[BDOS_STATE_SIZE];

static void save_to(unsigned char *state) {
	bios_set_buffer(state);
	bdos_save_file();
}

static void load_from(unsigned char *state) {
	bios_set_buffer(state);
	bdos_load_file();
}

static unsigned char is_open(const BlkFile *file) {
	const BlkFile *f;

	for (f = open_files; f != 0; f = f->next) {
		if (f == file) {
			return 1;
		}
	}
	return 0;
}

static unsigned char name_is_open(const unsigned char *state) {
	const BlkFile *f;
	unsigned char i;

	for (f = open_files; f != 0; f = f->next) {
		for (i = 0; i < NAME_BYTES && f->state[i] == state[i]; i++) {
			/* comparing */
		}
		if (i == NAME_BYTES) {
			return 1;
		}
	}
	return 0;
}

void file_close(BlkFile *file) {
	BlkFile **link;

	for (link = &open_files; *link != 0; link = &(*link)->next) {
		if (*link == file) {
			*link = file->next;
			return;
		}
	}
}

unsigned char file_open(BlkFile *file, const char *name, unsigned char records_per_block) {
	unsigned char ok = 0;

	file_close(file);
	save_to(callers_state);
	bios_set_buffer((void *) name);
	if (records_per_block != 0 && bdos_find_file()) {
		save_to(file->state);
		ok = !name_is_open(file->state);
	}
	load_from(callers_state);
	if (ok) {
		file->per_block = records_per_block;
		file->next = open_files;
		open_files = file;
	}
	return ok;
}

/* Reads or writes one block through the handle's state. */
static unsigned char transfer(BlkFile *file, unsigned int block, unsigned char *at, unsigned char writing) {
	unsigned char i, ok;

	/* the division keeps block * per_block within a record number */
	if (!is_open(file) || block > 32767u / file->per_block) {
		return 0;
	}
	save_to(callers_state);
	load_from(file->state);
	ok = bdos_seek(block * file->per_block);
	for (i = 0; ok && i < file->per_block; i++) {
		bios_set_buffer(at);
		ok = writing ? bdos_update_record() : bdos_read_record();
		at += 128;
	}
	save_to(file->state);
	load_from(callers_state);
	return ok;
}

unsigned char file_read(BlkFile *file, unsigned int block, void *buffer) {
	return transfer(file, block, (unsigned char *) buffer, 0);
}

unsigned char file_write(BlkFile *file, unsigned int block, const void *buffer) {
	return transfer(file, block, (unsigned char *) buffer, 1);
}

unsigned char blk_open(const char *name, unsigned char records_per_block) {
	return file_open(&single, name, records_per_block);
}

unsigned char blk_read(unsigned int block, void *buffer) {
	return file_read(&single, block, buffer);
}

unsigned char blk_write(unsigned int block, const void *buffer) {
	return file_write(&single, block, buffer);
}
