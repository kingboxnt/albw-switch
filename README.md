# albw-switch

An unofficial native Nintendo Switch port of *The Legend of Zelda: A Link Between Worlds*, built with [starboard-recomp](https://github.com/starboard-nx/starboard-recomp) and [starboard-ctr](https://github.com/starboard-nx/starboard-ctr).

> [!IMPORTANT]
> **No game files are included.** You must supply a decrypted copy of your own legally dumped game:
> - **Europe** v0 (`CTR-P-BZLP`, `00040000000EC400`)
> - **North America** v0 (`CTR-P-BZLE`, `00040000000EC300`)
> - **Japan** v0 (`CTR-P-BZLJ`, `00040000000EC200`)
> - **Korea** v0 (`CTR-P-BZLK`, `0004000000115800`)
> - **Taiwan** v0 (`CTR-P-BZLZ`, `0004000000115700`)
>
> Accepted formats: `.3ds`, `.cci`, `.cia`, `.cxi`, or an extracted folder. Encrypted dumps are rejected.

## Features

| | |
| --- | --- |
| **Performance** | 1080p60 docked and 720p60 handheld with automatic dynamic resolution, low input latency, and fast loading |
| **Visuals** | Native 16:9 widescreen with expanded culling, 4x font & UI upscaling, a 3D-only Remaster Look on by default (FXAA, CAS sharpening, subtle depth-crease AO, soft bloom and fake GI over the original palette; the HUD is untouched; toggle it under **Display**), adjustable Camera Distance, custom Tunic & Cap colours, and Hide HUD |
| **Single-Screen UI** | *Link's Awakening*-proportioned 16:9 corner HUD (with Dungeon Keys tucked right under Rupees), outlined story subtitles, compact dialogue boxes, round corner minimap with rim markers, dedicated live **Full Map** (`-` or tap minimap) with Pin Edit, Fast Travel, Maiamai Map, and Hyrule/Lorule Map Peek, native Cutscene Skip, and a paused **Items / Status / System** menu (`+`) |
| **Controls** | Joy-Con and Pro Controller with custom button mapping (`ZL`/`ZR` Boots & Shield, `R`/`L` map zoom by default), handheld touchscreen, Switch keyboard (`swkbd`), and tuned HD Rumble |
| **Extras** | Full multi-language support (follows Switch language or selectable in **System > Language** across game & menus), settings and pause menus in 12 languages, instant save states (`L3 + L` / `L3 + R`), multi-pack [Azahar](https://github.com/azahar-emu/azahar)/Citra HD textures (`textures/`), LayeredFS mods (`mods/`), cheats (`cheats/`), and in-game settings & updater (**Hold L3 + R3**) |

## What you need

- A modded Nintendo Switch running **[Atmosphère](https://github.com/Atmosphere-NX/Atmosphere)** and the **[Homebrew Menu](https://github.com/switchbrew/nx-hbmenu)**
- A **decrypted** dump of your own copy of *The Legend of Zelda: A Link Between Worlds* ([dumping guide](https://3ds.hacks.guide/dumping-titles-and-game-cartridges.html))
- A Windows, macOS, or Linux computer

## Installation

1. **Download and extract**
   - Grab the latest archive for your OS from [Releases](https://github.com/starboard-nx/albw-switch/releases/latest) and extract it to a folder.

2. **Run `albw-switch-setup`**
   - Place your decrypted `.3ds`, `.cci`, `.cia`, or `.cxi` file in that folder and run `albw-switch-setup` (or drag your dump onto it).

3. **Copy to your SD card**
   - Copy the generated `sd/switch` folder to the root of your Switch SD card and merge it with your existing `switch` folder.

4. **Launch with title override**
   - Hold **R** while starting any installed Switch game to open the Homebrew Menu with full RAM, then launch **A Link Between Worlds**.
   - Do not launch from the **Album** (applet mode), as the port requires full memory.

> [!NOTE]
> On first run, your OS may warn that `albw-switch-setup` is unsigned:
> - **Windows:** click **More info**, then **Run anyway**.
> - **macOS:** open **System Settings > Privacy & Security** and click **Open Anyway**.

## Controls

| Input | Action |
| --- | --- |
| **Plus (`+`)** | Pause the game and open the **Items / Status / System** menu (**L** / **R** switch tabs; **B** or **+** resumes; **-** switches to the Map); during skippable cutscenes, press **+** to show the Skip prompt and **+** again to skip |
| **System** tab (in **+**) | **Continue**, open **Starboard Settings**, or **Return to Title** |
| **Y / X** on Items | Assign the highlighted item to **Y** or **X** in one press |
| **Minus (`-`)** or tap corner minimap | Open the live **Full Map** without pausing (**-** or **B** closes back into the minimap; **+** switches to the paused menu) |
| **Left stick / D-pad** on Map | Move the pointer over the map |
| **A** on Map | Touch the map at the pointer (hold and move to drag the zoomed-in map, open **Edit Pin** on a placed pin, or select dungeon floors) |
| **X** on Map | Place a map pin directly at the pointer |
| **R / L** on Map | Zoom in at the pointer (**R**) and zoom back out (**L**) (customisable in **Controls > Button mapping**) |
| **Y** on Map (outdoors) | Open **Fast Travel** (Irene's Bell) directly inside the Map UI once unlocked (**A** to select a Weather Vane, **A** again to fly, **B** to cancel) |
| **ZL / ZR** on Map (outdoors) | Toggle the **Maiamai Map** (**ZL**, once unlocked) and hold **ZR** to peek at the **Hyrule / Lorule** map (follows your Boots / Shield button mapping) |
| Touchscreen in menus | Tap the corner minimap to open the Full Map; tap tabs, pills, and cards, or touch and drag the map directly |
| **ZL / ZR** during play | **Pegasus Boots** (3DS **L**) and **Shield** (3DS **R**) (customisable in **Controls > Button mapping**) |
| **R / L** during play | Zoom the corner minimap in (**R**) and back out (**L**) live outdoors |
| **L3 + L / L3 + R** | Quick Save / Quick Load (when enabled in **Save States**) |
| **Hold L3 + R3** | Open the Starboard Settings menu (Display, Link, Controls, Camera, Audio, Cheats, Save States, and System) |

## SD card layout

When installation is done, your SD card should look like this:

```text
sdmc:/
└── switch/
    └── albw/
        ├── albw.nro
        ├── resources.o2r
        ├── version.txt
        ├── boot-status.txt
        ├── config/
        ├── cheats/
        ├── mods/
        ├── textures/
        ├── game/
        │   ├── albw_native_process_manifest.json
        │   ├── albw_title_aot.so
        │   ├── code.bin
        │   ├── exheader.bin
        │   ├── icon.jpg
        │   └── romfs.bin
        ├── savedata/
        ├── savestates/
        ├── shadercache/
        └── logs/
```

## Updating

Hold **L3 + R3** in-game and select **Update game** to download and install the latest `albw.nro` directly on the Switch. Your saves, settings, shader cache, and compiled game module are kept.

## Troubleshooting

- **Exits right after launching:** open the Homebrew Menu using title override (hold **R** while starting a game), not the Album.
- **Setup says the dump is encrypted:** decrypt your dump with [GodMode9](https://github.com/d0k3/GodMode9) following the [3DS dumping guide](https://3ds.hacks.guide/dumping-titles-and-game-cartridges.html).
- **First launch takes a moment:** PC setup precompiles Switch shaders into `shadercache/` automatically (keep the `tools/` folder next to `albw-switch-setup`). If that step was skipped or the cache was cleared, the Switch compiles them once on first launch and resumes if you close early.
- **Mismatched inline icons with a texture pack:** match the texture pack's region (Europe, North America, Japan, Korea, or Taiwan) to your ROM dump's region so font glyph sheets align, or manage pack priority and toggles live under **Display > Texture packs** in the **L3 + R3** menu.
- **Black screen or graphics issues:** create `sdmc:/switch/albw/config/renderer` containing `opengl` to fall back from [`deko3d`](https://github.com/devkitPro/deko3d), and open an issue with `sdmc:/switch/albw/logs/` and `sdmc:/switch/albw/boot-status.txt`.

<details>
<summary>Building from source</summary>

Needs [Podman](https://podman.io) or [Docker](https://www.docker.com), and [Rust](https://rustup.rs). See the [starboard-ctr kit README](https://github.com/starboard-nx/starboard-ctr/blob/main/kit/README.md) for options.

```bash
git clone --recursive https://github.com/starboard-nx/albw-switch.git
cd albw-switch
kit/build.sh "/path/to/your-game.3ds"
```

On Windows with Docker Desktop, run `kit\build.cmd "C:\path\to\your-game.3ds"` or drag your dump onto `kit\build.cmd`.

</details>

---

> [!NOTE]
> Developed with assistance from Claude and Gemini.

Licensed under [GPL-3.0-or-later](LICENSE). See [LICENSES/README.md](LICENSES/README.md) for third-party notices and [SOURCE_OFFER.md](SOURCE_OFFER.md) for corresponding source. Not affiliated with Nintendo.
