/* edit.c - a minimal nano-style full-screen text editor.
 *
 * Ported from AdveditC64 (Dr. Eric O. Flores, MIT licensed), a Commodore 64
 * editor written against cc65's C64-specific conio.h (screen) and cbm.h
 * (IEC file I/O). Neither exists for this system, so both are replaced
 * entirely:
 *   - conio.h's gotoxy/cputs/cputc/clrscr/cclearxy -> bios_gotoxy()/
 *     bios_putch()/bios_clrscr()/bios_clear_eol() (bios.h) - built for this
 *     system's own VideoController hardware, not a C64's VIC-II.
 *   - cbm.h's cbm_open/cbm_read/cbm_write (IEC device numbers) -> this
 *     system's record-based BDOS calls (bdos_find_file/read_record/
 *     create_file/write_record - bdos.h), the same primitives CCP.COM's own
 *     TYPE/COPY/SAVE already use. There's no device-number concept here -
 *     just the one currently-selected drive (BIOS_SELECT).
 * The original also hand-drew its own reverse-video caret, since the C64
 * has no hardware cursor it can address directly - this system's
 * VideoController does (the same cursor bar MONITOR/CCP already rely on),
 * so bios_gotoxy() parks it directly instead; there's no caret-drawing code
 * here at all. Its 40-column soft-wrap (a workaround for the C64's narrow
 * display) is gone too - this system's real 80-column screen needs none of
 * that, so one logical line is always exactly one screen row.
 *
 * Minimal first pass: open/edit/save/quit, cursor movement, and line
 * insert/delete only - no menus, clipboard, or search yet (see the original
 * for what those looked like, if they're wanted here later). Returns
 * normally on exit, same as hello.c - BDOS's warm boot (bdos_run_file(),
 * ccp.c) reloads CCP.COM fresh at that point.
 *
 * A file bigger than PAGE_LINES doesn't fit in RAM whole, so it's split
 * into fixed-size pages, only one of which (the current one) is ever in
 * memory at a time - the rest live in their own small swap files
 * (EDITPxx.$$$, a raw binary dump of the in-memory buffer, not text) on
 * the current drive, paged in/out with PageUp/PageDown. BDOS has no
 * in-place record overwrite (bdos_write_record() only ever appends - see
 * bdos.c), so a page already on disk can only be replaced by deleting and
 * recreating its own small file whole, never by seeking into the middle of
 * one big swap file - see swap_page_out()/swap_page_in(). A file that fits
 * in one page (the common case) never touches any of this machinery at
 * all - total_pages just stays 1.
 */
#include "bios.h"
#include "bdos.h"

#define TITLE_Y  0
#define VIEW_Y   1
#define VIEW_H   22
#define STATUS_Y 23

#define PAGE_LINES 200		/* lines held in RAM at once - one "page" */
#define MAX_COLS   79		/* one full screen row per logical line */
#define NAME_LEN   13		/* 8.3 name + '.' + null, one byte to spare */

/* Total capacity: MAX_PAGES * PAGE_LINES = 4000 lines. PAGE_LINES *
 * (MAX_COLS + 1) must divide evenly by 128 (swap_page_out()/swap_page_in()
 * move a page as whole 128-byte records, with no partial-record handling
 * of their own - unlike the real destination file, every page's size is
 * fixed and under this editor's own control, so there's no reason to
 * tolerate a remainder) - 200 * 80 / 128 = 125 exactly. */
#define MAX_PAGES     20
#define PAGE_RECORDS  ((PAGE_LINES * (MAX_COLS + 1)) / 128)

#define CTRL_O 0x0F
/* Not CTRL_S (0x13) - that's the universal XON/XOFF software-flow-control
 * "pause output" code, which most serial terminals/line disciplines
 * intercept before it ever reaches a program at all (confirmed on real
 * hardware: pressing it freezes the whole session until Ctrl-Q, which
 * isn't even bound to anything here). Ctrl-W matches nano's own
 * "WriteOut" convention instead and isn't reserved by anything. */
#define CTRL_W 0x17
#define CTRL_X 0x18

/* How much of the viewport the next draw needs to touch - set by
 * handle_key() (never inside the editing ops themselves, so all of this
 * stays in one place), consumed and reset to DIRTY_NONE once per main loop
 * iteration. Redrawing all VIEW_H rows on literally every keystroke (what
 * the first pass did) is visibly flickery for something as common as a
 * single character insert or a pure cursor move, neither of which touches
 * more than one row - or, for a pure move, no row at all. */
#define DIRTY_NONE 0		/* only the cursor itself needs repositioning */
#define DIRTY_LINE 1		/* one row's content changed - redraw just it */
#define DIRTY_FULL 2		/* lines shifted (split/join) or a file loaded */

static unsigned char lines[PAGE_LINES][MAX_COLS + 1];
static unsigned char line_count = 1;

static unsigned char cur_line = 0;
static unsigned char cur_col = 0;
static unsigned char view_top = 0;

static char cur_name[NAME_LEN];
static unsigned char has_name = 0;

/* Which page is currently in lines[], and how many pages the open file
 * has in total - 1/0 whenever only one page exists (nothing has ever been
 * swapped to disk), regardless of whether a file is even open yet. */
