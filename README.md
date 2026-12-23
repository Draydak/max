# M.A.X. Port

![Build Workflow](https://github.com/klei1984/max/workflows/Build%20Workflow/badge.svg)
[![Discord](https://img.shields.io/discord/1085572457466974248?label=discord&logo=discord&logoColor=ffffff)](https://discord.gg/TCn8DpeBaY)
![Downloads](https://img.shields.io/github/downloads/klei1984/max/total)

![max](https://user-images.githubusercontent.com/53688147/218547807-5738f04f-e64f-4d59-9790-b3e248faed9b.jpg)

M.A.X. Port is an [SDL library](https://wiki.libsdl.org/) based runtime executable for the 1996 DOS game M.A.X.: Mechanized Assault & Exploration developed and published by Interplay Productions. Portions of this software are copyright © 2023 The FreeType Project (www.freetype.org). All rights reserved.

Official home page: [https://klei1984.github.io/max/](https://klei1984.github.io/max/)

The goal of the project is to fix the game breaking [defects](https://klei1984.github.io/max/defects/) present in the original game executable and to create a runtime that natively runs on modern operating systems.

M.A.X. Port requires the original game data. The port only provides a modernized executable.

M.A.X. COPYRIGHT (C) 1996 INTERPLAY PRODUCTIONS.  ALL RIGHTS RESERVED.
INTERPLAY PRODUCTIONS IS THE EXCLUSIVE LICENSEE AND DISTRIBUTOR.

### How to play M.A.X. Port

Visit the [Installation Guideline](https://klei1984.github.io/max/install/) article found on the home page.

---

### 2.5D / 3D Remaster (`3d-remaster`)

This branch builds on top of the `hd-enhancements` fork, adding an optional hardware-accelerated **2.5D / 3D remaster view** powered by `SDL_GPU` while keeping all original M.A.X. gameplay, AI, and mechanics intact.

- **Instant 2D / 3D Toggle:** Press **`Spacebar`** or click the **`3D`** button next to the minimap to switch between classic 2D and 2.5D/3D at any time.
- **Angled 2.5D & Top-Down Views:** Click the **`TOP`** button next to the minimap to toggle between the tilted 2.5D perspective and a straight top-down 3D view.
- **PBR 3D Models & Real-Time Shadows:** Loads `.glb` models with albedo, normal, metallic/roughness, emissive, transparency, animated parts (power generators, radar dishes, AWAC/Scanner, rotating turrets, mining stations), and directional shadows.
- **Seamless Sprite Fallbacks & Tactical Overlays:** Units and buildings without a `.glb` model automatically render using their original M.A.X. sprite and shadow decals. All tactical overlays (Survey, Range/Scan rings, Movement Paths, Status, Hits, Ammo, Colors, Names), combat FX, and a rotating 3D HUD preview for turrets (controlled by Play/Pause) work in 3D mode.

#### Installing the 3D Remaster (Windows)

A prebuilt Windows executable (`max-port.exe`) and the 3D models archive are available on the **Releases** page. *(Users on other operating systems will need to build from source; note that the included 3D shaders currently target Windows D3D12/DXIL.)*

1. Install M.A.X. Port with your original 1996 M.A.X. game data (`MAX.RES`, etc.).
2. Place `max-port.exe` from this branch's Release into your M.A.X. game folder.
3. Extract the **3D models `.zip`** into your game folder so `models/` sits next to `max-port.exe`.
4. **Custom Theme Recommended:** This branch rearranges the minimap buttons (`3D`, `TOP`, `2X`, `TNT`) and adds blank button graphics (`MINBL_OF.png` / `MINBL_ON.png`). It works best with at least the basic custom theme (`custom/<theme_name>/`) installed and selected in **Setup → Theme**.

```text
<M.A.X. Game Folder>/
├── max-port.exe
├── MAX.RES
├── models/
│   ├── MODEL_STATUS.md        # Model list & credits/licensing
│   ├── buildings/             # Building, turret, pad, bridge, water platform & connector .glb files
│   └── units/                 # Land, sea & air unit .glb files
└── custom/
    └── <theme_name>/
        ├── ui_big/
        ├── ui_simple/         # Includes MINBL_OF.png / MINBL_ON.png for 3D & TOP minimap buttons
        └── fonts/
```

#### Controls & Shortcuts
- **`Spacebar` / `3D` button:** Toggle 2D ↔ 2.5D/3D view
- **`TOP` button:** Toggle 2.5D angled ↔ top-down 3D view
- **`F9`:** Cycle PBR shader debug views (Full PBR, Albedo, Normals, Metallic, Roughness, Emissive, Shadows)

> [!NOTE]
> The M.A.X. Port source code remains under the **MIT** license. The separately distributed 3D model pack is licensed under **CC BY-NC-SA 4.0** (see `models/MODEL_STATUS.md` for details and attributions).

---

### HD Enhancements Fork (`hd-enhancements`)

This fork builds directly on [klei1984/max](https://github.com/klei1984/max) with optional high-resolution true-color UI/artwork support, native-resolution TTF font rendering, and quality-of-life improvements while preserving the original game data requirements and gameplay rules:

- **True-Color Custom Asset Pipeline:** Drop-in 32-bit RGBA PNG replacements for menus, portraits, unit/building icons, buttons, sliders, and widescreen sidebars (`SIDEBAR_L.png` / `SIDEBAR_R.png`), with automatic fallback to original 8-bit assets for any unreplaced files.
- **Native Resolution TTF Fonts & Theme Options Menu:** Optional crisp native-resolution FreeType font rendering (`Native Res Fonts`), with an in-game and main-menu **Theme** options screen (`Setup → Theme` or `Preferences → Theme`) featuring a **Live Preview**, per-role font selection (`Font 1 (Menu)`, `Font 2 (HUD)`, `Font 5 (Body)`), size, and bold toggles.
- **GPU Palette Fragment Shader & Scaling:** Hardware-accelerated palette lookup (when supported by SDL GPU), selectable scaling modes (`Nearest`, `Linear`, `Pixel Art`), 3-slice widescreen HUD framing, and full-res in-game sprites in build/factory lists.
- **3x True-Color Minimaps & Optional Main-Map Fog Overlay:** Higher-detail WRL minimap rendering and a toggleable translucent fog-of-war overlay on the main map with adjustable opacity.

### Installing & Using a Custom Artwork Theme

1. **Install M.A.X. Port** with your original 1996 M.A.X. game files following the [Installation Guideline](https://klei1984.github.io/max/install/), then place the `max-port.exe` from this fork's Releases into your game directory.
2. **Install a Theme Pack (optional):** If you downloaded a separate artwork theme `.zip` from Releases, extract it into a `custom` folder inside your game directory so the folder layout looks like:
   ```text
   <M.A.X. Game Folder>/
   ├── max-port.exe
   ├── MAX.RES
   ├── fonts/                 # Optional global .ttf/.otf fonts selectable in Theme Options
   └── custom/
       └── <theme_name>/
           ├── ui_big/        # Full-screen backgrounds, portraits (P_*), endgame art, SIDEBAR_L.png / SIDEBAR_R.png
           ├── ui_simple/     # Icons, buttons, sliders, HUD panels, small UI elements
           └── fonts/         # Optional theme-bundled fonts (FONT1.ttf, FONT2.ttf, FONT5.ttf, etc.)
   ```
3. **Activate & Customize:** Launch the game, open **Setup** (from the Main Menu) and click **Theme** to select your **UI Profile**, toggle **Native Res Fonts**, adjust **Scale Mode**, **Map Fog** opacity, **Sidebars**, and customize fonts with live preview. (During gameplay, **Preferences → Theme** lets you adjust fonts, scaling, fog, and sidebars on the fly; **UI Profile** is locked while in-game.)

### Unpacking UI Assets & Creating Your Own Theme

You can export the original game's UI artwork to PNGs directly from `max-port.exe` as a reference or starting template:

1. Open a terminal in your M.A.X. game directory (where `MAX.RES` is located) and run:
   ```powershell
   .\max-port.exe --export-assets
   ```
   *(You can also pass a custom output folder: `.\max-port.exe --export-assets path\to\output`.)*
2. This creates an `exported_assets/` folder containing:
   - `ui_big/` — large screens, menu backgrounds, unit portraits, and endgame artwork
   - `ui_simple/` — HUD icons, buttons, frames, sliders, and small UI graphics
   - `palettes/` — reference palette swatches (`FRAMEPIC_palette.png`, `MAINPIC_palette.png`)
3. Create your own theme folder at `custom/<your_theme>/ui_big/`, `custom/<your_theme>/ui_simple/`, and optionally `custom/<your_theme>/fonts/`.
4. Place only the PNGs you want to replace inside `ui_big/` and `ui_simple/` using the **exact same filenames** (e.g. `MAINPIC.png`, `P_LGHTPL.png`, `I_CONSTR.png`). Partial themes work out of the box—anything you don't replace automatically falls back to the original game assets.
5. For custom fonts, drop `.ttf` or `.otf` files into `custom/<your_theme>/fonts/` (naming them `FONT1.ttf`, `FONT2.ttf`, `FONT5.ttf` sets defaults automatically, or pick any installed font in **Theme Options**).
6. Select `<your_theme>` in **Setup → Theme** to test it in-game.
