#pragma once
void Log(const char* fmt, ...);               // SmoothMainMenu.c
void LevelSelect_Init(int enabled, int key);  // once the game code is decrypted
void LevelSelect_MenuTick(void);              // every pass of the main menu loop