static unsigned char current_page = 0;
static unsigned char total_pages = 1;

/* How many of each page's PAGE_LINES slots hold real content - every page
 * except the last is always completely full (that's exactly what triggers
 * flushing it to its own swap file to begin with), but the last page is
 * whatever was left over, and that count isn't part of swap_page_out()'s
 * raw memory dump (it's a separate scalar, not something line_len() can
 * recover from the lines[][] content itself - plenty of real text files
 * have legitimate blank lines, so "stop at the first empty one" isn't a
 * safe stand-in). Indexed by page number, filled in by load_file(),
 * consulted by page_up()/page_down()/save_file() to restore line_count
 * correctly after a swap_page_in(). */
static unsigned char page_line_count[MAX_PAGES];

/* Set by edits, cleared when lines[] and the page's swap file match - so
 * paging through a file doesn't rewrite pages that haven't changed. */
static unsigned char page_modified = 0;

/* Set by status_msg(), cleared by the next draw_status() - lets a just-set
 * message (e.g. "Saved") survive one full redraw-then-keypress-wait cycle
 * before the filename/position line replaces it, instead of being
 * overwritten the instant the main loop redraws (what the original did,
 * which made its own status_msg() calls effectively invisible). */
static unsigned char status_pending = 0;

static unsigned char dirty = DIRTY_FULL;	/* force the very first draw */

/* For DIRTY_LINE: the first column whose text changed, and whether the line
 * got one shorter (so one leftover character needs blanking). Only that
 * tail is sent - over a serial terminal, repainting and space-padding the
 * whole row for every keystroke is visibly slow. */
static unsigned char edit_col;
static unsigned char edit_erase;

/* What the status row currently shows, so draw_status() sends only the
 * characters that differ. STATUS_UNKNOWN after anything else writes there. */
#define STATUS_UNKNOWN 0xFF
static char status_shown[BIOS_SCREEN_COLS];
static unsigned char status_len = STATUS_UNKNOWN;

static unsigned char line_len(unsigned char i) {
	unsigned char n = 0;
	while (lines[i][n] != '\0') {
		n++;
	}
	return n;
}

/* strcpy-equivalent for the fixed-size line buffers - no <string.h> anywhere
 * in this codebase (see bios_util.c/ccp.c), so every string op here is a
 * plain hand-rolled loop, same convention. */
static void copy_line(unsigned char dest, unsigned char src) {
	unsigned char i = 0;
	do {
		lines[dest][i] = lines[src][i];
	} while (lines[src][i++] != '\0');
}

static void copy_name(char *dest, const char *src) {
	unsigned char i;
	for (i = 0; i < NAME_LEN - 1 && src[i] != '\0'; i++) {
		dest[i] = src[i];
	}
	dest[i] = '\0';
}

/* Builds "EDITPnn.$$$" for page nn (0-based, two digits - MAX_PAGES is well
 * under 100) - a fixed name completely unrelated to whatever file is
 * actually open, since a page's position in the swap scheme, not its
 * content, is all that ever needs addressing. out must have room for 12
 * bytes (11 characters + the null). */
static void swap_page_name(unsigned char page, char *out) {
	out[0] = 'E';
	out[1] = 'D';
	out[2] = 'I';
	out[3] = 'T';
	out[4] = 'P';
	out[5] = '0' + (page / 10);
	out[6] = '0' + (page % 10);
	out[7] = '.';
	out[8] = '$';
	out[9] = '$';
	out[10] = '$';
	out[11] = '\0';
}

/* Writes the in-memory page buffer to its own swap file (EDITPxx.$$$) as
 * PAGE_RECORDS whole 128-byte records - a raw dump of lines[][]'s own
 * memory layout, not text, so swap_page_in() can read it straight back
 * into the same shape with no re-parsing. Deletes any previous version of
 * that page's file first (same delete-then-create idiom save_file() uses
 * for the real destination file) - recreating the file whole is the only
 * way to replace a page already on disk, since BDOS's own
 * bdos_write_record() only ever appends (see this file's own top comment).
 * Returns 0 if the create or any write failed (directory or disk full),
 * 1 on success. */
static unsigned char swap_page_out(unsigned char page) {
	char name[12];
	unsigned char *buf = (unsigned char *) lines;
	unsigned int i;

	swap_page_name(page, name);
	bios_set_buffer(name);
	bdos_delete_file();
	bios_set_buffer(name);
	if (!bdos_create_file()) {
		return 0;
	}
	for (i = 0; i < PAGE_RECORDS; i++) {
		bios_set_buffer(buf + (unsigned int) i * 128);
		if (!bdos_write_record()) {
			return 0;
		}
	}
	page_modified = 0;
	return 1;
}

/* Reads page's own swap file straight back into the in-memory buffer,
 * record for record - the exact reverse of swap_page_out(). Returns 0 if
 * the page's file isn't there at all (nothing should ever call this for a
 * page swap_page_out() hasn't already written, but failing closed rather
 * than reading uninitialized/stale memory content is cheap insurance). */
