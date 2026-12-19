#include <nds/ndstypes.h>
#include <nds/ipc.h>
#include <nds/interrupts.h>
#include <nds/input.h>
#include <nds/arm7/audio.h>
#include <nds/arm7/clock.h>
#include <nds/arm7/i2c.h>
#include <time.h>

#include "igm_text.h"
#include "locations.h"
#include "cardengine.h"
#include "fpsAdjust.h"
#include "nds_header.h"
#include "tonccpy.h"

#define sleepMode BIT(17)

#define REG_EXTKEYINPUT (*(vuint16*)0x04000136)

extern u32 valueBits;
extern s32 mainScreen;
extern u8 consoleModel;

extern u32 cheatEngineAddr;

// Custom build: in-game cheat list (see cheat_list.h)
#include "cheat_list.h"

#ifndef TWLSDK // The DSi-mode engines have no room left for this
extern void readCheatNote(char* dst, u32 offset, u32 len);
// Finds the cheat catalog that the loader put in the cheat data area. NULL if there is none.
static chlHeader* chlFind(void) {
	if (*(u32*)cheatEngineAddr != 0x3E4) {
		return NULL; // Cheat engine was not loaded for this game
	}
	const u32* p = (const u32*)(cheatEngineAddr + 0x3E8);
	const u32* end = p + (0x4400 / 4);
	for (; p < end; p++) {
		if (p[0] == CHL_MAGIC0 && p[1] == CHL_MAGIC1) {
			chlHeader* h = (chlHeader*)p;
			if (h->count > 0 && h->count <= 1000 && h->activeCap <= 0x4000 && (u32)h - h->activeCap >= cheatEngineAddr + 0x3E8) {
				return h;
			}
			return NULL;
		}
	}
	return NULL;
}

static chlEntry* chlEntries(chlHeader* h) {
	return (chlEntry*)((u32)h + sizeof(chlHeader));
}

// Number of code words of all the cheats that are on
static u32 chlEnabledWords(chlHeader* h) {
	chlEntry* e = chlEntries(h);
	u32 sum = 0;
	for (u32 i = 0; i < h->count; i++) {
		if (e[i].enabled && !(e[i].flags & CHL_ENTRY_FOLDER)) {
			sum += e[i].words;
		}
	}
	return sum;
}

// Rebuilds the active region (the part the cheat engine runs) from the enabled entries.
// The caller has already checked that they fit.
static void chlRebuild(chlHeader* h) {
	chlEntry* e = chlEntries(h);
	u32* dst = (u32*)((u32)h - h->activeCap);

	for (u32 i = 0; i < h->count; i++) {
		if (!e[i].enabled || (e[i].flags & CHL_ENTRY_FOLDER)) {
			continue;
		}
		const u32* src = (const u32*)((u32)h + e[i].codeOff);
		for (u32 w = 0; w < e[i].words; w++) {
			*dst++ = src[w];
		}
	}
	*dst++ = 0xCF000000;
	*dst = 0;
}

#endif // !TWLSDK

extern vu32* volatile sharedAddr;
// extern bool returnToMenu;
extern int afterSwapTimer;

extern struct IgmText *igmText;

extern void reset(const bool downloadedSrl);
extern void dumpRam(void);
extern void returnToLoader(bool reboot);
extern void prepareScreenshot(void);
extern void saveScreenshot(void);
extern void prepareManual(void);
extern void readManual(int line);
extern void restorePreManual(void);
extern void saveMainScreenSetting(void);
extern void loadInGameMenu(void);
extern void unloadInGameMenu(void);

extern u16 biosRead16(u32 addr);

void biosRead(void* dst, const void* src, u32 len)
{
	u16* _dst = (u16*)dst;
	
	for (u32 i = 0; i < len; i+=2)
	{
		_dst[i>>1] = biosRead16(((u32)src) + i);
	}
}

volatile int timeTillStatusRefresh = 7;

