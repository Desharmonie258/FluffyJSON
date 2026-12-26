# Changelog

All notable changes to **FluffyJSON** will be documented in this file.

## [1.0.3] - 2026-12-26

### Added & Improved
- **Per-save persistence across restarts and save reloads**: Integrated VISE 1.0.0's `vise.gameui.save_get` / `save_set` story-save blobs (`fluffyjson.bodyhair`) so each GTA VI save slot remembers Jason's selected body-hair tier (including vanilla Tier 1/2) and automatically restores both his layered full-body hair and native mirror `●✓` equipped state on game launch, save load, or Lucia → Jason character switch — no need to revisit the mirror.
- **Character-safe restore**: Added `PLAYER::_GET_PLAYER_CHARACTER_HASH` checks in both `FluffyJSON.asi` and `fluffyjson_bodyhair.luau` so saves loaded as Lucia are never modified and Jason's tier restores automatically upon switching back.
- **VISE 0.9.9+ / 1.0.0 API adoption**: Calls `VISE::_ITEM_OWN_KIT` during registration (when available) so real `bodyhairfull` hashes resolve their own MetaPed kit during preload and save-load lookup, and registers a ViceHook `unloadHandlerRegister` callback for clean hot-reload teardown.

## [1.0.2] - 2026-12-22

### Added & Improved
- **Kerosene is now optional**: `FluffyJSON.asi` now runs its core mirror logic on a standalone ViceHook script fiber (`scriptRegister` in `DllMain`), so the 5-tier safehouse mirror **Body Hair** menu works out-of-the-box with just **VISE + ViceHook**. Installing **Kerosene** automatically attaches the optional `F2` debug/diagnostic pages.
- **Native solid-circle "Applied" badge (`●✓`)**: Adopted VISE 0.9.7's deterministic 16-byte inventory GUID convention (`{ 0x80000000, 0, 0x56495345, itemHash }`) in `fluffyjson_bodyhair.luau` to natively unequip old slot items and equip the active custom tier via `INVENTORY::_INVENTORY_EQUIP_ITEM_WITH_GUID`.
- **Post-equip appearance guard**: Added a short post-commit verification pass in `FluffyJSON.asi` so async inventory equip transactions never strip the layered Tier 2 Hairy base or full-body hair pieces, plus a 1-second cooldown on `VISE::_WARDROBE_GRANT`.

## [1.0.1] - 2026-12-21

### Fixed & Improved
- **Reliable 5-tier mirror switching**: Fixed intermittent switching and stale "Applied" states when switching between Tiers 1–5 in any order without exiting the mirror.
- **Exclusive "Applied" state**: Inactive tiers (including vanilla Tiers 1/2 and previously selected custom tiers) now immediately uncheck when another tier is applied, keeping the Apply button available on all 4 non-active tiers.
- **No hover-preview false grants**: Replaced component polling in `fluffyjson_bodyhair.luau` with direct IPC from `FluffyJSON.asi` so hovering over Tiers 3–5 never prematurely grants items or hides the Apply button.
- **Vanilla Tier 2 layering**: Tiers 3, 4, and 5 now explicitly layer vanilla Tier 2 (**Hairy Chest**) underneath their full-body, armpit, leg, and genital hair pieces.
- **Smoother menu responsiveness**: Removed background preview polling and added burst-scan suppression on mirror open so vanilla Tier 1 ↔ 2 remains completely native and lag-free.

## [1.0.0] - 2026-12-21

### Initial Release
- Expanded Jason's native safehouse bathroom mirror **Body Hair** menu from 2 vanilla tiers to **5 tiers** (memory-only, no game files modified):
  - Tier 1 (Vanilla): Shaved Chest / 剃毛胸部
  - Tier 2 (Vanilla): Hairy Chest / 多毛胸部
  - Tier 3: **Hairier Chest** / **更多毛胸部** (`bodyhairfull` 007 + `armpithairfull` 000 + `leghairfull` 002 straight-regular + `genitalhairfull` 000)
  - Tier 4: **Very Hairy Chest** / **甚多毛胸部** (`bodyhairfull` 001 + `armpithairfull` 000 + `leghairfull` 002 straight-regular + `genitalhairfull` 000)
  - Tier 5: **Illegal Fluff** / **违法毛绒** (`bodyhairfull` 004 + `armpithairfull` 002 + `leghairfull` 001 straight-thick + `genitalhairfull` 000)
- Native hover preview, keybind-agnostic Apply/Select handling (compatible with TrueKeys and gamepads), outfit persistence across mirror exit and save/reload, and clean restoration to vanilla Tier 1/2.
- Automatic English / Chinese localization based on the active game language.
- Drag-and-drop `build/` package layout (`mods/FluffyJSON.asi` + `scripts/fluffyjson_bodyhair.luau`) for VODKA root installation.