static unsigned char swap_page_in(unsigned char page) {
	char name[12];
	unsigned char *buf = (unsigned char *) lines;
	unsigned int i;

	swap_page_name(page, name);
	bios_set_buffer(name);
	if (!bdos_find_file()) {
		return 0;
	}
	for (i = 0; i < PAGE_RECORDS; i++) {
		bios_set_buffer(buf + (unsigned int) i * 128);
		if (!bdos_read_record()) {
			return 0;
		}
	}
	page_modified = 0;
	return 1;
}

/* Deletes every possible swap-page file, whether or not it actually exists
 * (bdos_delete_file() returning 0 for "wasn't there" is simply ignored) -
 * called once at startup to clear out anything a previous, uncleanly-ended
 * session left behind, since swap files otherwise only ever get deleted
 * (then immediately recreated) by swap_page_out() itself. */
static void cleanup_swap_files(void) {
	unsigned char page;
	char name[12];

	for (page = 0; page < MAX_PAGES; page++) {
		swap_page_name(page, name);
		bios_set_buffer(name);
		bdos_delete_file();
	}
}

/* Appends s onto buf at len (bounded by BIOS_SCREEN_COLS), returning the
 * new length - used to build draw_status()'s whole line in one local
 * buffer before it ever touches the screen, so the single write-then-pad
 * pass below can pad exactly the real leftover tail instead of guessing. */
static unsigned char append_str(char *buf, unsigned char len, const char *s) {
	while (*s != '\0' && len < BIOS_SCREEN_COLS) {
		buf[len++] = *s++;
	}
	return len;
}

static unsigned char append_decimal(char *buf, unsigned char len, unsigned int value) {
	char digits[5];
	unsigned char count = 0;

	if (value == 0) {
		if (len < BIOS_SCREEN_COLS) {
			buf[len++] = '0';
		}
		return len;
	}
	while (value > 0) {
		digits[count++] = '0' + (value % 10);
		value /= 10;
	}
	while (count > 0 && len < BIOS_SCREEN_COLS) {
		buf[len++] = digits[--count];
	}
	return len;
}

/* Writes text (len bytes) starting at (row, 0), then pads whatever's left
 * of the row with spaces - same visual result as clearing the row first
 * and writing into it, but without ever blanking the text itself: clearing
 * first means there's a real window, however brief, where the row holds
 * nothing but spaces - and VideoController's periodic repaint (not driven
 * by individual writes) can land exactly there and show it as a one-frame
 * blank flash. Writing the real content first and only padding the
 * (usually already-blank) leftover tail keeps that window off the part
 * actually being looked at. */
static void draw_text_row(unsigned char row, const char *text, unsigned char len) {
	unsigned char i;
	unsigned char limit = BIOS_SCREEN_COLS;

	/* Same one-column-short cap as bios_clear_eol() (bios_util.c) and for
	 * the same reason: filling the screen's absolute last cell through
	 * bios_putch() triggers DO_PUTCH's auto-wrap scroll, which this
	 * STATUS_Y row (the only one that's also BIOS_SCREEN_ROWS-1) hits on
	 * every single redraw otherwise - scrolling the whole screen on what
	 * was meant to be a plain status-line update. */
	if (row == BIOS_SCREEN_ROWS - 1) {
		limit = BIOS_SCREEN_COLS - 1;
	}

	if (row == STATUS_Y) {
		status_len = STATUS_UNKNOWN;
	}

	bios_set_x(0);
	bios_gotoxy(row);
	for (i = 0; i < len && i < limit; i++) {
		bios_putch(text[i]);
	}
	for (; i < limit; i++) {
		bios_putch(' ');
	}
}

static void status_msg(const char *msg) {
	unsigned char len = 0;

	while (msg[len] != '\0' && len < BIOS_SCREEN_COLS) {
		len++;
	}
	draw_text_row(STATUS_Y, msg, len);
	status_pending = 1;
}

/* Rewrites just the span of the status row between the first and last
 * characters that differ from what is already there. */
static void draw_status_changes(const char *buf, unsigned char len) {
	unsigned char end = len > status_len ? len : status_len;
	unsigned char first = BIOS_SCREEN_COLS;
	unsigned char last = 0;
	unsigned char i;

	if (end > BIOS_SCREEN_COLS - 1) {
		end = BIOS_SCREEN_COLS - 1;	/* see draw_text_row() */
	}
	for (i = 0; i < end; i++) {
		if ((i < len ? buf[i] : ' ') != (i < status_len ? status_shown[i] : ' ')) {
			if (first == BIOS_SCREEN_COLS) {
				first = i;
			}
			last = i;
		}
	}
	if (first == BIOS_SCREEN_COLS) {
		return;
	}
	bios_set_x(first);
	bios_gotoxy(STATUS_Y);
	for (i = first; i <= last; i++) {
		bios_putch(i < len ? buf[i] : ' ');
	}
}

