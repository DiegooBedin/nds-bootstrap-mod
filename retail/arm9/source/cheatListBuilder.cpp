// Custom build: builds the in-game cheat list file from TWiLight Menu++'s usrcheat.dat.
// The usrcheat.dat parsing follows TWiLight Menu++'s own cheat.cpp (GPL), but only reads.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include <algorithm>
#include <nds/ndstypes.h>

#include "cheat_list.h"
#include "cheatListBuilder.h"

namespace {

struct DatIndex {
	u32 gameCode;
	u32 crc32;
	u32 offsetLow;
	u32 offsetHigh;
};

struct Item {
	std::string name;
	std::string note;
	std::vector<u32> codes;
	bool enabled;
	bool folder;
	bool oneOnly;
	int parent; // Index of the folder it is in, -1 if none
	u32 notePos; // Position of the note in the notes file, in units of 4 bytes (CHL_NOTE_NONE = none)
};

u32 crc32calc(const u8* p, size_t len) {
	u32 crc = (u32)-1;
	while (len--) {
		crc ^= *p++;
		for (int i = 0; i < 8; ++i) {
			crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320 : 0);
		}
	}
	return crc;
}

size_t align4(size_t v) {
	return (v + 3) & ~(size_t)3;
}

// Finds the record of this game in usrcheat.dat
bool findBlock(FILE* dat, u32 gameCode, u32 crc, long& pos, size_t& size) {
	pos = 0;
	size = 0;

	char header[12];
	if (fread(header, 1, 12, dat) != 12 || memcmp(header, "R4 CheatCode", 12) != 0) {
		return false;
	}

	fseek(dat, 0, SEEK_END);
	const long fileSize = ftell(dat);

	const size_t chunk = 256;
	std::vector<DatIndex> idx(chunk);
	long filePos = 0x100;
	bool found = false;
	long start = 0;

	for (u32 guard = 0; guard < 1000; guard++) {
		fseek(dat, filePos, SEEK_SET);
		const size_t got = fread(idx.data(), sizeof(DatIndex), chunk, dat);
		if (got == 0) {
			break;
		}
		for (size_t i = 0; i < got; i++) {
			const DatIndex& cur = idx[i];
			if (found) {
				// This entry follows the one we want: it tells where the record ends
				const long end = cur.offsetLow ? (long)cur.offsetLow : fileSize;
				if (end <= start) {
					return false;
				}
				pos = start;
				size = (size_t)(end - start);
				return true;
			}
			if (cur.offsetLow == 0) {
				return false; // End of the index
			}
			if (cur.gameCode == gameCode && cur.crc32 == crc) {
				found = true;
				start = (long)cur.offsetLow;
			}
		}
		filePos += (long)(got * sizeof(DatIndex));
	}

	if (found && fileSize > start) {
		pos = start;
		size = (size_t)(fileSize - start);
		return true;
	}
	return false;
}

std::string cleanText(const std::string& in) {
	std::string out = in;
	for (size_t i = 0; i < out.size(); i++) {
		const unsigned char c = (unsigned char)out[i];
		if (c < 0x20) {
			out[i] = ' ';
		} else if (c >= 0x7F) {
			out[i] = '?';
		}
	}
	return out;
}

bool parseBlock(const std::vector<u8>& buf, size_t dataSize, bool selectedFlagsOn, std::vector<Item>& items) {
	const char* base = (const char*)buf.data();
	const size_t total = buf.size(); // dataSize + 8 zero bytes, so strings are always terminated

	auto rd32 = [&](size_t off, u32& v) -> bool {
		if (off + 4 > dataSize) {
			return false;
		}
		memcpy(&v, base + off, 4);
		return true;
	};
	auto len = [&](size_t off) -> size_t {
		return (off < total) ? strnlen(base + off, total - off) : 0;
	};

	const size_t titleLen = len(0);
	size_t pos = (titleLen + 4) & ~(size_t)3;

	u32 word = 0;
	if (!rd32(pos, word)) {
		return false;
	}
	const u32 cheatCount = word & 0x0fffffff;
	pos += 9 * 4;

	u32 cc = 0;
	while (cc < cheatCount && pos < dataSize) {
		u32 folderCount = 1;
		bool oneOnly = false;
		int folderIndex = -1;

		u32 head = 0;
		if (!rd32(pos, head)) {
			break;
		}
		if ((head >> 28) & 1) {
			// Folder
			if ((head >> 24) == 0x11) {
				oneOnly = true;
			}
			folderCount = head & 0x00ffffff;
			const size_t nameOff = pos + 4;
			const size_t noteOff = nameOff + len(nameOff) + 1;

			Item folder;
			folder.name = cleanText(std::string(base + nameOff, len(nameOff)));
			if (folder.name.size() > 63) folder.name.resize(63);
			folder.note = cleanText(std::string(base + noteOff, len(noteOff)));
			if (folder.note.size() > 511) folder.note.resize(511);
			folder.notePos = CHL_NOTE_NONE;
			folder.enabled = false;
			folder.folder = true;
			folder.oneOnly = oneOnly;
			folder.parent = -1;
			folderIndex = (int)items.size();
			items.push_back(folder);

			pos = align4(noteOff + len(noteOff) + 1);
			cc++;
		}

		bool selectValue = true;
		for (u32 i = 0; i < folderCount; i++) {
			u32 w0 = 0;
			if (!rd32(pos, w0)) {
				return !items.empty();
			}
			const size_t nameOff = pos + 4;
			const size_t noteOff = nameOff + len(nameOff) + 1;
			const size_t dataOff = align4(noteOff + len(noteOff) + 1);

			u32 words = 0;
			if (!rd32(dataOff, words)) {
				return !items.empty();
			}
			if (words > 0 && words <= 0x800 && dataOff + 4 + (size_t)words * 4 <= dataSize) {
				Item item;
				item.name = cleanText(std::string(base + nameOff, len(nameOff)));
				if (item.name.size() > 63) item.name.resize(63);
				item.note = cleanText(std::string(base + noteOff, len(noteOff)));
				if (item.note.size() > 511) item.note.resize(511);
				item.notePos = CHL_NOTE_NONE;
				item.enabled = selectedFlagsOn && ((w0 & 0xff000000) != 0) && selectValue;
				item.folder = false;
				item.oneOnly = false;
				item.parent = folderIndex;
				if ((w0 & 0xff000000) && oneOnly) {
					selectValue = false;
				}
				item.codes.resize(words);
				memcpy(item.codes.data(), base + dataOff + 4, (size_t)words * 4);
				items.push_back(item);
			}
			cc++;
			pos += (size_t)((w0 & 0x00ffffff) + 1) * 4;
		}
	}
	return !items.empty();
}

