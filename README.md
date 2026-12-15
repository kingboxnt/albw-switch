# albw-switch

An unofficial native Nintendo Switch port of *The Legend of Zelda: A Link Between Worlds*, built with [starboard-recomp](https://github.com/starboard-nx/starboard-recomp) and [starboard-ctr](https://github.com/starboard-nx/starboard-ctr).

> [!IMPORTANT]
> **No game files are included.** You must supply a decrypted copy of your own legally dumped game:
> - **Europe** v0 (`CTR-P-BZLP`, `00040000000EC400`)
> - **North America** v0 (`CTR-P-BZLE`, `00040000000EC300`)
> - **Japan** v0 (`CTR-P-BZLJ`, `00040000000EC200`)
>
> Accepted formats: `.3ds`, `.cci`, `.cia`, `.cxi`, or an extracted folder. Encrypted dumps are rejected.

## Features

| | |
| --- | --- |
| **Display** | 1080p60 docked, 720p60 handheld, native 16:9 widescreen, built-in 2D UI upscaling |
| **Fast Startup** | PC setup precompiles Switch shaders in seconds for stutter-free launch with Switch `FastLoad` |
| **Bottom Screen** | Toggleable centered map/item overlay (**Minus**) or persistent corner minimap |
| **Quick Shortcuts** | **ZL** for Gear, **ZR** for Items, **Right Stick + A** to tap or drag docked, full handheld touch |
| **In-Game Menu** | Hold **L3 + R3** for FPS counter, UI upscaling, bottom-screen mode, audio, and update settings |
| **HD Textures** | Drop any [Azahar](https://github.com/azahar-emu/azahar) or Citra texture pack into `sdmc:/switch/albw/textures/` (built-in UI upscaler steps aside per texture) |
| **Updates** | Check for and install new releases directly from the in-game menu |

## What you need

- A modded Nintendo Switch running **[Atmosphère](https://github.com/Atmosphere-NX/Atmosphere)** and the **[Homebrew Menu](https://github.com/switchbrew/nx-hbmenu)**
- A **decrypted** dump of your own copy of *The Legend of Zelda: A Link Between Worlds* ([dumping guide](https://3ds.hacks.guide/dumping-titles-and-game-cartridges.html))
- A Windows, macOS, or Linux computer

## Installation

1. **Download and extract**
   - Grab the latest archive for your OS from [Releases](https://github.com/starboard-nx/albw-switch/releases) and extract it to a folder.

2. **Run `albw-switch-setup`**
   - Place your decrypted `.3ds`, `.cci`, `.cia`, or `.cxi` file in that folder and run `albw-switch-setup` (or drag your dump onto it). This recompiles the game, precompiles Switch shaders, and embeds the 3DS icon.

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
| **Minus (`-`)** | Toggle bottom-screen overlay (Hyrule Map / Items / Gear) |
| **ZL** | Open or close **Gear** tab (or press **B** to return straight to gameplay) |
| **ZR** | Open or close **Items** tab (navigate with Stick / D-pad, assign with **X** / **Y**, press **B** to close) |
| **Right Stick + A / R3** | Virtual touch cursor and drag-and-drop when overlay is open (docked) |
| **Touchscreen** | Direct 1:1 touch input on the overlay or corner minimap (handheld) |
| **Hold L3 + R3** | Open the Starboard Settings menu |

## SD card layout

When installation is done, your SD card should look like this:

```text
sdmc:/
└── switch/
    └── albw/
        ├── albw.nro
        ├── resources.o2r
        ├── version.txt
        ├── config/
        ├── game/
        │   ├── albw_native_process_manifest.json
        │   ├── albw_title_aot.so
        │   ├── code.bin
        │   ├── exheader.bin
        │   ├── icon.jpg
        │   └── romfs.bin
        ├── savedata/
        ├── shadercache/
        └── logs/
```

## Updating

Hold **L3 + R3** in-game and select **Update game** to download and install the latest `albw.nro` directly on the Switch. Your saves, settings, shader cache, and compiled game module are kept.

## Troubleshooting

- **Exits right after launching:** open the Homebrew Menu using title override (hold **R** while starting a game), not the Album.
- **Setup says the dump is encrypted:** decrypt your dump with [GodMode9](https://github.com/d0k3/GodMode9) following the [3DS dumping guide](https://3ds.hacks.guide/dumping-titles-and-game-cartridges.html).
- **First launch compiles shaders on the Switch:** make sure you extracted the `tools/` folder alongside `albw-switch-setup` before running setup so shaders are precompiled on PC into `shadercache/deko3d-fast.pack`.
- **Black screen or graphics issues:** create `sdmc:/switch/albw/config/renderer` containing `opengl` to fall back from [`deko3d`](https://github.com/devkitPro/deko3d), and open an issue with `sdmc:/switch/albw/logs/` and `sdmc:/switch/albw/boot-status.txt`.

<details>
<summary>Building from source</summary>

Needs [Podman](https://podman.io) or [Docker](https://www.docker.com), and [Rust](https://rustup.rs). See the [starboard-ctr kit README](https://github.com/starboard-nx/starboard-ctr/blob/main/kit/README.md) for options.

```bash
git clone --recursive https://github.com/starboard-nx/albw-switch.git
cd albw-switch
kit/build.sh "/path/to/your-game.3ds"
```

</details>

---

> [!NOTE]
> Developed with assistance from Claude and Gemini.

Licensed under [GPL-3.0-or-later](LICENSE). See [LICENSES/README.md](LICENSES/README.md) for third-party notices and [SOURCE_OFFER.md](SOURCE_OFFER.md) for corresponding source. Not affiliated with Nintendo.