static void draw_status(void) {
	char buf[BIOS_SCREEN_COLS];
	unsigned char len = 0;
	const char *name;
	unsigned char i;

	if (status_pending) {
		status_pending = 0;
		return;
	}

	name = has_name ? cur_name : "Untitled";
	for (i = 0; name[i] != '\0' && len < BIOS_SCREEN_COLS; i++) {
		buf[len++] = name[i];
	}
	len = append_str(buf, len, "  L:");
	len = append_decimal(buf, len, cur_line + 1);
	len = append_str(buf, len, " C:");
	len = append_decimal(buf, len, cur_col + 1);
	if (total_pages > 1) {
		len = append_str(buf, len, " P:");
		len = append_decimal(buf, len, current_page + 1);
		len = append_str(buf, len, "/");
		len = append_decimal(buf, len, total_pages);
	}
	if (status_len == STATUS_UNKNOWN) {
		draw_text_row(STATUS_Y, buf, len);
	} else {
		draw_status_changes(buf, len);
	}
	for (i = 0; i < len; i++) {
		status_shown[i] = buf[i];
	}
	status_len = len;
}

/* Redraws one viewport row (screen_row, 0-based within the viewport) with
 * logical line l's content, or blank if l is past the end of the buffer. */
static void draw_row(unsigned char screen_row, unsigned char l) {
	unsigned char n = (l < line_count) ? line_len(l) : 0;

	draw_text_row(VIEW_Y + screen_row, (const char *) lines[l], n);
}

/* Parks the hardware cursor at the screen position matching cur_line/
 * cur_col - scroll_to_caret() having already run guarantees cur_line falls
 * within [view_top, view_top + VIEW_H), so this never needs bounds-checking
 * of its own. Doesn't touch row content at all - the common case for a
 * plain cursor move with nothing else changed. */
static void position_cursor(void) {
	bios_set_x(cur_col);
	bios_gotoxy(VIEW_Y + (cur_line - view_top));
}

static void draw_view(void) {
	unsigned char row;

	for (row = 0; row < VIEW_H; row++) {
		draw_row(row, view_top + row);
	}
	position_cursor();
}

/* Sends the current row from edit_col on. The main loop parks the cursor. */
static void draw_current_row(void) {
	unsigned char len = line_len(cur_line);
	unsigned char i;

	/* A tab or other control character (possible in a loaded file) makes
	 * screen columns differ from buffer columns - repaint the whole row. */
	for (i = 0; i < len; i++) {
		if (lines[cur_line][i] < ' ') {
			draw_row(cur_line - view_top, cur_line);
			return;
		}
	}

	bios_set_x(edit_col);
	bios_gotoxy(VIEW_Y + (cur_line - view_top));
	for (i = edit_col; i < len; i++) {
		bios_putch(lines[cur_line][i]);
	}
	if (edit_erase) {
		bios_putch(' ');
	}
}

/* Keeps the cursor's logical line within the viewport by sliding view_top -
 * no wrap segments to account for (unlike the original), since one logical
 * line is always exactly one screen row here. */
static void scroll_to_caret(void) {
	if (cur_line < view_top) {
		view_top = cur_line;
	} else if (cur_line >= view_top + VIEW_H) {
		view_top = cur_line - VIEW_H + 1;
	}
}

static void clamp_col(void) {
	unsigned char len = line_len(cur_line);
	if (cur_col > len) {
		cur_col = len;
	}
}

static void move_left(void) {
	if (cur_col > 0) {
		cur_col--;
	} else if (cur_line > 0) {
		cur_line--;
		cur_col = line_len(cur_line);
	}
}

static void move_right(void) {
	unsigned char len = line_len(cur_line);
	if (cur_col < len) {
		cur_col++;
	} else if (cur_line + 1 < line_count) {
		cur_line++;
		cur_col = 0;
	}
}

static void move_up(void) {
	if (cur_line > 0) {
		cur_line--;
		clamp_col();
	}
}

static void move_down(void) {
	if (cur_line + 1 < line_count) {
		cur_line++;
		clamp_col();
	}
}

static void insert_char(unsigned char ch) {
	unsigned char len = line_len(cur_line);
	unsigned char i;

	if (len >= MAX_COLS) {
		return;
	}
	for (i = len + 1; i > cur_col; i--) {
		lines[cur_line][i] = lines[cur_line][i - 1];
	}
	lines[cur_line][cur_col] = ch;
	cur_col++;
}

/* Returns 1 if a cross-line join happened - every line below the join point
 * shifts up, so the caller needs a full viewport redraw, not just the one
 * row a same-line delete (0) would need. */
static unsigned char backspace_char(void) {
	unsigned char len = line_len(cur_line);
	unsigned char i, prev_len;

	if (cur_col == 0) {
		if (cur_line == 0) {
			return 0;
		}
		prev_len = line_len(cur_line - 1);
		if (prev_len + len > MAX_COLS) {
			return 0;
		}
		for (i = 0; i <= len; i++) {
			lines[cur_line - 1][prev_len + i] = lines[cur_line][i];
		}
		for (i = cur_line; i + 1 < line_count; i++) {
			copy_line(i, i + 1);
		}
		line_count--;
		cur_line--;
		cur_col = prev_len;
		return 1;
	}

	for (i = cur_col - 1; i < len; i++) {
		lines[cur_line][i] = lines[cur_line][i + 1];
	}
	cur_col--;
	return 0;
}

/* Shared tail of split_line() below: shifts lines[cur_line+1..line_count-1]
 * down by one, splits cur_line's content at cur_col into the freed slot,
 * and advances cur_line/cur_col onto it. Callers growing past PAGE_LINES
 * already decremented line_count first, so the shift's upper bound (and so
 * the highest index it ever writes) is still within lines[][]'s real
 * bounds. */
