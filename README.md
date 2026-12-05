<div align="center">

<img src="docs/retrogc-256.png" alt="Retro Game Card logo" width="160" />

# RetroGC Launcher UI

### 📺 The Retro Game Card launcher screen, for MiSTer FPGA and Recalbox

Insert a card, see its cover and details on your TV, press **A** and play.
On HDMI or on a good old 15 kHz CRT.

[![Release](https://img.shields.io/github/v/release/retrogc/retrogc-launcher-other?style=for-the-badge&color=5CE1B7&labelColor=0A0C12)](https://github.com/retrogc/retrogc-launcher-other/releases/latest)
[![MiSTer](https://img.shields.io/badge/MiSTer-FPGA-E5426E?style=for-the-badge&labelColor=0A0C12)](#-mister-fpga)
[![Recalbox](https://img.shields.io/badge/Recalbox-10-3D9CE8?style=for-the-badge&labelColor=0A0C12)](#-recalbox)
[![CRT](https://img.shields.io/badge/CRT-15%20kHz-F5C542?style=for-the-badge&labelColor=0A0C12)](#-hdmi-or-crt)

[![C++](https://img.shields.io/badge/C%2B%2B-17-00599C?style=flat-square&logo=cplusplus&logoColor=white)](CMakeLists.txt)
[![LVGL](https://img.shields.io/badge/UI-LVGL%209.2-343839?style=flat-square)](https://lvgl.io)
[![Static](https://img.shields.io/badge/Binary-static-5CE1B7?style=flat-square)](#-building-from-source)
[![License](https://img.shields.io/badge/License-GPL--3.0-blue?style=flat-square)](LICENSE)

**[🔲 MiSTer FPGA](#-mister-fpga)** ·
**[🟦 Recalbox](#-recalbox)** ·
**[🎮 Controls](#-controls)** ·
**[⚙️ Settings](#%EF%B8%8F-settings)** ·
**[📺 HDMI or CRT](#-hdmi-or-crt)** ·
**[🧑‍💻 Build](#-building-from-source)**

<br />

<img src="docs/mister-crt.jpg" alt="The RetroGC launcher on a MiSTer, on a Sony Trinitron CRT at 15 kHz" width="640" />
<br /><sub>Caveman Ninja, on a Trinitron, at 15 kHz. Press A.</sub>

</div>

---

## ✨ What is it?

[Retro Game Cards](https://github.com/retrogc/retrogc-launcher) are USB sticks or SD cards that
hold one game, its cover and its details. This is the screen that greets them on a **MiSTer FPGA**
or a **Recalbox**: the same look as the PC launcher, in a small native program that starts in a
blink.

| | |
|:-:|---|
| 🎴 | **Insert a card**: the cover, title, year, genre and description show up right away. |
| ▶️ | **Press A** (or let the auto start do it): the game starts on the right core. |
| 🔄 | **Pull the card out**: the game stops and you're back on the launcher. |
| 🏠 | **Your system stays one button away**: the stock MiSTer menu, or EmulationStation. |
| 📺 | **HDMI or CRT**: a crisp 1080p layout, and a dedicated 15 kHz layout for your tube. |

<div align="center">
<img src="docs/screen-hdmi.jpg" alt="The launcher at 1080p, showing Cadillacs and Dinosaurs" width="820" />
</div>

---

## 🔲 MiSTer FPGA

The launcher runs next to the stock `menu.rbf`; it doesn't replace it.

1. **Download** `retrogc-launcher-mister.zip` from the
   [**latest release**](https://github.com/retrogc/retrogc-launcher-other/releases/latest).
2. **Unzip** it at the root of the SD card (`/media/fat`).
3. **Run** *Main menu → Scripts → retrogc_ui.sh* to turn it **ON**. It shows when the script window
   closes, and on every boot after that. Run it again to turn it OFF.

> [!NOTE]
> Needs `fb_terminal=1` in `MiSTer.ini` (the default). If the script-only launcher (`retrogc.sh`)
> is ON, turn it OFF first: only one of the two can run.

From the MiSTer menu, **F9** on a keyboard, *Scripts → retrogc_ui_show.sh*, or simply inserting a
card brings the launcher back.

<details>
<summary>🔧 How it works on the MiSTer</summary>

`menu.rbf` shows a Linux framebuffer when Main_MiSTer is asked to (that's the F9 terminal).
`retrogc-mister`:

- presses **F9** through a virtual keyboard to show the framebuffer, sets its resolution
  (`fb_cmd1`), and draws into the framebuffer memory (`/dev/mem`: the MiSTer_fb driver has no mmap);
- watches the `RETROGC` card (kept mounted read-only) and loads the game through `/dev/MiSTer_cmd`
  (an MGL file, or the MRA for arcade games);
- reads Main_MiSTer's "MiSTer virtual input", so your pad uses your MiSTer button mapping.

Files, if you copy them by hand (`chmod a+x` them):

| File | To |
|---|---|
| `retrogc-mister` | `/media/fat/retrogc/retrogc-mister` |
| `scripts/retrogc_ui.sh` | `/media/fat/Scripts/retrogc_ui.sh` |
| `scripts/retrogc_ui_show.sh` | `/media/fat/Scripts/retrogc_ui_show.sh` |

Log: `/tmp/retrogc-mister.log` · Settings: `/media/fat/retrogc/retrogc-mister.ini`

</details>

---

## 🟦 Recalbox

> [!NOTE]
> 🧪 New: tested on Recalbox 10.1 on a PC. Please report how it goes on your Raspberry Pi.

On Recalbox, the launcher **replaces EmulationStation**. Games start through Recalbox's own
launcher, with the card's `retroarch` section, so controllers and video are set up like a game
started from EmulationStation. When the game exits, the launcher comes back.

| Board | Binary |
|---|---|
| 💻 PC | `retrogc-recalbox-x86_64` |
| 🍓 Raspberry Pi 4 / 5 | `retrogc-recalbox-aarch64` |
| 🍓 Raspberry Pi 3 / Zero 2 | `retrogc-recalbox-armhf` |

1. **Download** `retrogc-launcher-recalbox.zip` from the
   [**latest release**](https://github.com/retrogc/retrogc-launcher-other/releases/latest).
2. **Unzip** it in the Recalbox share: `\\RECALBOX\share` from a PC, or `/recalbox/share` over SSH.
3. **Enable** it over SSH (user `root`, password `recalboxroot`); the script picks the binary for
   your board:
   ```bash
   bash /recalbox/share/system/retrogc/retrogc_ui.sh --enable    # now, and at every boot
   bash /recalbox/share/system/retrogc/retrogc_ui.sh --disable   # back to EmulationStation
   ```

> [!TIP]
> Need EmulationStation for a moment? **Settings → START EMULATIONSTATION**. The launcher is
> back at the next boot.

If the script-only launcher (`retrogc.sh`) is enabled, disable it first.
Logs: `/tmp/retrogc-recalbox.log`, and the game's output in `/tmp/retrogc-game.log`.

---

## 🎮 Controls

| Button | Keyboard | |
|:-:|:-:|---|
| **A** | Enter | Play |
| **B** | Esc | Back / cancel the auto start |
| **X** | Space / Tab | Settings |
| D-pad ↑ ↓ | Arrows | Scroll the description |
| **OSD** | F12 | MiSTer: go to the stock menu |

🔲 On the MiSTer, your pad uses your MiSTer button mapping.
🟦 On Recalbox, it uses the buttons you set in EmulationStation (Start plays too, Y and Select open
the settings).

## ⚙️ Settings

Press **X** on the launcher screen.

| Setting | |
|---|---|
| ⏱️ **Game auto start** | OFF (wait for A, the default), AT ONCE, or after 5 / 10 / 30 seconds |
| 🚀 **At boot** | MiSTer: SHOW LAUNCHER, IN BACKGROUND (appears when a card is inserted) or DISABLED. Recalbox: SHOW LAUNCHER or EMULATIONSTATION |
| 📼 **Scanlines** | CRT scanline overlay (HDMI only) |
| 🏠 **Go to MiSTer menu** / **Start EmulationStation** | Hands the screen back to your system |

## 📺 HDMI or CRT

<img align="right" src="docs/screen-240p.png" alt="The compact 240p layout" width="320" />

- **HDMI**: the layout of the PC launcher, scaled to the screen. At 1080p it shows more text
  instead of a blown-up 720p.
- **CRT (240p and below)**: a compact layout with a sharp 8 px pixel font. It corrects for the
  tube's non-square pixels, so the cover stays square on a 4:3 screen. Recalbox "super
  resolutions" such as 1920×240 are drawn at 320×240 and stretched.

<br clear="right" />

---

## 🧑‍💻 Building from source

One codebase, two platforms: everything is shared except `src/platform/` (`mister_platform.cpp`,
`recalbox_platform.cpp`, and `desktop_platform.cpp` for the preview), behind the small interface
in `src/platform.h`. LVGL v9.2.2 is fetched by CMake; stb and nlohmann/json are in `third_party/`.
Needs CMake and Ninja.

```bash
# MiSTer (ARM GNU toolchain 10.2-2020.11 arm-none-linux-gnueabihf, the one Main_MiSTer uses,
# by default in /opt/mister/gcc-arm-10.2-2020.11-x86_64-arm-none-linux-gnueabihf)
cmake -B build-mister -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mister-armhf.cmake
cmake --build build-mister

# Recalbox (static binaries)
cmake -B build-recalbox-x86_64 -G Ninja -DRETROGC_PLATFORM=recalbox   # PC: native compiler
cmake -B build-recalbox-aarch64 -G Ninja -DRETROGC_PLATFORM=recalbox \
      -DCMAKE_TOOLCHAIN_FILE=cmake/recalbox-aarch64.cmake             # g++-aarch64-linux-gnu
cmake -B build-recalbox-armhf -G Ninja -DRETROGC_PLATFORM=recalbox \
      -DCMAKE_TOOLCHAIN_FILE=cmake/mister-armhf.cmake                 # the MiSTer toolchain
```

**Desktop preview**: the same UI in a window (needs `libsdl2-dev`). Add
`-DRETROGC_PLATFORM=recalbox` for the Recalbox labels.

```bash
cmake -B build-host -G Ninja -DRETROGC_SDL=ON && cmake --build build-host
./build-host/retrogc-mister --preview --card /path/to/a/card   # I = insert/remove, Enter = A, Q = quit
./build-host/retrogc-mister --screenshot shot.png --size 1920x1080 --card /path/to/a/card --state ready
```

**Releases**: run the **Build Release** workflow (Actions tab) with a version number. It publishes
`retrogc-launcher-mister.zip` (laid out like the SD card) and `retrogc-launcher-recalbox.zip`
(laid out like `/recalbox/share`).

## 📜 License

GPL-3.0 (see [`LICENSE`](LICENSE)), like the RetroGC launcher. Third-party code keeps its own
license: [LVGL](https://lvgl.io) (MIT), stb (public domain / MIT), nlohmann/json (MIT), and the
fonts Press Start 2P, VT323 and Inter (SIL Open Font License 1.1, see `assets/fonts/`).

<div align="center">
<br />

**[🕹️ retrogc-launcher](https://github.com/retrogc/retrogc-launcher)** ·
**[🧩 retrogc-creator](https://github.com/retrogc/retrogc-creator)**

</div>
