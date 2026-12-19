#ifndef CHEAT_LIST_H
#define CHEAT_LIST_H

#include <nds/ndstypes.h>

// Custom build: in-game cheat list.
//
// The loader builds one file for the game, which nds-bootstrap copies into the cheat data
// area of the card engine (right after the cheat engine), exactly like cheatData.bin:
//
//   [active region]  activeCap bytes: code words of the cheats that are ON, then 0xCF000000
//                    (this is the only part the cheat engine ever executes)
//   [catalog]        chlHeader, chlEntry[count], then names, notes and the code words of ALL cheats
//
// The in-game menu (ARM7 side) finds the catalog by its magic, flips the "enabled" byte of an
// entry and rebuilds the active region from the entries that are enabled.
// Entries are in the order of usrcheat.dat: a folder entry comes right before the cheats inside it.

#define CHL_MAGIC0 0x4C484343 // 'CCHL'
#define CHL_MAGIC1 0x3254534E // 'NST2'

#define CHL_FLAG_TRUNCATED 1  // Not every cheat of the game fit in the cheat area
#define CHL_FLAG_NOTES_FILE 2 // The notes are in a file (the card engine's "manual" file), chlEntry.noteOff is
                              // the position in that file in units of 4 bytes, CHL_NOTE_NONE = no note
#define CHL_NOTE_NONE 0xFFFF

#define CHL_ROOT 0xFFFF       // chlEntry.parent of entries that are not inside a folder

#define CHL_ENTRY_FOLDER 1    // The entry is a folder (no code words)
#define CHL_ENTRY_ONE    2    // Folder only: at most one cheat inside it may be on

typedef struct {
	u32 magic0;
	u32 magic1;
	u32 count;     // Number of entries
	u32 activeCap; // Size in bytes of the active region that sits right before this header
	u32 flags;
} chlHeader;

typedef struct {
	u16 nameOff;   // Offset of the NUL-terminated name, from the start of chlHeader
	u16 noteOff;   // Offset of the NUL-terminated note (description), 0 = no note (see CHL_FLAG_NOTES_FILE)
	u16 codeOff;   // Offset of the code words, from the start of chlHeader
	u16 words;     // Number of 32-bit code words (0 for folders)
	u16 parent;    // Index of the folder this entry is in, CHL_ROOT if none
	u8 enabled;
	u8 flags;      // CHL_ENTRY_*
} chlEntry;

#endif // CHEAT_LIST_H