static void insert_split_line(unsigned char len) {
	unsigned char i;

	for (i = line_count; i > cur_line + 1; i--) {
		copy_line(i, i - 1);
	}
	line_count++;
	for (i = cur_col; i <= len; i++) {
		lines[cur_line + 1][i - cur_col] = lines[cur_line][i];
	}
	lines[cur_line][cur_col] = '\0';
	cur_line++;
	cur_col = 0;
}

/* Enter key. The common room-available case is the plain insert_split_line()
 * call in the final else below - everything above it only runs once the
 * current page is already full (PAGE_LINES lines). Refuses only when truly
 * out of room everywhere: at the page ceiling (MAX_PAGES) AND the file's
 * actual last page is also completely full - every other full page has
 * somewhere to send its own overflow, even if that somewhere is several
 * pages further on.
 *
 * Splits into two distinct cases depending on whether cur_line is the
 * current page's own last line (PAGE_LINES - 1) or not:
 *   - Not the last line: there's a real tail below cur_line, and a normal
 *     insert would push the page's actual last line out past PAGE_LINES -
 *     save that line first, then insert one line short of full so
 *     insert_split_line()'s freed slot exactly refills. The cursor stays
 *     on the current page.
 *   - The last line itself: there's no tail to push out, so the split's
 *     own second half (everything from cur_col onward) IS what overflows -
 *     this page's last line just truncates in place (there's no
 *     [PAGE_LINES] slot it could insert into), and the cursor moves onto
 *     the very next page, matching where a real editor would land after
 *     splitting the very end of a buffer.
 *
 * Either way, whatever overflows becomes the carry this function ripples
 * forward: it always becomes the very next page's own new first line,
 * shifting that page's existing content down by one - and if THAT page is
 * also completely full (true of every page but the last, by load_file()'s
 * own invariant), its own last line becomes the new carry for the page
 * after it, and so on, until some page actually has room, or the chain
 * runs off the end and gets a brand new page of its own. Only the FIRST
 * page the carry touches (current_page + 1) is where the user's own new
 * content actually lands - every page beyond that just reshuffles other,
 * pre-existing lines, which is why the cursor only ever needs to consider
 * current_page + 1, never how far the cascade went past it. */
static void split_line(void) {
	unsigned char len = line_len(cur_line);
	unsigned char i;
	unsigned char carry[MAX_COLS + 1];
	unsigned char next_carry[MAX_COLS + 1];
	unsigned char growing = 0;
	unsigned char move_to_next_page = 0;
	unsigned char target;

	if (line_count >= PAGE_LINES) {
		if (total_pages >= MAX_PAGES && page_line_count[total_pages - 1] >= PAGE_LINES) {
			return;
		}
		growing = 1;

		if (cur_line == PAGE_LINES - 1) {
			i = cur_col;
			do {
				carry[i - cur_col] = lines[cur_line][i];
			} while (lines[cur_line][i++] != '\0');
			lines[cur_line][cur_col] = '\0';
			move_to_next_page = 1;
		} else {
			i = 0;
			do {
				carry[i] = lines[PAGE_LINES - 1][i];
			} while (carry[i++] != '\0');
			line_count--;
			insert_split_line(len);
		}
	} else {
		insert_split_line(len);
	}

	if (!growing) {
		return;
	}

	/* line_count is back at PAGE_LINES (still full) either way - flush this
	 * page, then ripple carry forward through every subsequent full page
	 * until it lands somewhere with room. */
	page_line_count[current_page] = line_count;
	swap_page_out(current_page);

	target = current_page;
	for (;;) {
		target++;
		if (target >= total_pages) {
			/* Ran off the end - carry becomes a brand new page. */
			for (i = 0; i < PAGE_LINES; i++) {
				lines[i][0] = '\0';
			}
			i = 0;
			do {
				lines[0][i] = carry[i];
			} while (carry[i++] != '\0');
			page_line_count[target] = 1;
			swap_page_out(target);
			total_pages++;
			break;
		}

		swap_page_in(target);
		if (page_line_count[target] < PAGE_LINES) {
			/* Room here - carry becomes this page's new first line. */
			for (i = page_line_count[target]; i > 0; i--) {
				copy_line(i, i - 1);
			}
			i = 0;
			do {
				lines[0][i] = carry[i];
			} while (carry[i++] != '\0');
			page_line_count[target]++;
			swap_page_out(target);
			break;
		}

		/* Full too - its own last line becomes the next carry, and the
		 * current carry takes its place at the front. */
		i = 0;
		do {
			next_carry[i] = lines[PAGE_LINES - 1][i];
		} while (next_carry[i++] != '\0');
		for (i = PAGE_LINES - 1; i > 0; i--) {
			copy_line(i, i - 1);
		}
		i = 0;
		do {
			lines[0][i] = carry[i];
		} while (carry[i++] != '\0');
		swap_page_out(target);
		i = 0;
		do {
			carry[i] = next_carry[i];
		} while (next_carry[i++] != '\0');
	}

	if (move_to_next_page) {
		current_page++;
		swap_page_in(current_page);
		line_count = page_line_count[current_page];
		cur_line = 0;
		cur_col = 0;
		view_top = 0;
	} else {
		swap_page_in(current_page);
		line_count = page_line_count[current_page];
	}
}