void inGameMenu(void) {
	// returnToMenu = false;
	sharedAddr[4] = 0x554E454D; // 'MENU'
	const u32 errorBak = sharedAddr[0];
	IPC_SendSync(0x9);
	REG_MASTER_VOLUME = 0;
	int oldIME = enterCriticalSection();

	loadInGameMenu();

	int timeOut = 0;
	while (sharedAddr[5] != 0x59444552) { // 'REDY'
		while (REG_VCOUNT != 191) swiDelay(100);
		while (REG_VCOUNT == 191) swiDelay(100);

		timeOut++;
		if (timeOut == 60*2) {
			returnToLoader(true);
			timeOut = 0;
		}
	}

	if (sharedAddr[4] == 0x554E454D) {
		bool exitMenu = false;
		while (!exitMenu) {
			sharedAddr[5] = ~REG_KEYINPUT & 0x3FF;
			sharedAddr[5] |= ((~REG_EXTKEYINPUT & 0x3) << 10) | ((~REG_EXTKEYINPUT & 0xC0) << 6);
			if ((REG_EXTKEYINPUT & BIT(7)) && (valueBits & sleepMode) && (consoleModel < 2)) {
				// Save current power state.
				int power = readPowerManagement(PM_CONTROL_REG);
				// Set sleep LED. (Does not work)
				writePowerManagement(PM_CONTROL_REG, PM_LED_CONTROL(1));

				// Power down till we get our interrupt.
				swiSleep();

				while (REG_EXTKEYINPUT & BIT(7)) {
					//100ms
					swiDelay(838000);
				}

				// Restore power state.
				writePowerManagement(PM_CONTROL_REG, power);
			}
			timeTillStatusRefresh++;
			if (timeTillStatusRefresh >= 8) {
				timeTillStatusRefresh = 0;

				u8 brightness = i2cReadRegister(I2C_PM, 0x41);
				u32 pmControl = readPowerManagement(PM_CONTROL_REG);
				if(brightness && !(pmControl & 0xC)) { // Turn on backlights if SELECT+volume used
					pmControl |= 0xC;
					writePowerManagement(PM_CONTROL_REG, pmControl);
				}

				sharedAddr[6] = i2cReadRegister(I2C_PM, I2CREGPM_BATTERY); // Battery
				sharedAddr[6] |= (brightness + ((pmControl & 0xC) != 0)) << 8; // Brightness
				sharedAddr[6] |= i2cReadRegister(I2C_PM, I2CREGPM_VOL) << 16; // Volume

				RTCtime dstime;
				rtcGetTimeAndDate((uint8 *)&dstime);
				sharedAddr[7] = dstime.hours;
				sharedAddr[8] = dstime.minutes;
				sharedAddr[7] += 0x10000000; // Set time receive flag
			}

			while (REG_VCOUNT != 191) swiDelay(100);
			while (REG_VCOUNT == 191) swiDelay(100);

			switch (sharedAddr[4]) {
				/* case 0x54495845: // EXIT
					exitMenu = true;
					break; */
				case 0x54455352: // RSET
					exitMenu = true;
					timeTillStatusRefresh = 7;
					unloadInGameMenu();
					#ifdef TWLSDK
					i2cWriteRegister(0x4A, 0x12, 0x01);
					#endif
					reset(false);
					break;
				case 0x54495551: // QUIT
					unloadInGameMenu();
					returnToLoader(false);
					exitMenu = true;
					break;
				case 0x53435049: // IPCS
					mainScreen = sharedAddr[0];
					saveMainScreenSetting();
					afterSwapTimer = 0;
					break;
				case 0x41535046: // FPSA
					#ifndef TWLSDK
					extern fpsa_t sActiveFpsa;

					const u32 num = sharedAddr[0];
					if (num == 60000) {
						fpsa_stop(&sActiveFpsa);
					} else {
						fpsa_init(&sActiveFpsa);
						fpsa_setTargetFpsFraction(&sActiveFpsa, num, num >= 1000 ? 1001 : 1);
						fpsa_start(&sActiveFpsa);
					}
					#else
					sharedAddr[0] = 0xFFFFFFFF;
					#endif
					break;
				case 0x444D4152: // RAMD
					dumpRam();
					exitMenu = true;
					break;
				/* case 0x50455453: // STEP
					returnToMenu = true;
					exitMenu = true;
					break; */
				case 0x50505353: // SSPP
					prepareScreenshot();
					break;
				case 0x544F4853: // SHOT
					saveScreenshot();
					break;
				case 0x4E414D50: // PMAN
					prepareManual();
					break;
				case 0x554E414D: // MANU
					readManual(sharedAddr[0]);
					break;
				case 0x4E414D52: // RMAN
					restorePreManual();
					break;
				#ifndef TWLSDK
				case 0x534C4843: { // CHLS (custom build: list cheats)
					// In:  sharedAddr[0] = first row, sharedAddr[1] = ARM9 buffer (32 bytes per row),
					//      sharedAddr[2] = (folder << 16) | rows wanted (max 24); folder = CHL_ROOT for the top level
					// Out: sharedAddr[0] = rows in that folder, 0xFFFFFFFF if the game has no cheat list,
					//      sharedAddr[1] = flags (CHL_FLAG_*)
					// Row: char name[28]; u16 index; u8 kind (0 cheat, 1 folder); u8 enabled (folder: how many are on)
					chlHeader* h = chlFind();
					const u32 first = sharedAddr[0];
					u8* out = (u8*)sharedAddr[1];
					u32 n = sharedAddr[2] & 0xFFFF;
					const u16 folder = (u16)(sharedAddr[2] >> 16);
					if (!h) {
						sharedAddr[0] = 0xFFFFFFFF;
						sharedAddr[1] = 0;
						break;
					}
					if (n > 24) {
						n = 24;
					}
					if (((u32)out >> 24) != 0x02) {
						n = 0;
					}
					chlEntry* e = chlEntries(h);
					u32 total = 0;
					u32 filled = 0;
					for (u32 i = 0; i < h->count; i++) {
						if (e[i].parent != folder) {
							continue;
						}
						if (total >= first && filled < n) {
							u8* row = out + filled * 32;
							const char* name = (const char*)((u32)h + e[i].nameOff);
							u32 k = 0;
							for (; k < 27 && name[k]; k++) {
								row[k] = name[k];
							}
							for (; k < 28; k++) {
								row[k] = 0;
							}
							row[28] = (u8)i;
							row[29] = (u8)(i >> 8);
							if (e[i].flags & CHL_ENTRY_FOLDER) {
								u32 on = 0;
								for (u32 j = i + 1; j < h->count; j++) {
									if (e[j].parent == i && e[j].enabled) {
										on++;
									}
								}
								row[30] = 1;
								row[31] = (u8)(on > 255 ? 255 : on);
							} else {
								row[30] = 0;
								row[31] = e[i].enabled ? 1 : 0;
							}
							filled++;
						}
						total++;
					}
					sharedAddr[1] = h->flags;
					sharedAddr[0] = total;
					break;
				}
				case 0x57534843: { // CHSW (custom build: switch one cheat on/off)
					// In:  sharedAddr[0] = index of the cheat
					// Out: sharedAddr[0] = 0 (now off), 1 (now on), 2 (no room for it), 0xFFFFFFFF (error)
					chlHeader* h = chlFind();
					const u32 idx = sharedAddr[0];
					if (!h || idx >= h->count || (chlEntries(h)[idx].flags & CHL_ENTRY_FOLDER)) {
						sharedAddr[0] = 0xFFFFFFFF;
						break;
					}
					chlEntry* e = chlEntries(h);
					const u16 parent = e[idx].parent;
					const bool turnOn = !e[idx].enabled;
					const bool one = turnOn && parent != CHL_ROOT && (e[parent].flags & CHL_ENTRY_ONE);

					// Would the result fit? Check before changing anything.
					u32 words = chlEnabledWords(h);
					if (turnOn) {
						words += e[idx].words;
						if (one) {
							for (u32 i = 0; i < h->count; i++) {
								if (i != idx && e[i].parent == parent && e[i].enabled) {
									words -= e[i].words;
								}
							}
						}
					} else {
						words -= e[idx].words;
					}
					if (words + 2 > h->activeCap / 4) {
						sharedAddr[0] = 2;
						break;
					}

					if (one) {
						for (u32 i = 0; i < h->count; i++) {
							if (i != idx && e[i].parent == parent) {
								e[i].enabled = 0;
							}
						}
					}
					e[idx].enabled = turnOn ? 1 : 0;
					chlRebuild(h);
					sharedAddr[0] = e[idx].enabled;
					break;
				}
				case 0x544E4843: { // CHNT (custom build: full name and note of a cheat)
					// In:  sharedAddr[0] = index, sharedAddr[1] = ARM9 buffer of 576 bytes
					// Out: buffer = name (max 63 chars) + NUL at offset 0, note (max 511 chars) + NUL at offset 64
					chlHeader* h = chlFind();
					const u32 idx = sharedAddr[0];
					char* out = (char*)sharedAddr[1];
					if (h && idx < h->count && ((u32)out >> 24) == 0x02) {
						const chlEntry* e = &chlEntries(h)[idx];
						const char* name = (const char*)((u32)h + e->nameOff);
						u32 k = 0;
						for (; k < 63 && name[k]; k++) {
							out[k] = name[k];
						}
						out[k] = 0;
						out[64] = 0;
						if (h->flags & CHL_FLAG_NOTES_FILE) {
							if (e->noteOff != CHL_NOTE_NONE) {
								readCheatNote(out + 64, (u32)e->noteOff * 4, 512);
								out[64 + 511] = 0;
							}
						} else if (e->noteOff) {
							const char* note = (const char*)((u32)h + e->noteOff);
							u32 len = 0;
							for (; len < 511 && note[len]; len++) {
								out[64 + len] = note[len];
							}
							out[64 + len] = 0;
						}
					}
					break;
				}
				#endif // !TWLSDK
				case 0x524D4152: // RAMR
					u32* dst = (u32*)((u32)sharedAddr[0]);
					u32* src = (u32*)((u32)sharedAddr[1]);
					for (int i = 0; i < 0xC0/8; i++) {
						if ((u32)src >= 0x8000) {
							tonccpy(dst, src, 8);
						} else {
							biosRead(dst, src, 8);
						}
						dst++;
						dst++;
						src++;
						src++;
					}
					break;
				case 0x574D4152: // RAMW
					if (sharedAddr[1]+sharedAddr[2] >= 0x8000) {
						tonccpy((u8*)((u32)sharedAddr[1])+sharedAddr[2], (u8*)((u32)sharedAddr[0])+sharedAddr[2], 1);
					}
					break;
				case 0x4554494C: // LITE
					if(sharedAddr[0] == 0) {
						writePowerManagement(PM_CONTROL_REG, readPowerManagement(PM_CONTROL_REG) & ~0xC);
					} else {
						i2cWriteRegister(I2C_PM, 0x41, sharedAddr[0] - 1);
						writePowerManagement(PM_CONTROL_REG, readPowerManagement(PM_CONTROL_REG) | 0xC);
					}
					timeTillStatusRefresh = 7;
					break;
				case 0x554C4F56: // VOLU
					i2cWriteRegister(I2C_PM, I2CREGPM_VOL, sharedAddr[0]);
					timeTillStatusRefresh = 7;
					break;
				default:
					break;
			}

			if (sharedAddr[4] == 0x54495845) { // EXIT
				// returnToMenu = (sharedAddr[1]);
				exitMenu = true;
			} else if (!exitMenu) {
				sharedAddr[4] = 0x554E454D; // MENU
			}
		}
	}

	sharedAddr[0] = errorBak;
	sharedAddr[4] = 0;
	sharedAddr[7] -= 0x10000000; // Clear time receive flag
	timeTillStatusRefresh = 7;

	unloadInGameMenu();

	leaveCriticalSection(oldIME);
	REG_MASTER_VOLUME = 127;
}
