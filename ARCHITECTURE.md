# albw-switch Architecture

Thin per-game Nintendo Switch port repository for *The Legend of Zelda: A Link Between Worlds* (EUR v0, USA v0, JPN v0), built on `deps/starboard-ctr` (shared 3DS runtime) and `deps/starboard-recomp` (ARM32-to-AArch64 static recompiler).

## Source Map

| File | Responsibility |
| --- | --- |
| `src/albw_title_hooks.h` | `RegisterTitleHooks()`: title identity, `CtrTitleProfile` HUD/dialog/subtitle rules, Settings menu theme, DSP haptic hash table, boot prewarm seeds (thin header via `albw_hooks_entry.h`) |
| `src/albw_hooks_entry.h` / `src/albw_hooks_runtime.cpp` | Out-of-line entry point isolating `albw_runtime_hooks.h`, `albw_native_menu.h`, `albw_text_patches.h`, and `albw_texture_cosmetics.h` from `sm3dl_native_game.cpp` |
| `src/albw_build_signatures.h` | Verified 10-word EUR/USA/JPN code signatures, vtable slots, global manager pointers, and callee addresses |
| `src/albw_runtime_hooks.h` | `AlbwRuntimeHooks`: vtable hooks (16:9 frustum widening, camera zoom, direct Pause/FieldMap/Warp/Pin guest actions, overworld preload anti-thrash), guest memory snapshot polling, cheats, hybrid HD rumble |
| `src/albw_menu_catalog.h` | `AlbwInv` IDs, `AlbwGuestSnapshot`, `kAlbwMenuItems`, `kAlbwBottleContents`, Gear Collect grid anchors and display metadata |
| `src/albw_map_math.h` | Overworld/dungeon map coordinate projection, minimap source crop, edge-pin clamping, and objective lens math |
| `src/albw_menu_assets.h` | Background RomFS BFLIM icon atlas & MSBT asset warmer (HD texture-pack aware, 4x upscaled) |
| `src/albw_native_menu.h` | `AlbwMenuState`, `AlbwMenuShared`, layout calculations, pure input handling (`AlbwMenuHandleInput`), and `MakeAlbwNativeOverlayProvider()` |
| `src/albw_native_menu_draw.cpp` | Out-of-line canvas drawing for Items/Gear/System/Map tabs (EN/DE/FR/ES/IT localized chrome + dynamic multi-line title layout), circular minimap, flight morph, and Dungeon Keys HUD (~3.3s cold compile) |
| `src/albw_msbt.h` | `LanguageBoot.szs` anchor lookup and ALBW control-tag expansion built on `starboard-ctr`'s `ctr_msbt.h` |
| `src/albw_text_patches.h` | In-place decompressed archive text replacements for 3DS-specific hardware wording |
| `src/albw_texture_cosmetics.h` | Upload-time RGBA8 Link tunic and cap palette recolouring |
| `tests/albw_hooks_tests.cpp` | Host unit tests for hooks, signatures, menu state/input, map math, MSBT, and overlay drawing |
| `tests/albw_cosmetics_tests.cpp` | Host unit tests for Link tunic/cap colour transforms |

## Common Developer Commands

```bash
# Run host unit tests (strict -Wall -Wextra -Wpedantic -Werror)
deps/starboard-ctr/tools/dev/starboard-dev.sh test albw

# Incremental Switch emu/console NRO build + ELF hygiene check
deps/starboard-ctr/tools/dev/starboard-dev.sh build albw emu
deps/starboard-ctr/tools/dev/starboard-dev.sh check-elf albw emu

# Hidden macOS Ryujinx smoke run (auto-uses freshly staged dev NRO, --crop-ui crops, structured telemetry)
deps/starboard-ctr/tools/dev/run-ryujinx.sh \
  --game albw --frames 180 --shots 60:60 \
  --crop-ui minimap:20,660,360,390 --dump-ui-draws 120 --config hitch_threshold_ms=17.0

# Inspect exact 3DS .bflyt bottom/top UI bounds directly from romfs.bin
python3 deps/starboard-ctr/tools/dev/inspect_3ds_layouts.py /path/to/romfs.bin --screen bottom
```
