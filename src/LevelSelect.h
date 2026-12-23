#pragma once
void Log(const char* fmt, ...);               // SmoothMainMenu.c
void LevelSelect_Init(int enabled, int key, int list);  // once the game code is decrypted
void LevelSelect_MenuTick(void);              // every pass of the main menu loop

// SmoothMainMenu.c
int CallsTarget(unsigned long site, unsigned long target);  // is there a call to target at site?
int PatchCall(unsigned long site, void* hook);