// Removes one entry, keeping the folder references of the others right
void eraseItem(std::vector<Item>& items, size_t k) {
	items.erase(items.begin() + k);
	for (size_t i = 0; i < items.size(); i++) {
		if (items[i].parent > (int)k) {
			items[i].parent--;
		}
	}
}

bool hasChildren(const std::vector<Item>& items, size_t folder) {
	for (size_t i = folder + 1; i < items.size(); i++) {
		if (items[i].parent == (int)folder) {
			return true;
		}
	}
	return false;
}

void pruneEmptyFolders(std::vector<Item>& items) {
	for (int i = (int)items.size() - 1; i >= 0; i--) {
		if (items[i].folder && !hasChildren(items, (size_t)i)) {
			eraseItem(items, (size_t)i);
		}
	}
}

// Computes the size of the catalog (S) and of the active region (A). True if it all fits in `budget`.
bool layout(const std::vector<Item>& items, size_t noteLimit, bool notesInFile, size_t budget, size_t& S, size_t& A) {
	size_t allWords = 0, enabledWords = 0;
	S = sizeof(chlHeader) + sizeof(chlEntry) * items.size();
	for (size_t i = 0; i < items.size(); i++) {
		S += align4(items[i].name.size() + 1);
		const size_t noteLen = notesInFile ? 0 : std::min(items[i].note.size(), noteLimit);
		if (noteLen) {
			S += align4(noteLen + 1);
		}
		S += items[i].codes.size() * 4;
		allWords += items[i].codes.size();
		if (items[i].enabled) {
			enabledWords += items[i].codes.size();
		}
	}
	const size_t maxA = allWords * 4 + 8; // Room for every cheat on at once
	const size_t avail = (budget > S) ? (budget - S) : 0;
	A = std::min(maxA, avail) & ~(size_t)3;
	// Room for what starts ON plus some more to switch cheats on later
	const size_t need = std::min(maxA, enabledWords * 4 + 8 + 0x200);
	return A >= need;
}

} // namespace

