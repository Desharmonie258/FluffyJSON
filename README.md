# FluffyJSON

A **GTA VI (Xbox Series 1.0.2.1, offline Story Mode)** mod (standalone ViceHook `.asi` + VISE Luau script, with optional Kerosene debug UI) that expands Jason's native safehouse bathroom mirror **Body Hair** menu from 2 vanilla options to **5 tiers**, adding full-body density progression (chest/back/arms, armpit, leg, and genital hair).

## Preview

| Chest & Arms | Full Upper Body | Open Shirt |
| :---: | :---: | :---: |
| ![Chest and arms preview](assets/preview-1.jpg) | ![Full upper body preview](assets/preview-2.jpg) | ![Open shirt preview](assets/preview-3.jpg) |

## Features

- **Native Safehouse Mirror Integration**: Adds 3 new tiers directly into Jason's safehouse bathroom mirror under **Body Hair**, with live hover preview, Apply/Select flow, per-save persistence via VISE 1.0.0 story save blobs (automatically restores on game restart, save reload, and character switch), and clean restoration back to vanilla Tier 1/2.
- **Full-Body Hair Coverage**: Tiers 3, 4, and 5 equip coordinated `bodyhairfull`, `armpithairfull`, `leghairfull`, and `genitalhairfull` MetaPed components on top of the vanilla Hairy Chest base.
- **Bilingual Names (Auto-Detected)**: Automatically displays English or Chinese names based on the active game language.
- **Keybind-Agnostic**: Works with custom keybinds (including TrueKeys) and gamepads without hardcoding physical keys.
- **Memory-Only**: No game archives or RPF files are modified.

## Body Hair Tiers

| Tier | English Name | Chinese Name | Body | Armpit | Leg | Genitals |
|---|---|---|---|---|---|---|
| 1 (Vanilla) | Shaved Chest | 剃毛胸部 | Vanilla | Vanilla | Vanilla | Vanilla |
| 2 (Vanilla) | Hairy Chest | 多毛胸部 | Vanilla | Vanilla | Vanilla | Vanilla |
| 3 | **Hairier Chest** | **更多毛胸部** | `bodyhairfull` 007 straight-regular (`0xE8E570B6`) | `armpithairfull` 000 straight-regular (`0xEB22493E`) | `leghairfull` 002 straight-regular (`0xCC7B7F6D`) | `genitalhairfull` 000 curly-thick (`0x04B7A85F`) |
| 4 | **Very Hairy Chest** | **甚多毛胸部** | `bodyhairfull` 001 straight-regular (`0x9B95D614`) | `armpithairfull` 000 straight-regular (`0xEB22493E`) | `leghairfull` 002 straight-regular (`0xCC7B7F6D`) | `genitalhairfull` 000 curly-thick (`0x04B7A85F`) |
| 5 | **Illegal Fluff** | **违法毛绒** | `bodyhairfull` 004 straight-thick (`0xC1EBA2C7`) | `armpithairfull` 002 straight-thick (`0xAD12CD18`) | `leghairfull` 001 straight-thick (`0x5C801F78`) | `genitalhairfull` 000 curly-thick (`0x04B7A85F`) |

## Requirements

- GTA VI Xbox Series build **1.0.2.1** (PE timestamp `1794606036`, offline Story Mode via VODKA)
- **VISE 0.9.5+** (recommended **1.0.0+**, includes **ViceHook**; VISE 0.9.9+/1.0.0 enables per-save persistence and `_ITEM_OWN_KIT`)
- **Kerosene** *(Optional)* — only required if you want the in-game `F2` debug/diagnostic menu pages; the safehouse mirror **Body Hair** feature works standalone without Kerosene.

## Installation

1. Drag and drop the contents of `build\` (`mods\` and `scripts\`) directly into your VODKA root directory (the folder containing `vodka.exe`):
   ```text
   <VODKA root>/
     mods/FluffyJSON.asi
     scripts/fluffyjson_bodyhair.luau
   ```
2. Launch the game, visit Jason's safehouse bathroom mirror, and open **Body Hair**.

## Building from Source

### MSVC (Visual Studio 2019/2022, Desktop development with C++)

```bat
build.bat
```

### Zig (`x86_64-windows-gnu`)

```powershell
New-Item -ItemType Directory -Force build\mods, build\scripts | Out-Null
zig c++ -target x86_64-windows-gnu -std=c++17 -O2 -shared -I"third_party\kerosene" src\main.cpp -o build\mods\FluffyJSON.dll
Move-Item -Force build\mods\FluffyJSON.dll build\mods\FluffyJSON.asi
Copy-Item -Force vise\fluffyjson_bodyhair.luau build\scripts\fluffyjson_bodyhair.luau
```

Output: a ready-to-drop `build\` folder (`build\mods\FluffyJSON.asi` + `build\scripts\fluffyjson_bodyhair.luau`). Only the vendored `third_party\kerosene\kerosene_addon.h` header is required at compile time; ViceHook exports are resolved dynamically at runtime.

## Project Layout

```text
FluffyJSON/
  build.bat                        MSVC build script -> drag-and-drop build\ folder
  src\main.cpp                     Standalone ViceHook plugin + optional Kerosene addon (v1.0.3): Home-Free AcquireCost fix, mirror apply closure, save-restore handler & optional debug UI
  vise\fluffyjson_bodyhair.luau    VISE 0.9.5+/1.0.0+ Luau script: registers L3/L4/L5 into Jason's mirror Body Hair node (0x036D361E), syncs native equip state & story save blobs
  third_party\kerosene\            Vendored kerosene_addon.h (Addon API 1.3) & MIT license
  build\                           Drag-and-drop output (gitignored): mods\FluffyJSON.asi + scripts\fluffyjson_bodyhair.luau
```

## Disclaimer & License

- Licensed under the **MIT License** — see [LICENSE](LICENSE).
- `third_party/kerosene/` headers and license are from Kerosene (MIT); see [third_party/kerosene/README.md](third_party/kerosene/README.md).
- Not affiliated with Rockstar Games or Take-Two Interactive. For offline Story Mode only; contains no game assets.
