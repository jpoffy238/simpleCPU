; ca65 glue bridging C to BDOS's fixed-address jump table (see bdos.h for
; the C-facing API and bdos_jumptable.s for the ROM-side table these
; addresses point into). Simpler than bios_glue.s - every BDOS primitive
; takes its input (if any) via ADDRLO/ADDRHI, already staged by the caller's
; own bios_set_buffer() call, and returns its result (if any) directly in A,
; same as cc65's normal single-byte return convention - so there's no
; parameter to stage here at all, just a direct call-through.
;
; Link this alongside bios_glue.s into any program that wants to call BDOS
; (ccp.c, say) - BDOS.bin itself is a separate cl65 build and never links
; against this file.

BDOS_REWIND_DIR  = $A000
BDOS_NEXT_ENTRY  = $A003
BDOS_FIND_FILE   = $A006
BDOS_READ_RECORD = $A009
BDOS_DELETE_FILE = $A00C
BDOS_CREATE_FILE = $A00F
BDOS_WRITE_RECORD = $A012
BDOS_ENTRY_SIZE   = $A015
BDOS_RENAME_FILE  = $A018
BDOS_RUN_FILE     = $A01B
BDOS_FREE_BLOCKS  = $A01E
BDOS_SEEK          = $A021
BDOS_UPDATE_RECORD = $A024
BDOS_SAVE_FILE     = $A027
BDOS_LOAD_FILE     = $A02A

.export _bdos_rewind_dir, _bdos_next_entry, _bdos_find_file, _bdos_read_record
.export _bdos_delete_file, _bdos_create_file, _bdos_write_record
.export _bdos_entry_size, _bdos_rename_file, _bdos_run_file
.export _bdos_free_blocks, _bdos_seek, _bdos_update_record
.export _bdos_save_file, _bdos_load_file

.segment "CODE"

; void bdos_rewind_dir(void)
_bdos_rewind_dir:
	jmp BDOS_REWIND_DIR	; tail call - its own RTS returns to our caller

; unsigned char bdos_next_entry(void) - return value comes back in A
_bdos_next_entry:
	jmp BDOS_NEXT_ENTRY

; unsigned char bdos_find_file(void) - return value comes back in A
_bdos_find_file:
	jmp BDOS_FIND_FILE

; unsigned char bdos_read_record(void) - return value comes back in A
_bdos_read_record:
	jmp BDOS_READ_RECORD

; unsigned char bdos_delete_file(void) - return value comes back in A
_bdos_delete_file:
	jmp BDOS_DELETE_FILE

; unsigned char bdos_create_file(void) - return value comes back in A
_bdos_create_file:
	jmp BDOS_CREATE_FILE

; unsigned char bdos_write_record(void) - return value comes back in A
_bdos_write_record:
	jmp BDOS_WRITE_RECORD

; unsigned int bdos_entry_size(void) - return value comes back in A (low)/X (high)
_bdos_entry_size:
	jmp BDOS_ENTRY_SIZE

; unsigned char bdos_rename_file(void) - return value comes back in A
_bdos_rename_file:
	jmp BDOS_RENAME_FILE

; unsigned char bdos_run_file(void) - return value comes back in A. Only
; ever returns at all if the named file wasn't found - see bdos.c's comment.
_bdos_run_file:
	jmp BDOS_RUN_FILE

; unsigned int bdos_free_blocks(void) - return value comes back in A (low)/X (high)
_bdos_free_blocks:
	jmp BDOS_FREE_BLOCKS

; unsigned char bdos_seek(unsigned int record) - record arrives in A (low)/
; X (high), cc65's fastcall, and passes straight through
_bdos_seek:
	jmp BDOS_SEEK

; unsigned char bdos_update_record(void) - return value comes back in A
_bdos_update_record:
	jmp BDOS_UPDATE_RECORD

; void bdos_save_file(void) / void bdos_load_file(void)
_bdos_save_file:
	jmp BDOS_SAVE_FILE

_bdos_load_file:
	jmp BDOS_LOAD_FILE