/* Prompt at the status line, same shape as the original's prompt_input() -
 * ESC cancels (returns 0, *out untouched beyond out[0]=0), Enter accepts.
 * Backspace erases both the buffer and its on-screen echo. */
static unsigned char prompt_input(const char *prompt, char *out, unsigned char outmax) {
	unsigned char n = 0;
	unsigned char ch;
	unsigned char plen = 0;
	const char *p;

	for (p = prompt; *p != '\0'; p++) {
		plen++;
	}

	status_len = STATUS_UNKNOWN;
	bios_clear_eol(STATUS_Y, 0, BIOS_SCREEN_COLS);
	bios_putstr(prompt);
	out[0] = '\0';

	for (;;) {
		ch = bios_getch();
		if (ch == '\r' || ch == '\n') {
			break;
		}
		if (ch == 27) {
			out[0] = '\0';
			return 0;
		}
		if (ch == '\b' || ch == 0x7F) {
			if (n > 0) {
				n--;
				out[n] = '\0';
				bios_set_x(plen + n);
				bios_gotoxy(STATUS_Y);
				bios_putch(' ');
				bios_set_x(plen + n);
				bios_gotoxy(STATUS_Y);
			}
			continue;
		}
		if (ch >= ' ' && ch < 0x80 && n + 1 < outmax) {
			out[n++] = ch;
			out[n] = '\0';
			bios_putch(ch);
		}
	}
	return n > 0;
}

/* Resets the buffer, then fills it record-by-record from the file already
 * found by the caller's bdos_find_file() - same BDOS primitives cmd_type()
 * (ccp.c) reads through. Splits lines on CR, LF, or a CRLF/LFCR pair
 * (treating either pairing as one line break, not two) - this editor's own
 * save_file() always writes bare CR, matching real CP/M text files, but a
 * file authored elsewhere (this very source file, say, written on a Unix
 * host) may use bare LF, or CRLF. A record's unused tail (past the file's
 * real end) reads back as whatever padding was written there, usually
 * '\0' - skipped here same as it would need to be regardless of which
 * reader hit it first.
 *
 * A logical line longer than MAX_COLS gets hard-wrapped into an extra
 * logical line rather than having its tail silently dropped - there's no
 * soft-wrap rendering here (see this file's own top comment), so wrapping
 * is the only way to keep every byte without losing data. Once a page
 * fills up (PAGE_LINES lines), it's flushed to its own swap file
 * (swap_page_out()) and a fresh page starts collecting the rest, up to
 * MAX_PAGES - beyond that, the rest of the file is dropped (reported back
 * to the caller as a "truncated" result) rather than growing without
 * bound. Always ends with page 0 back in memory, even if the file needed
 * several pages, so editing starts at the true beginning regardless of
 * how many pages it took to read it all in.
 *
 * Returns 1 on a complete read, 0 if anything had to be dropped (MAX_PAGES
 * reached, or a mid-load swap_page_out() itself failed - disk/directory
 * full).
 *
 * A file whose content ends exactly on a PAGE_LINES boundary (the common
 * case of a standard single trailing newline landing there) doesn't get a
 * spurious trailing page for the phantom empty line that would otherwise
 * leave behind - see the l==0/col==0 check below. The exception is when
 * the line before it is blank: the phantom line is then kept, because
 * save_file() reads an empty last line as the final line break. */
static unsigned char load_file(void) {
	unsigned char record[128];
	unsigned char l, col, i, ch, last_ch;
	unsigned char pages_used, done, is_break;
	unsigned char last_len = 0;	/* length of the last completed line */

	for (l = 0; l < PAGE_LINES; l++) {
		lines[l][0] = '\0';
	}
	cur_line = 0;
	cur_col = 0;
	view_top = 0;

	l = 0;
	col = 0;
	last_ch = 0;
	pages_used = 0;
	done = 0;

	while (!done) {
		bios_set_buffer(record);
		if (!bdos_read_record()) {
			break;
		}
		for (i = 0; i < 128 && !done; i++) {
			ch = record[i];
			is_break = (ch == '\r' || ch == '\n') &&
					!((ch == '\n' && last_ch == '\r') ||
					  (ch == '\r' && last_ch == '\n'));

			if (is_break || (ch != '\0' && ch != '\r' && ch != '\n' && col >= MAX_COLS)) {
				lines[l][col] = '\0';
				last_len = col;
				l++;
				col = 0;
				if (l >= PAGE_LINES) {
					if (pages_used + 1 < MAX_PAGES && swap_page_out(pages_used)) {
						page_line_count[pages_used] = PAGE_LINES;
						pages_used++;
						for (l = 0; l < PAGE_LINES; l++) {
							lines[l][0] = '\0';
						}
						l = 0;
					} else {
						done = 1;
					}
				}
			}
			if (!is_break && !done && ch != '\0' && ch != '\r' && ch != '\n') {
				lines[l][col++] = ch;
				lines[l][col] = '\0';
			}
			last_ch = ch;
		}
	}

	if (l == 0 && col == 0 && pages_used > 0 && last_len != 0) {
		/* The file's very last byte was itself a line break that exactly
		 * filled the previous page - l got reset to 0 for a "next" page
		 * that never actually received any content (nothing left to read
		 * after it). There's no real trailing page here: undo the flush
		 * loop's own pages_used++ for it rather than counting a page that
		 * only ever held a phantom empty line - page_line_count[pages_used]
		 * (after the decrement) is already correctly PAGE_LINES, set by
		 * that same flush. lines[][] itself, though, is still the blanked
		 * buffer the flush reset it to - reload the real page's content
		 * the flush already wrote out, or the buffer would read back as
		 * all-empty despite line_count correctly saying PAGE_LINES. */
		pages_used--;
		swap_page_in(pages_used);
	} else {
		lines[l][col] = '\0';
		page_line_count[pages_used] = l + 1;
		if (pages_used > 0) {
			swap_page_out(pages_used);
		}
	}
	total_pages = pages_used + 1;
	current_page = pages_used;

	if (pages_used > 0) {
		swap_page_in(0);
		current_page = 0;
	}
	line_count = page_line_count[current_page];

	return !done;
}

