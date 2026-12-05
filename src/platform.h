#pragma once

// What the launcher needs from the machine it runs on: the screen, starting / stopping a game,
// and the few labels and settings that differ. One implementation per platform:
//   MiSTer   (platform/mister_platform.cpp)    loads cores through Main_MiSTer
//   Recalbox (platform/recalbox_platform.cpp)  runs emulatorlauncher, replaces EmulationStation
//   Desktop  (platform/desktop_platform.cpp)   the SDL preview / screenshots: starts nothing

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct Card;

// A mapped framebuffer the launcher draws into.
struct Framebuffer {
    uint8_t *mem = nullptr; // first pixel
    int width = 0;
    int height = 0;
    int stride = 0; // bytes
    int bpp = 32;   // 32 (XRGB8888) or 16 (RGB565)
    // fbdev to "pan" after each frame, or -1: some drivers (Intel FBC) only refresh the screen
    // when told, and memory-mapped writes do not tell them
    int pan_fd = -1;
};

class Platform {
public:
    virtual ~Platform() = default;

    // "MiSTer", "Recalbox", "Preview": used in labels ("Running on MiSTer")
    virtual const char *name() const = 0;
    // Settings file when --config is not given
    virtual std::string default_config() const = 0;
    // True on real hardware: the launcher shares the screen with games and reads evdev input.
    // False for the desktop preview (an SDL window that is always shown).
    virtual bool owns_screen() const { return true; }
    // Gamepads are read as evdev joysticks (Recalbox). The MiSTer maps them to keys itself.
    virtual bool read_gamepads() const { return false; }
    // The frontend's pad mappings (Recalbox: EmulationStation's es_input.cfg), or ""
    virtual std::string pad_config() const { return ""; }

    // Where to mount the card when nothing automounts it ("" = wait for the automount only)
    virtual std::string card_own_mount() const { return ""; }

    virtual bool init() { return true; }
    // |visible|: our screen is shown; |launched|: a game was started for the inserted card
    virtual void shutdown(bool /*visible*/, bool /*launched*/) {}

    // ---- screen
    enum class Screen { Unchanged, Lost, Shown, Failed };
    // Called about every frame. |visible|: we draw on the screen now; |want_show|: the launcher
    // wants the screen; |playing|: a game is running. Returns Shown (|fb| filled) when the
    // screen was just taken, Lost when it was taken from us, Failed when it could not be taken
    // (the launcher then stops asking for it).
    virtual Screen poll_screen(bool visible, bool want_show, bool playing, Framebuffer &fb) = 0;

    // ---- games
    // "" when the card can run here, else the message shown on the screen.
    virtual std::string card_error(const Card &card) const = 0;
    // Short tag shown with the game info (the MiSTer core, the Recalbox system...), or "".
    virtual std::string card_tag(const Card &card) const = 0;
    // Start the game right away, without the launcher screen (MiSTer: another core runs).
    virtual bool start_at_once() const { return false; }
    // Starts the game. Returns "" or an error message.
    virtual std::string launch(const Card &card) = 0;
    // False once the game has ended by itself (Recalbox: the emulator quit).
    virtual bool game_running() { return true; }
    // The card was removed while its game runs.
    virtual void stop_game() {}

    // ---- settings panel
    // Row label ("AT MISTER BOOT") and choices ("SHOW LAUNCHER", ...) of the boot setting.
    virtual std::string boot_label() const = 0;
    virtual std::vector<std::string> boot_choices() const = 0;
    virtual int boot_mode(bool show_at_boot) const = 0;
    // Applies a choice; may change |show_at_boot| (the launcher's own setting).
    virtual void set_boot_mode(int mode, bool &show_at_boot) = 0;
    // Last row: leave the launcher for the stock frontend ("GO TO MISTER MENU").
    virtual std::string leave_label() const = 0;
    // Returns true when the launcher must exit. Otherwise our screen is no longer shown.
    virtual bool leave() = 0;
    // Footer hint for that ("OSD: MISTER MENU")
    virtual std::string menu_hint() const = 0;
};

std::unique_ptr<Platform> make_mister_platform();
std::unique_ptr<Platform> make_recalbox_platform();
// The preview of |target| (labels, hints and card checks are |target|'s)
std::unique_ptr<Platform> make_desktop_platform(std::unique_ptr<Platform> target);
// The platform this binary is built for (RETROGC_PLATFORM)
std::unique_ptr<Platform> make_device_platform();
