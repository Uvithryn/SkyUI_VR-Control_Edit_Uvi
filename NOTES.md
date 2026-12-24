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
- **Phase 3 (built, not yet tested in game):** the main-hand stick sets `scrollPosition`
  directly. Speeds are the `SCROLL_*` constants at the top of `main.cpp`.
  - A selected item that scrolls off screen is deselected. Then off-hand Down picks the
    first row on screen, and Up the last.
  - Main-hand left/right still switches categories.

## Phase 2 results

- Up was blocked at the top in every menu tested; sorting changed only by pointer.
- Crafting list path: `_root.Menu.CategoryList.itemList`. Barter and gift not seen in a log yet.
- A held stick moves the selection about 9.5 rows per second, first repeat after 0.5 s.
- About 20 rows fit on screen. Largest list seen: 629 rows (scroll 0 to 609).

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

## Phase 3 test procedure

1. Long list, main-hand stick: flick down (one row), then hold (speeds up), then hold up.
2. Scroll until the selected item leaves the screen, then off-hand Down. It should pick the
   first row on screen. Scroll again and try off-hand Up: the last row on screen.
3. Scroll a little so the selected item stays on screen, then use or equip it. The selection
   should stay on the same row.
4. Main-hand left/right: still switches categories.
5. A list too short to scroll: main-hand up/down does nothing.
6. Open a quantity box or message, and check that the sticks still work there.
7. Off-hand Up at the top: still doesn't sort.
8. Container, magic, shop, crafting.

## What to look for in the log

- `Main-hand scroll: a -> b of max` after each gesture.
- `scrollPosition didn't apply at once`: the property setter doesn't work from C++ and the
  fallback is in use; check that the scrollbar still follows.
