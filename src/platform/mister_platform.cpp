// MiSTer FPGA: games are cores loaded through Main_MiSTer, our screen is the Linux framebuffer
// shown over the menu core (see mister.cpp).

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "card.h"
#include "log.h"
#include "mister.h"
#include "platform.h"

namespace {

const char *const BootScript = "/media/fat/Scripts/retrogc_ui.sh";
const char *const StartupFile = "/media/fat/linux/user-startup.sh";

double now_s()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

class MisterPlatform : public Platform {
public:
    const char *name() const override { return "MiSTer"; }
    std::string default_config() const override { return "/media/fat/retrogc/retrogc-mister.ini"; }

    bool init() override
    {
        if (!mister::init()) logf("No virtual keyboard: the launcher screen cannot be shown (cards still start)");
        // The display is created when the screen is first shown (its size depends on the video mode).
        return true;
    }

    void shutdown(bool visible, bool launched) override
    {
        if (visible) mister::hide();
        else mister::release_console();
        if (launched) mister::unload();
        mister::shutdown();
    }

    Screen poll_screen(bool visible, bool want_show, bool playing, Framebuffer &fb) override
    {
        double now = now_s();
        if (now < next_check_) return Screen::Unchanged;
        // Quick checks while waiting to take the screen (back from a game), slow ones otherwise
        next_check_ = now + (want_show && !visible ? 0.05 : 0.5);

        if (!mister::menu_ready()) {
            // A game core (or Main_MiSTer restarting): nothing to show on
            if (visible) logf("Screen taken by core '%s'", mister::core_name().c_str());
            return visible ? Screen::Lost : Screen::Unchanged;
        }

        int shown = mister::framebuffer_shown();
        if (shown < 0) return Screen::Unchanged; // Main_MiSTer has not opened our virtual keyboard yet

        // The framebuffer shows another console (a script from the Scripts menu runs on tty2): not
        // our screen. Wait until it closes, then take the screen if we were asked to.
        if (shown == 1 && mister::active_console() > 1) {
            if (visible) logf("Another console (tty%d) is on the screen", mister::active_console());
            return visible ? Screen::Lost : Screen::Unchanged;
        }

        if (visible && shown == 0) {
            // The user opened the MiSTer menu (OSD button / F12). F9 brings us back.
            logf("MiSTer menu opened: launcher screen hidden (F9 or a card brings it back)");
            mister::release_console();
            return Screen::Lost;
        }

        bool user_f9 = !visible && shown == 1;
        if (!visible && (want_show || user_f9) && !playing) {
            if (mister::show(fb)) return Screen::Shown;
            logf("Cannot show the launcher screen: running without it (cards still start)");
            return Screen::Failed;
        }
        return Screen::Unchanged;
    }

    std::string card_error(const Card &card) const override
    {
        return card.has_mister ? "" : "This card has no MiSTer FPGA section (\"misterfpga\" in the .rgc file).";
    }

    std::string card_tag(const Card &card) const override { return card.has_mister ? card.mister_core_name() : ""; }

    bool start_at_once() const override
    {
        // Another core is running (started from the stock menu): load the game straight away,
        // like the script-only launcher does.
        if (mister::core_name() == "MENU") return false;
        logf("Core '%s' is running: starting the game without the launcher screen", mister::core_name().c_str());
        return true;
    }

    std::string launch(const Card &card) override { return mister::launch(card); }

    void stop_game() override
    {
        logf("Card removed: back to the menu core");
        mister::unload();
    }

    std::string boot_label() const override { return "AT MISTER BOOT"; }
    std::vector<std::string> boot_choices() const override { return { "SHOW LAUNCHER", "IN BACKGROUND", "DISABLED" }; }

    int boot_mode(bool show_at_boot) const override { return !hook_installed() ? 2 : show_at_boot ? 0 : 1; }

    void set_boot_mode(int mode, bool &show_at_boot) override
    {
        // "Show" vs "background" is the launcher's own setting; "disabled" removes the boot hook
        // that retrogc_ui.sh installed in user-startup.sh.
        if (mode != 2) show_at_boot = mode == 0;
        bool want_hook = mode != 2;
        if (want_hook != hook_installed()) {
            std::string cmd = std::string(BootScript) + (want_hook ? " --boot on" : " --boot off");
            int rc = system((cmd + " >/dev/null 2>&1").c_str());
            logf("%s: exit %d", cmd.c_str(), rc);
        }
    }

    std::string leave_label() const override { return "GO TO MISTER MENU"; }

    bool leave() override
    {
        logf("Going to the MiSTer menu");
        mister::hide();
        return false;
    }

    std::string menu_hint() const override { return "OSD: MISTER MENU"; }

private:
    static bool hook_installed()
    {
        FILE *f = fopen(StartupFile, "r");
        if (!f) return false;
        char line[256];
        bool found = false;
        while (!found && fgets(line, sizeof(line), f)) found = strstr(line, "RetroGC Launcher UI") != nullptr;
        fclose(f);
        return found;
    }

    double next_check_ = 0;
};

} // namespace

std::unique_ptr<Platform> make_mister_platform() { return std::make_unique<MisterPlatform>(); }
