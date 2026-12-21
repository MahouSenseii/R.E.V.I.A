# Docked panels: specification

Written 21 December 2026. Not implemented. The owner asked for this after using the
build: panels "always come as popup, never combined like in GPT or Claude desktop".

## What changes for the owner

Today every panel (Memory, Mind, Resources and the other twelve in `PanelCatalog()`)
opens as a top-level window of its own; [Desktop navigation](DESKTOP_NAVIGATION.md)
describes that. The owner wants them inside the main window.

- A pane opens to the right of the chat when a panel is opened, and disappears when the
  last one is closed.
- Each open panel is a tab in that pane. The sidebar's Panels menu, the command palette
  and the existing shortcuts open panels exactly as they do now.
- A divider between chat and pane can be dragged. The width is remembered.
- Each tab has **Close** and **Pop out**. Pop out turns that panel back into today's
  separate window, for a second monitor; the window gets a **Dock** button in place of
  **Place beside chat**.
- Settings › Appearance gains **Open panels: Docked / Separate windows**, default Docked.
  Separate windows is today's behaviour, unchanged.
- The open tabs and the selected one are restored at startup.

## Constraints from the existing design

These come from `Desktop/panelWindow.h` and are the reason this is a refactor, not a flag.

1. **Pages are never deleted, only hidden.** Runtime events update widgets inside them,
   and tests reach them with `window.findChild`. A docked page must stay a Qt descendant
   of the main window and must survive being undocked and docked again.
2. **`PanelHost::IsOpen` and the checkable actions use `isVisible()`.** In a tab widget
   only the current tab's page is visible, so "open" must become host state (docked,
   floating or closed), not widget visibility.
3. **`PanelWindow::showEvent` restores geometry, runs placement and the native-frame show
   hook.** None of that may run for a docked page; the show hook calls into the native
   window and would turn a docked child into a native child window.
4. **`PanelWindow::PolishPage`** sets the page's margin floor and hides the redundant
   in-page heading. A docked page needs the same treatment, since the tab already names it.
5. **Hide to tray** (`HideAll(true)` / `RestoreHidden`) and **`SaveOpenSet` /
   `RestoreOpenSet`** must cover docked tabs as well as floating windows.
6. **Navigation lock** (`PanelHost::SetLocked`) disables panel bodies and actions; the
   pane must follow it.
7. **Below 760 px of chat width the chat is not usable** (`MinimumOwnerWidth`). On a
   narrow window the pane should overlay the chat or the panel should open floating,
   whichever tests better; do not squeeze the chat below 760.

## Suggested shape

Keep `PanelWindow` as the floating container and add a docked container beside it, with
`PanelHost` deciding which one currently holds each page.

- **`PanelDock`** (new, `Desktop/panelDock.h/.cpp`): a `QWidget` holding a `QTabBar` and a
  `QStackedWidget`, with per-tab Close and Pop out. It owns no pages; it borrows them.
- **Main window:** `BuildChatColumn` adds `chatColumn` to `rootLayout` in
  `Desktop/windowShell.cpp`. Replace that with a `QSplitter` holding `chatColumn` and the
  `PanelDock`, chat with stretch 1, dock collapsed and hidden while it has no tabs.
- **`PanelHost`:** give each panel a state of Closed, Docked or Floating. `Open(id)`
  docks or floats according to the setting and the panel's last state. `Adopt` keeps
  creating the `PanelWindow`, so floating keeps working; docking moves the page from the
  `PanelWindow` into the `PanelDock` with `SetPage`-style reparenting, and popping out
  moves it back. `IsOpen`, `Action(id)->setChecked`, `IdOf`, `Pages`, `SaveOpenSet` and
  `RestoreOpenSet` read the state instead of `isVisible()`.
- **Settings:** `QSettings` keys `panels/mode` (`docked` or `windows`), `panels/dockWidth`,
  `panels/dockedSet` and `panels/dockCurrent`, beside the existing `panels/openSet` and
  `panels/<key>/geometry`.

## Tests

`Tests/Fixture/shellWidgetTests.cpp` refers to the panel windows 33 times and
`Tests/Fixture/desktopFixture.cpp` twice. They describe the floating behaviour, which
stays.

- Run the existing panel tests with `panels/mode = windows` so they keep covering it.
- Add docked-mode tests: opening adds a tab and shows the pane; closing the last tab
  hides it; pop out and dock move the same page object without deleting it; `IsOpen` is
  true for a docked panel on a background tab; the open tabs survive a restart; hide to
  tray and restore bring the pane back; the navigation lock disables it.
- A new CTest target must be listed in `CMakeLists.txt` and
  `Tools/Build/ctest-windows-expected.txt`.

## Order of work

1. `PanelDock` alone, with a unit test, no main-window change.
2. Splitter in the main window, pane hidden, nothing opens in it yet. Check the chat
   column still centres its 760 px measure and the toast and overlays still position.
3. Panel state in `PanelHost`; docked mode behind the setting, default still windows.
4. Pop out and dock, tray, restore, lock.
5. Flip the default to docked, update [Desktop navigation](DESKTOP_NAVIGATION.md), and
   look at every panel docked at 1180 × 780, the default window size. The Memory panel
   now holds two tables (saved memories and Decisions) and may need its own layout pass
   in a pane narrower than its 720 px default.
