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
//   [catalog]        chlHeader, chlEntry[count], then the names and the code words of ALL cheats
//
// The in-game menu (ARM7 side) finds the catalog by its magic, flips the "enabled" byte of an
// entry and rebuilds the active region from the entries that are enabled.

#define CHL_MAGIC0 0x4C484343 // 'CCHL'
#define CHL_MAGIC1 0x3154534E // 'NST1'

#define CHL_FLAG_TRUNCATED 1  // Not every cheat of the game fit in the cheat area

typedef struct {
	u32 magic0;
	u32 magic1;
	u32 count;     // Number of entries
	u32 activeCap; // Size in bytes of the active region that sits right before this header
	u32 flags;
} chlHeader;

typedef struct {
	u32 nameOff;   // Offset of the NUL-terminated name, from the start of chlHeader
	u32 codeOff;   // Offset of the code words, from the start of chlHeader
	u16 words;     // Number of 32-bit code words
	u8 enabled;
	u8 reserved;
} chlEntry;

#endif // CHEAT_LIST_H
