#ifndef CHEAT_LIST_BUILDER_H
#define CHEAT_LIST_BUILDER_H

#include <nds/ndstypes.h>

// Custom build: builds the in-game cheat list file (see common/include/cheat_list.h) for a game,
// from TWiLight Menu++'s usrcheat.dat. usrcheat.dat is only ever read.
//
// romPath          the game's ROM
// usrcheatPath     TWiLight Menu++'s cheat database
// selectedFlagsOn  false: start with every cheat off (TWiLight Menu++ had none selected)
// outPath          where to write the result
// budget           maximum size in bytes of the file
//
// Returns the size of the file written, or 0 if nothing was written (the caller must then keep
// using the regular cheat file, so nothing changes).
u32 buildCheatListFile(const char* romPath, const char* usrcheatPath, bool selectedFlagsOn, const char* outPath, u32 budget);

#endif // CHEAT_LIST_BUILDER_H
