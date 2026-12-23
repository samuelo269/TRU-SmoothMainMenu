# TRU-SmoothMainMenu

A **Tomb Raider: Underworld** (PC) mod that fixes the laggy main menu, shortens the startup and adds a **Level Select** screen in the style of the original game.

The mod is a runtime plugin (`.asi`). It patches the game in memory only, so **no game files are modified**.

## List menu

The main menu is a list instead of the wheel of icons: Resume Game, Start New Game, Load Game, Save Game, Level Select, Game Options, Audio/Visual, Extras, Quit Game. It uses the game's own artwork, read from your installation.

- Keyboard and mouse work. Controllers should work too, but this is untested.
- Every entry runs the game's original function, including its questions.
- Load Game, Save Game and Extras are lists, too. Long lists have pages: left/right, the mouse wheel or the arrows.
- Backspace deletes the selected save, after the game's own question.
- "New save" uses the name the game suggests. The original menu's text field for a name of your own is only on the wheel.
- The list's entries are in English only.
- `ListMenu=0` in `SmoothMainMenu.ini` brings the original wheel back.

## Features

- **Smooth main menu.** The original menu only updates when its 30 fps background video does. With this mod the menu runs at your screen's refresh rate; the video keeps its original speed.
- **Fast start.** Rushes through the legal screens and skips the startup movies.
- **Level Select.** Choose it in the main menu (or press **L**) to pick a location, a chapter and an outfit. It is drawn with the game's own font and artwork, read from your installation.

## How Level Select works

It starts **your own chapter saves**, the ones the game creates as you play, so doors, puzzles and gear are right for that chapter.

- Chapters you have no save for are greyed out. Play them once to unlock them.
- **Starting a chapter can rewrite its save.** The game may save the chapter again when it starts, including the outfit you picked. The chapter stays unlocked. Back up your saves first if you want to keep the originals.
- **Deleting a chapter save locks that chapter again.** This also happens if you delete the file yourself or move to a new PC without your saves. Keep a backup of `Documents\Eidos\Tomb Raider - Underworld`; copying the files back unlocks the chapters.
- Outfit: "As saved" or any of the game's outfits. Extra costumes appear if their files are installed. An outfit stays on through checkpoints, and later saves keep it.
- Weapons are the ones in that save. Change them in the PDA under Weapon Selection.
- You continue with the progress stored in that chapter's save, not with your latest progress.
- The game asks before it overwrites your **Autosave**, the same as with Load Game. Back up `Documents\Eidos\Tomb Raider - Underworld` first if it matters to you.

| Key | Action |
|-----|--------|
| **L** | Open / close Level Select (main menu only) |
| **Arrow keys** | Move |
| **Enter** | Select / play |
| **Esc** | Back |

The mouse works, too. Controllers are untested.

## Requirements

- Tomb Raider: Underworld, **Steam PC version 1.1** (`tru.exe`). Other versions are detected and left unpatched.
- An ASI loader. The recommended one is [TRLAU-menu-hook](https://github.com/TheIndra55/TRLAU-menu-hook), which ships a `binkw32.dll` proxy that loads `.asi` files.

## Installation

1. Install the mod loader: download **TR8-Menu-Hook** from the TRLAU-menu-hook [Releases page](https://github.com/TheIndra55/TRLAU-menu-hook/releases). Back up the game's original `binkw32.dll`, then extract all files into the game folder and overwrite it.
2. Download the zip from this project's [Releases page](https://github.com/samuelo269/TRU-SmoothMainMenu/releases) and copy `SmoothMainMenu.asi` and `SmoothMainMenu.ini` into the game folder (next to `tru.exe`).

To uninstall, delete `SmoothMainMenu.asi` (and the `.ini` / `.log`).

## Configuration

`SmoothMainMenu.ini`:

| Setting | Default | Meaning |
|---------|---------|---------|
| `Enabled` | 1 | Smooth main menu |
| `FastStart` | 1 | Fast start |
| `MaxFPS` | 240 | Upper limit for the menu frame rate (30-1000) |
| `ListMenu` | 1 | Main menu as a list, 0 = the original wheel |
| `LevelSelect` | 1 | Level Select screen |
| `LevelSelectKey` | 76 | Windows virtual-key number (76 = L, 113 = F2) |
| `Log` | 1 | Write `SmoothMainMenu.log` |

## Building from source

Needs [Zig](https://ziglang.org/) 0.13:

```powershell
.\build.ps1 -Zig path\to\zig.exe
```

## License

[MIT](LICENSE). Tomb Raider is a trademark of its respective owner. This is an unofficial fan project and contains no game content.
