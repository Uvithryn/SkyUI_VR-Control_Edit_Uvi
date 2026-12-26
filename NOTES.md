# SkyUI_VR-Control_Edit_Uvi: project notes

## Goal

In SkyUI VR's item menus (Inventory, Container, Barter, Gift, Magic, Crafting):

1. **Off-hand stick** moves the selection one item at a time (as now).
2. **Main-hand stick** scrolls the list faster without moving the selection.
3. **Up at the top of the list** no longer changes the sorting. Sorting is done by
   clicking column headers with the pointer (VR Menu Mouse Fix or OpenComposite Unleashed).

## Plan

- **Phase 1 (done, tested 2026-12-24):** diagnostics only.
- **Phase 2 (done, tested 2026-12-24):** hook `DirectionHandler::ProcessThumbstick`
  (VR vfunc 6). When Up would trigger SkyUI's sort, pass the handler a centred stick.
  Applies to both sticks. Skipped while the list's `disableInput` is set (dialogs).
- **Phase 3 (done, tested 2026-12-24):** the main-hand stick sets `scrollPosition` directly.
  - A selected item that scrolls off screen is deselected. Then off-hand Down picks the
    first row on screen, and Up the last.
- **Phase 4 (done, tested 2026-12-24):**
  - Scroll speed has no acceleration over time. It depends only on how far the stick is
    pushed: `20 * push + 100 * push^3` rows per second, so 120 at full tilt.
  - Two-pane menus (`inventoryLists._bTabbed`): main-hand left/right calls `toggleTab`, once
    per push. Off-hand Left at the first category wraps to the last (new push only) instead
    of switching panes. Single-pane menus: both sticks switch categories.
  - Quantity box: `itemCard.QuantitySlider_mc._snapInterval` is set to 10x for the main hand
    and back to normal for the off hand.
- **Phase 5 (done, tested 2026-12-24):** quantity box steps, up = more:

  | Stick | Left/right | Up/down |
  |---|---|---|
  | Off hand | 1 | 5 |
  | Main hand | 10 | 100 |

  Up/down is passed to the game as right/left. The box counts as open when the slider's
  `_alpha` is above 0. The direction is fixed at the start of each push.

- **Phase 6 (done, settings and live reload tested 2026-12-24):** INI file.
  - Source: `config/SkyUI_VR-Control_Edit_Uvi.ini`. The build installs only the DLL, so copy
    the INI by hand when it changes (and don't overwrite edited settings).
  - Read at startup and again each time a tracked menu opens (`Settings.h`, `LoadSettings`).
  - A missing file, line or invalid value falls back to the default. The defaults in
    `Settings.h` and the shipped INI must stay the same.
  - Acceleration: after `AccelerationDelay` seconds at full tilt (90% or more), multiplies the
    scroll speed or the quantity step. On by default: 5 seconds, 5x.
  - Normal log: settings and errors only. `DetailedLog = 1` logs sticks and list changes.

## Phase 1 results

- Sticks arrive only as thumbstick events, never as Up/Down buttons.
  Off hand = dev 6, id 11 "Left Stick". Main hand = dev 5, id 12 "Right Stick".
- Item list: `_root.Menu_mc.inventoryLists.itemList` in InventoryMenu, MagicMenu and
  ContainerMenu. Barter, gift and crafting not checked yet.
- C++ can read `selectedIndex` through the getter as well as `_selectedIndex`.
- Not captured: the sort itself, and any non-zero scroll position.
- No mouse move events were seen, so the pointer may not use the game's input queue.

## Build and install

Building installs the DLL to `G:\SkyrimVR MO2\mods\SkyUI_VR-Control_Edit_Uvi` (the folder is
named after the project). Close the game first, or the DLL is locked.

## What SkyUI VR does (from github.com/Odie/skyui-vr)

- **Sort on Up:** `TabularList.handleInput` (src/Common/skyui/components/list/TabularList.as).
  When Up is pressed and `selectedIndex == -1` or the selected item is the first in the
  list, it starts a timer (250 ms, 400 ms on Oculus). One press in that window calls
  `layout.nextColumn()`. Two or more presses call `layout.nextActiveColumnState()`, which
  changes the direction. Held Up repeats, which counts as several presses.
- **Navigation input** reaches the list through the normal `handleInput` path as
  `navEquivalent` UP / DOWN / PAGE_UP / PAGE_DOWN, so it comes from the game's own menu
  input. SkyUI VR's DLL reads raw controller state only for its own actions; by default
  that is just search (thumbstick click), set in `sksevr_plugin/lua/defaults-*.lua`.
- **Scrolling** (`ScrollingList.as`):
  - `scrollPosition` is a getter/setter pair. The setter ignores values below 0 or above
    `_maxScrollPosition`, then moves the scrollbar or calls `updateScrollPosition`.
  - `onMouseWheel` only scrolls when the mouse is over the list (`Mouse.getTopMostEntity`),
    so faking wheel input from C++ isn't reliable. Set `scrollPosition` instead.
  - PAGE_DOWN / PAGE_UP scroll one page **and clear the selection** (`selectedIndex = -1`).
    The next Down then selects the first visible item (`selectDefaultIndex(true)`). This
    is a ready-made answer to "where does the selection go after scrolling".
  - Caution: with `selectedIndex == -1`, a single Up triggers the sort. The phase 2
    filter must block that case too.
- **List location:** `ItemMenu.inventoryLists.itemList` (a `TabularList`). The root clip
  name in VR still needs to be confirmed from the phase 1 dump. Crafting uses
  `CraftingLists.itemList`.

## Release checklist

In game:

- [x] Left-handed mode: the game swaps the controllers itself, so odd device numbers are
      always the main hand.
- [x] `SwapSticks = 1`: every stick job swaps, in lists, two-pane menus and the quantity box.
- [x] Up with nothing selected: picks the top item at the top of a list, or the last item on
      screen further down.
- [x] Each `[Features]` setting off on its own: original SkyUI behaviour returns.
- [x] No INI file: the log says it uses the defaults, and everything works.
- [x] Default deadzone of 0.20 (the last logged test used 0.15).
- [x] Yes/no messages, and the soul gem list when recharging: up/down still work.
- [ ] Gift menu (give a follower or child a gift). Never seen in a log.
- [x] Crafting: smithing, tempering, enchanting, alchemy with the current build.
- [x] Use, equip, drop, sell and favourite right after scrolling: the right item is affected.
- [ ] Without SkyUI VR: no crash, sticks work normally.
- [x] SkyUI skins: Dear Diary VR.
- [x] Only tested on Quest 3; say so on the mod page. Vive wands may use touchpad events that this plugin doesn't handle.

Page and package:

- [ ] Requirements: SKSEVR, VR Address Library, SkyUI VR.
- [ ] INI from `config/` (`DetailedLog = 0`).
- [ ] CommonLib is GPL-3.0: include a licence and publish the source.

## Phase 6 test procedure

1. Defaults: everything works as before.
2. With the game running, change `ScrollSpeedFull`, save, and reopen the menu: new speed.
3. `AccelerateScrolling = 1`: full tilt speeds up after the delay, easing off slows down.
4. `AccelerateQuantity = 1`: the same in the quantity box.
5. Turn each feature off, one at a time: the original SkyUI behaviour returns.

## What to look for in the log

- `Settings loaded`, then `Settings reloaded` after a change, with the values in use.
- `INI line N: ...` for anything that couldn't be used.
