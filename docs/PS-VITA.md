# FullDex on the PS Vita: what is there, what is not

An inventory of FullDex's features on the Vita, compared with the PC and Switch versions.
Taken from the code of `feature/ps-vita` in December 2026, on the FullDex 2.0 branch (`fulldex-2.0`).

**Nothing here has been confirmed on a real console yet.** The list, the menus, the update and the kubridge
installation were tried in the PC preview of the Vita program. The GBA games and, above all, the DS games still
have to be tested on a Vita.

| Mark | Meaning |
|---|---|
| Yes | In the Vita version |
| Partly | There, with less than on the other platforms, or done by DSVita in its own way |
| No | Not there |

The Vita has two players, which is why so much differs between the two kinds of games:

- **GBA games**, and the Game Boy ones, run in FullDex's own GBA player, the same code as on the other platforms.
- **DS games** run in [DSVita](https://github.com/Grarak/DSVita), a separate emulator patched for FullDex. On the
  other platforms they run in FullDex's own DS program, based on melonDS, which has no JIT for the Vita's
  processor. Whatever FullDex adds to the DS games lives in that program, so none of it comes along.

## Overview

| | GBA | DS | 3DS |
|---|---|---|---|
| Playing the games | Yes | Yes | No |
| Widescreen | Yes | Partly | No |
| FullDex Nav, Companion, Free Flight | Yes | No | No |
| Cheats | Yes | Partly | No |
| Save states | Yes | Yes | No |
| RetroAchievements | No | Yes (DSVita's) | No |
| Cloud saves (save sync) | No | No | No |
| The Hub: moving and trading Pokémon, one Pokédex | No | No | No |

## Program and game list

| Feature | Vita | Notes |
|---|---|---|
| GBA and DS games in one list | Yes | ROMs in `ux0:data/fulldex/roms/` |
| Menu languages | Yes | Follows the console's language. DSVita's own menu is in English only |
| ROM hacks, with their own name and save | Yes | |
| GBA patches beside their base ROM | Yes | IPS, UPS, BPS and xdelta |
| DS patches (a patch beside the original ROM) | No | The hack has to be an `.nds` that is already patched |
| Update from inside the program | Yes | Works once a GitHub release carries `pokemon-ds-wide-vita.vpk` and its line in `SHA256SUMS.txt` |
| kubridge plugin (needed by the DS games) | Yes | Downloaded, checked and installed at the first start with Wi-Fi, then one restart of the console |
| `libshacccg.suprx` (needed by the DS games) | No | Has to be installed by hand: `docs/howto/HOW-TO-VITA.txt` |
| Themes, colours, backgrounds and list layouts | No | The Vita uses the GBA player's plain list, not FullDex's launcher |
| Game art in the list | Partly | Built-in art for GBA games that have it; the DS games show their cartridge icon |
| ROMs from a folder of your choice | No | Fixed folder |
| One folder per game for its save, states and backups | No | All saves are together in `ux0:data/fulldex/saves/` |
| A home screen icon for each game | No | |
| Saves page (import, delete) | No | Copy the files with VitaShell |
| Cloud saves | No | See [below](#cloud-saves) |

## GBA games

| Feature | Vita | Notes |
|---|---|---|
| Widescreen, aspect ratio, scaling | Yes | |
| Zoom out and look around the map | Yes | SELECT + SQUARE, right stick |
| HD filter | Partly | At 2x (3x on the Switch, 4x on PC); may be slow |
| LCD effect, colour correction, FPS counter | Yes | |
| Day and night, following Pokémon | Yes | |
| FullDex Nav | Yes | SELECT + TRIANGLE |
| Companion: party, bag, map, battle info, guide, boxes | Yes | |
| Pokédex, with search | Yes | |
| Fly and Free Flight | Yes | |
| Gameplay settings (instant text, reusable TMs, EXP share, level cap, shiny odds, no HMs, speeds...) | Yes | |
| Built-in cheats | Yes | |
| Changing the buttons (KEYS AND BUTTONS) | Yes | Kept in `ux0:data/fulldex/controls.cfg` |
| Music volume of its own | Yes | |
| Game Boy and Game Boy Color games | Yes | They come with the 2.0 player; never tried in the Vita version |
| Link cable between two of your games | Partly | In the menu, but it runs two games at once: probably too slow |
| Save states, automatic state, resume on start | Yes | |
| Fast forward | Yes | |
| Each song in full during fast forward | No | It runs a second, hidden copy of the game: too much processor and memory for the Vita |
| RetroAchievements | No | See [below](#retroachievements-for-the-gba-games) |
| Cloud saves | No | See [below](#cloud-saves) |

## DS games

| Feature | Vita | Notes |
|---|---|---|
| Diamond to White 2, and hacks of them | Yes | Speed and compatibility are DSVita's; untested here |
| Same save files as the other platforms | Yes | Same names (`soulsilver.sav` and so on), in one folder; copy them by hand between devices |
| 3D world in 16:9 | Yes | DSVita's widescreen option, which it calls experimental |
| One merged widescreen picture | Partly | "FullDex Wide" shows the top screen in 16:9 with the bottom screen beside it. FullDex's own merge of the two screens is not there |
| 2D (battle boxes, menus) laid out for 16:9 | No | It keeps its place in the middle |
| Touch buttons beside the action | No | The bottom screen itself is shown and touched |
| 60 fps with in-between frames | No | The games' own 30 fps for 3D |
| Higher 3D resolution | Partly | DSVita's "Upscale 3D factor" |
| Save states | Yes | DSVita's; not interchangeable with FullDex's on other platforms |
| Automatic state, resume on start | No | |
| Fast forward | Partly | No button: only DSVita's "Framelimit" setting |
| Button mapping, screen layouts | Yes | DSVita's |
| Cheats | Partly | A `.cht` file for each game in `ux0:data/fulldex/ds/cheats/`. No built-in codes and no `usrcheat.dat` |
| RetroAchievements | Yes | DSVita's: log in from its menu. Separate from FullDex's account |
| Save backups | Partly | Only the save as it was before the last session. The other platforms keep 8 dated ones and restore them from the menu |
| FullDex Nav | No | |
| Companion, Pokédex, battle info, DexNav | No | |
| Free Flight | No | |
| Gameplay settings | No | |
| Nintendo WFC (online play, Mystery Gifts), local wireless | No | DSVita has no working DS Wi-Fi |
| Cloud saves | No | See [below](#cloud-saves) |

## 3DS games

Not in FullDex on the Vita. On the other platforms they are separate programs (prepared games, and since 2.0 an
emulator built on Azahar's core on Windows and Linux), which have no Vita version.
Planned for later; nothing has been started. A possible way in is [Azahar Vita](#3ds-games-through-azahar-vita).

## What each missing part would take

Estimates from reading the code. None of this has been started.

### Cloud saves

**Feasible, moderate work.** The sync code (`frontend/cloud_saves.cpp`) does not depend on the launcher, and the
network code it needs is already in the Vita version. Still to do: compile it in, replace files the way the
Switch does, call it before and after each GBA and DS game, and make screens for signing in and for choosing
between two different saves. Google sign-in also needs the project's client file when the package is built;
WebDAV does not.

### RetroAchievements for the GBA games

**Feasible, moderate work.** The GBA player already has the pages for them. Still to do: compile
`frontend/achievements.cpp` and rcheevos in without melonDS, which that file includes, and check that the
console's keyboard works for logging in.

### Dated save backups

**Feasible, small.** Keep 8 dated copies as on the other platforms, and add a page to restore one.

### Cheats for the DS games

**Probably feasible, moderate work.** FullDex's codes would have to be written as DSVita `.cht` files for each
version of each game, then tested.

### The Hub

**Large.** Its screens belong to the launcher, which the Vita does not use. Moving Pokémon also needs PKSM-Core
built for the Vita.

### Themes and the full launcher

**Large.** The launcher would have to be ported, or its look rebuilt in the GBA player's list.

### FullDex Nav, the Companion and Free Flight in the DS games

**Very large.** They are written for melonDS and read the game through it. They would have to be rewritten
against DSVita, which is in Rust, and leave enough speed for the game.

### The merged DS picture and 60 fps

**Very large, and perhaps too slow.** Both depend on FullDex's own renderer. Only the 16:9 3D could be brought over
through DSVita.

### 3DS games, through Azahar Vita

**Possible entry point; not evaluated on a console.** [Azahar Vita](https://github.com/Grarak/azahar) is a port of the
Azahar 3DS emulator to the Vita, by the author of DSVita. FullDex could start it from its list, as it does DSVita.

What is known, from its pages in December 2026:

- Latest release: beta-1, 22 November 2026. Firmware 3.60, 3.65, 3.68 or 3.73, with the CPU at 500 MHz advised.
- It plays decrypted games (`.3ds`, `.cci`, `.cxi`, `.cia` and others). Its package brings its own kernel plugin.
- Speeds reported for other games: Super Smash Bros. at
  [about 20 to 28 FPS](https://powerupgaming.co.uk/2026/09/07/the-ps-vita-is-somehow-emulating-3ds-games-now-and-it-already-runs-smash-bros/)
  instead of 60, before beta-1; Monster Hunter 4 Ultimate at
  [67 to 84% of full speed](https://github.com/SaNch0sE/azahar-vita-mh4u/releases) on beta-1.
- **No test of X, Y, Omega Ruby, Alpha Sapphire, Ultra Sun or Ultra Moon was found.**
- Risks: [open reports](https://github.com/Grarak/azahar/issues) of crashes and of freezes on exit, and code largely
  written by AI with little review, including what runs in the kernel.

Before any work on it:

1. Try beta-1 by itself on a Vita with the Pokémon games: do they start, how fast, do they save?
2. Check its licence (its `license.txt` is the GPL version 2) against how FullDex would ship or change it.
3. Find out how to start it on a chosen game, return to FullDex's list, and use FullDex's save files.
4. Choose between including it in the package and starting a copy the player installed.

FullDex Nav, the Companion and the rest would not come with it, as with the DS games.

## Still to test on a console

- Installing the package, starting it, and going back and forth between the list and a DS game
- kubridge: download, restart, and the DS games finding it
- Speed of the GBA games, with and without the HD filter and zoom
- Speed, picture and sound of each DS game, in 16:9
- Saves: written, found again, and accepted by another platform
- An update from a real release

See also: [the player's guide](howto/HOW-TO-VITA.txt), [building it](DEVELOPING.md#ps-vita-build).