static void cmd_open(void) {
	char name[NAME_LEN];
	unsigned char ok;

	if (!prompt_input("Open: ", name, NAME_LEN)) {
		status_msg("");
		return;
	}
	bios_set_buffer(name);
	if (!bdos_find_file()) {
		status_msg("Not found");
		return;
	}
	ok = load_file();
	copy_name(cur_name, name);
	has_name = 1;
	status_msg(ok ? "Loaded" : "Truncated - file too large");
	dirty = DIRTY_FULL;
}

/* Makes another page the one in memory. The current page's line count and
 * (possibly just-edited) content are stored first, so edits survive; if that
 * write fails nothing changes, since switching would lose them. */
static unsigned char change_page(unsigned char page) {
	page_line_count[current_page] = line_count;
	if (page_modified && !swap_page_out(current_page)) {
		status_msg("Disk full");
		return 0;
	}
	current_page = page;
	swap_page_in(current_page);
	line_count = page_line_count[current_page];
	return 1;
}

/* PgDn/PgUp move one screen (VIEW_H lines), crossing into the neighbouring
 * page only from its first or last screen. A screen never spans two pages,
 * so a page's last screen can be a short one. At either end of the file the
 * cursor just goes to the last or first line. */
static void page_down(void) {
	if (view_top + VIEW_H < line_count) {
		view_top += VIEW_H;
	} else if (current_page + 1 < total_pages) {
		if (!change_page(current_page + 1)) {
			return;
		}
		view_top = 0;
	} else {
		cur_line = line_count - 1;
		cur_col = 0;
		return;
	}
	cur_line = view_top;
	cur_col = 0;
	dirty = DIRTY_FULL;
}

static void page_up(void) {
	if (view_top > 0) {
		view_top = view_top > VIEW_H ? view_top - VIEW_H : 0;
	} else if (current_page > 0) {
		if (!change_page(current_page - 1)) {
			return;
		}
		view_top = line_count > VIEW_H ? line_count - VIEW_H : 0;
	} else {
		cur_line = 0;
		cur_col = 0;
		return;
	}
	cur_line = view_top;
	cur_col = 0;
	dirty = DIRTY_FULL;
}

/* Writes every line of every page back out as 128-byte BDOS records,
 * CR-terminated per line (matching load_file()'s own split-on-line-break
 * convention - always bare CR here, matching real CP/M text files
 * regardless of whatever the source file originally used) - deletes any
 * existing file under the same name first (bdos_create_file() alone fails
 * if the name already exists; ignoring delete's result is fine, since 0
 * just means there was nothing to delete yet).
 *
 * For the common total_pages == 1 case, this never touches the swap-file
 * machinery at all - same zero-extra-disk-I/O property load_file() keeps
 * for a file that fits in one page. Otherwise: flushes the current page
 * first (its latest edits only exist in RAM until a page turn or this
 * flush writes them to its own swap slot), then walks every page in order
 * via swap_page_in(), restoring whichever page the user was actually
 * looking at back into memory before returning - Save should never
 * silently leave the view on a different page than where it found it. */
