/* rtest.c - checks BDOS random access (bdos_seek()/bdos_update_record()) on
 * the real machine: builds RTEST.DAT, rewrites records in a scattered order,
 * reads everything back, and deletes it again. */
#include "bios.h"
#include "bdos.h"

#define RECORDS 200	/* more than one 16KB extent */
#define REWRITES 60

static const char name[] = "RTEST.DAT";
static unsigned char record[128];
static unsigned char version[RECORDS];	/* what each record should hold */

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
	return 0;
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
