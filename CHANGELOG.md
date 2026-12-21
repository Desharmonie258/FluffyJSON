# Changelog

All notable changes to **FluffyJSON** will be documented in this file.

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