static void save_file(void) {
	unsigned char record[128];
	unsigned char l, i, col, len, p, orig_page;
	unsigned char paging = (total_pages > 1);

	orig_page = current_page;
	/* line_count is the only authoritative count for whichever page is
	 * actually in memory right now - page_line_count[orig_page] is either
	 * stale (edits since the last load/page-turn changed line_count but
	 * not this array) or, for a buffer that was typed from scratch and
	 * never ran through load_file() at all, still its static-zero default.
	 * Either way, the per-page loop below needs the real figure before it
	 * reads page_line_count[orig_page] back out of this same array. */
	page_line_count[orig_page] = line_count;
	/* Must happen before bdos_create_file() below, never after: both it
	 * and bdos_create_file() share one global "currently being written"
	 * FCB (write_entry - see bdos.c), so calling bdos_create_file() again
	 * for a swap file after cur_name's own create would silently redirect
	 * every content write below into that swap file's entry instead of
	 * cur_name's. Nothing from here through the end of this function
	 * calls bdos_create_file() again - swap_page_in() (used throughout the
	 * loop below) only ever finds/reads, a separate FCB bdos.c keeps
	 * entirely apart from write_entry for exactly this reason. */
	if (paging) {
		if (page_modified) {
			swap_page_out(orig_page);
		}
	}

	bios_set_buffer(cur_name);
	bdos_delete_file();
	bios_set_buffer(cur_name);
	if (!bdos_create_file()) {
		status_msg("Cannot create");
		return;
	}

	col = 0;
	for (p = 0; p < total_pages; p++) {
		if (paging) {
			swap_page_in(p);
		}
		for (l = 0; l < page_line_count[p]; l++) {
			len = line_len(l);
			for (i = 0; i < len; i++) {
				record[col++] = lines[l][i];
				if (col == 128) {
					bios_set_buffer(record);
					if (!bdos_write_record()) {
						status_msg("Disk full");
						if (paging) {
							swap_page_in(orig_page);
						}
						return;
					}
					col = 0;
				}
			}
			/* An empty last line is how the buffer shows that the file
			 * ends with a line break, already written above - another one
			 * would add a blank line on every save. */
			if (len == 0 && p == total_pages - 1 && l == page_line_count[p] - 1) {
				break;
			}
			record[col++] = '\r';
			if (col == 128) {
				bios_set_buffer(record);
				if (!bdos_write_record()) {
					status_msg("Disk full");
					if (paging) {
						swap_page_in(orig_page);
					}
					return;
				}
				col = 0;
			}
		}
	}
	if (col > 0) {
		for (i = col; i < 128; i++) {
			record[i] = '\0';
		}
		bios_set_buffer(record);
		if (!bdos_write_record()) {
			status_msg("Disk full");
			if (paging) {
				swap_page_in(orig_page);
			}
			return;
		}
	}
	if (paging) {
		swap_page_in(orig_page);
		line_count = page_line_count[orig_page];
	}
	status_msg("Saved");
}

static void cmd_save(void) {
	char name[NAME_LEN];

	if (!has_name) {
		if (!prompt_input("Save as: ", name, NAME_LEN)) {
			status_msg("");
			return;
		}
		copy_name(cur_name, name);
		has_name = 1;
	}
	save_file();
}

static void handle_key(unsigned char k, unsigned char *quit_flag) {
	unsigned char old_col = cur_col;

	if (k == CTRL_X) {
		*quit_flag = 1;
		return;
	}
	if (k == CTRL_O) {
		cmd_open();
		return;
	}
	if (k == CTRL_W) {
		cmd_save();
		return;
	}
	if (k == KEY_UP) {
		move_up();
		return;
	}
	if (k == KEY_DOWN) {
		move_down();
		return;
	}
	if (k == KEY_LEFT) {
		move_left();
		return;
	}
	if (k == KEY_RIGHT) {
		move_right();
		return;
	}
	if (k == KEY_PAGE_DOWN) {
		page_down();
		return;
	}
	if (k == KEY_PAGE_UP) {
		page_up();
		return;
	}
	if (k == '\r' || k == '\n') {
		page_modified = 1;	/* split_line() may clear it again by saving */
		split_line();
		dirty = DIRTY_FULL;
		return;
	}
	if (k == '\b' || k == 0x7F) {
		if (backspace_char()) {
			page_modified = 1;
			dirty = DIRTY_FULL;
		} else if (cur_col != old_col) {
			dirty = DIRTY_LINE;
			edit_col = cur_col;
			edit_erase = 1;
			page_modified = 1;
		}
		return;
	}
	if (k >= ' ' && k < 0x80) {
		insert_char(k);
		if (cur_col != old_col) {	/* unchanged if the line is full */
			dirty = DIRTY_LINE;
			edit_col = old_col;
			edit_erase = 0;
			page_modified = 1;
		}
	}
}

int main(void) {
	unsigned char quit_flag = 0;
	unsigned char k;
	unsigned char old_top;

#ifdef __SDCC
	/* Z80-only: no monitor exists yet to have already done this before
	 * booting EDIT (unlike the 6502 side) - see bios.h's own comment on
	 * bios_video_init(). */
	bios_video_init();
#endif
	lines[0][0] = '\0';
	cleanup_swap_files();

	bios_clrscr();
	bios_set_x(0);
	bios_gotoxy(TITLE_Y);
	bios_putstr("^O Open  ^W Save  ^X Exit  PgUp/PgDn page");

	while (!quit_flag) {
		old_top = view_top;
		scroll_to_caret();
		if (view_top != old_top) {
			dirty = DIRTY_FULL;
		}

		if (dirty == DIRTY_FULL) {
			draw_view();
		} else if (dirty == DIRTY_LINE) {
			draw_current_row();
		}
		dirty = DIRTY_NONE;

		draw_status();
		// draw_status() (and, on the status_pending path, the status_msg()
		// call that set status_pending in the first place) writes through
		// bios_putch(), which always leaves the hardware cursor wherever
		// that write last landed - the status line itself, not the user's
		// actual edit position. Reposition it before waiting for the next
		// key, or the blinking cursor sits at the bottom of the screen
		// instead of where typing would actually go.
		position_cursor();
		k = bios_getch();
		handle_key(k, &quit_flag);
	}

	bios_clrscr();
	return 0;
}