u32 buildCheatListFile(const char* romPath, const char* usrcheatPath, bool selectedFlagsOn, const char* outPath, u32 budget, const char* notesPath) {
	// Same identification TWiLight Menu++ uses: game code + CRC32 of the first 0x200 bytes of the ROM
	u8 header[0x200];
	FILE* rom = fopen(romPath, "rb");
	if (!rom) {
		return 0;
	}
	const size_t headerRead = fread(header, 1, sizeof(header), rom);
	fclose(rom);
	if (headerRead != sizeof(header)) {
		return 0;
	}
	const u32 crc = crc32calc(header, sizeof(header));
	u32 gameCode;
	memcpy(&gameCode, header + 12, 4);

	FILE* dat = fopen(usrcheatPath, "rb");
	if (!dat) {
		return 0;
	}
	long dataPos = 0;
	size_t dataSize = 0;
	std::vector<u8> buf;
	bool ok = findBlock(dat, gameCode, crc, dataPos, dataSize);
	if (ok && dataSize > 0 && dataSize <= 0x100000) {
		buf.assign(dataSize + 8, 0);
		fseek(dat, dataPos, SEEK_SET);
		ok = (fread(buf.data(), 1, dataSize, dat) == dataSize);
	} else {
		ok = false;
	}
	fclose(dat);
	if (!ok) {
		return 0;
	}

	std::vector<Item> items;
	if (!parseBlock(buf, dataSize, selectedFlagsOn, items)) {
		return 0;
	}
	pruneEmptyFolders(items);
	if (items.empty()) {
		return 0;
	}

	// Notes: if there is a place for a notes file, the full notes go there (the card engine reads them
	// when needed) and take no room in the cheat area. Otherwise they are squeezed into the area.
	bool notesInFile = false;
	if (notesPath) {
		std::vector<u8> notes;
		for (size_t i = 0; i < items.size() && notes.size() < 0x3F000; i++) {
			if (!items[i].note.empty()) {
				items[i].notePos = (u32)(notes.size() / 4);
				notes.insert(notes.end(), items[i].note.begin(), items[i].note.end());
				notes.push_back(0);
				while (notes.size() % 4) {
					notes.push_back(0);
				}
			}
		}
		notes.insert(notes.end(), 0x400, 0); // The card engine always reads 512 bytes
		FILE* nf = fopen(notesPath, "wb");
		if (nf) {
			notesInFile = (fwrite(notes.data(), 1, notes.size(), nf) == notes.size());
			fclose(nf);
			if (!notesInFile) {
				remove(notesPath);
			}
		}
	}

	// Make everything fit in `budget`: first by shortening the notes, then by dropping cheats
	// that are off from the end of the list.
	bool truncated = false;
	size_t S = 0, A = 0;
	size_t noteLimit = 0;
	bool fits = false;
	const size_t noteLimits[] = {254, 160, 120, 80, 48, 24};
	if (notesInFile) {
		fits = layout(items, 0, true, budget, S, A);
	}
	for (size_t i = 0; i < sizeof(noteLimits) / sizeof(noteLimits[0]) && !fits; i++) {
		noteLimit = noteLimits[i];
		fits = layout(items, noteLimit, false, budget, S, A);
	}
	while (!fits) {
		int drop = -1;
		for (int i = (int)items.size() - 1; i >= 0; i--) {
			if (!items[i].folder && !items[i].enabled) {
				drop = i;
				break;
			}
		}
		if (drop < 0) {
			return 0;
		}
		const int parent = items[drop].parent;
		eraseItem(items, (size_t)drop);
		if (parent >= 0 && !hasChildren(items, (size_t)parent)) {
			eraseItem(items, (size_t)parent);
		}
		truncated = true;
		if (items.empty()) {
			return 0;
		}
		fits = layout(items, noteLimit, notesInFile, budget, S, A);
	}

	std::vector<u8> out(A + S, 0);

	// Active region: the cheats that start ON, then the terminator
	u32* active = (u32*)out.data();
	size_t w = 0;
	for (size_t i = 0; i < items.size(); i++) {
		if (items[i].enabled) {
			for (size_t c = 0; c < items[i].codes.size(); c++) {
				active[w++] = items[i].codes[c];
			}
		}
	}
	active[w++] = 0xCF000000;

	// Catalog
	u8* cat = out.data() + A;
	chlHeader* h = (chlHeader*)cat;
	h->magic0 = CHL_MAGIC0;
	h->magic1 = CHL_MAGIC1;
	h->count = (u32)items.size();
	h->activeCap = (u32)A;
	h->flags = (truncated ? CHL_FLAG_TRUNCATED : 0) | (notesInFile ? CHL_FLAG_NOTES_FILE : 0);

	chlEntry* e = (chlEntry*)(cat + sizeof(chlHeader));
	size_t off = sizeof(chlHeader) + sizeof(chlEntry) * items.size();
	for (size_t i = 0; i < items.size(); i++) {
		e[i].nameOff = (u16)off;
		memcpy(cat + off, items[i].name.c_str(), items[i].name.size());
		off += align4(items[i].name.size() + 1);
	}
	for (size_t i = 0; i < items.size(); i++) {
		if (notesInFile) {
			e[i].noteOff = (items[i].notePos < CHL_NOTE_NONE) ? (u16)items[i].notePos : (u16)CHL_NOTE_NONE;
			continue;
		}
		const size_t noteLen = std::min(items[i].note.size(), noteLimit);
		if (noteLen) {
			e[i].noteOff = (u16)off;
			memcpy(cat + off, items[i].note.c_str(), noteLen);
			off += align4(noteLen + 1);
		} else {
			e[i].noteOff = 0;
		}
	}
	for (size_t i = 0; i < items.size(); i++) {
		e[i].codeOff = (u16)off;
		e[i].words = (u16)items[i].codes.size();
		e[i].parent = (items[i].parent >= 0) ? (u16)items[i].parent : (u16)CHL_ROOT;
		e[i].enabled = items[i].enabled ? 1 : 0;
		e[i].flags = (items[i].folder ? CHL_ENTRY_FOLDER : 0) | (items[i].oneOnly ? CHL_ENTRY_ONE : 0);
		memcpy(cat + off, items[i].codes.data(), items[i].codes.size() * 4);
		off += items[i].codes.size() * 4;
	}

	FILE* f = fopen(outPath, "wb");
	if (!f) {
		return 0;
	}
	const size_t written = fwrite(out.data(), 1, out.size(), f);
	fclose(f);
	if (written != out.size()) {
		remove(outPath);
		return 0;
	}
	return (u32)out.size();
}
