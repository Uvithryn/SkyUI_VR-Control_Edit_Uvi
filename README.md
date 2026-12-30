# SkyUI VR - Improved Controls

An SKSE plugin for Skyrim VR that improves the thumbstick controls in SkyUI VR's item menus: smooth scrolling, no accidental sorting, quick switching between panes, and faster quantity selection. It changes no SkyUI files, so it works alongside SkyUI skins such as Dear Diary VR.

**Download and full description:** [SkyUI VR - Improved Controls on Nexus Mods](https://www.nexusmods.com/skyrimspecialedition/mods/205529)

## Features

"Main hand" is normally the right stick and "off hand" the left stick. The game's left-handed mode reverses them.

| Where | Stick | What it does |
|---|---|---|
| Lists | Main hand, up/down | Scrolls the list without moving the selection. The further you push, the faster it goes. |
| Lists | Off hand, up/down | Moves the selection one item at a time, as before. Up at the top of the list no longer changes the sorting. |
| Containers and trading | Main hand, left/right | Switches to the other pane, from any category. |
| Containers and trading | Off hand, left/right | Changes categories, and never switches panes. |
| Quantity box | Off hand | Left/right changes the amount by 1, up/down by 5. |
| Quantity box | Main hand | Left/right changes the amount by 10, up/down by 100. |

- Holding a stick all the way for 5 seconds speeds up scrolling and the quantity box.
- You can still sort by clicking the column headers with the pointer.
- In menus with a single pane, main-hand left/right changes categories as usual.

## Requirements

- [SKSEVR](https://skse.silverlock.org/)
- [VR Address Library for SKSEVR](https://www.nexusmods.com/skyrimspecialedition/mods/58101)
- [SkyUI VR](https://www.nexusmods.com/skyrimspecialedition/mods/91535)

## Compatibility

Tested on a Quest 3 with SkyUI VR 1.2.2, in right-handed and left-handed modes, with and without Dear Diary VR. Other controllers haven't been tested. Vive wands may not work, because they have touchpads instead of thumbsticks. The gift menu hasn't been tested either.

## Configuration

You can turn each feature on or off, change the speeds, step sizes and acceleration, and swap the two sticks, either in the optional MCM or in `Data/SKSE/Plugins/SkyUI_VR-Control_Edit_Uvi.ini`. Changes take effect the next time you open one of the menus, without restarting the game.

The mod doesn't ship with the INI, so updating can't overwrite anyone's settings. The plugin creates it on first launch, with an explanation of each setting. If settings are missing from an existing INI, the plugin adds them with their defaults and leaves everything else as it was.

The MCM is a light (ESL-flagged) `.esp`. Without Skyrim VR ESL Support, it takes a normal plugin slot. It reads and writes the INI, and keeps no settings in the save.

If something goes wrong, set `DetailedLog = 1`, reproduce the problem, and include `Documents/My Games/Skyrim VR/SKSE/SkyUI_VR-Control_Edit_Uvi.log` in your report.

## Building

The plugin is built with [ClibDT](https://www.nexusmods.com/skyrimspecialedition/mods/154240) (xmake, MSVC 2022, C++23) against [CommonLibSSE-NG](https://github.com/alandtse/CommonLibSSE-NG) at commit `94faaed0c60eddd8347767f2d4d29a97c93bde8c`.

### With ClibDT

1. Install ClibDT, with CommonLibSSE-NG at the commit above as its CommonLib source.
2. Add this folder as a ClibDT project.
3. Build for Skyrim VR (release). The plugin, `SkyUI_VR-Control_Edit_Uvi.dll`, ends up in the build folder.

### Without ClibDT

`xmake.lua` finds CommonLib through the `CLIBDT_COMMONLIB_SOURCE` environment variable. Point it at a CommonLibSSE-NG checkout (at the commit above), then:

```
set CLIBDT_COMMONLIB_SOURCE=C:\path\to\CommonLibSSE-NG
xmake f -m release --skyrim_se=n --skyrim_ae=n --skyrim_vr=y
xmake
```

## Layout

- `src/main.cpp`: the plugin.
- `src/Settings.h`: the settings, their defaults and explanations, and the code that reads, creates and updates the INI.
- `package/fomod/`: the installer.
- `package/MCM/`: the optional MCM: its plugin, script and script source.
- `tools/build_mcm.py`: compiles the MCM's script and writes its plugin. It needs the Creation Kit's Papyrus compiler, and the script sources for Skyrim, SKSE and SkyUI.
- `tools/make_release.py`: packs the built plugin, the MCM and the installer into `dist/`.

## License

SkyUI VR - Improved Controls is free software, released under the [GNU General Public License v3.0](LICENSE).

## Credits

- [Odie](https://github.com/Odie/skyui-vr), for SkyUI VR, and the SkyUI team, for SkyUI.
- [alandtse](https://www.nexusmods.com/profile/alandtse), for [CommonLibSSE-NG](https://github.com/alandtse/CommonLibSSE-NG).
- The SKSE team, for [SKSEVR](https://skse.silverlock.org/).
- [Supertron](https://www.nexusmods.com/skyrimspecialedition/users/4273180), for [ClibDT](https://www.nexusmods.com/skyrimspecialedition/mods/154240).
