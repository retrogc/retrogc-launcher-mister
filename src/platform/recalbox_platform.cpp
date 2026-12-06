// Recalbox: the launcher replaces EmulationStation. Our screen is the Linux framebuffer
// (/dev/fb0, the DRM fbdev emulation on the Raspberry Pi and on PCs); games run through Recalbox's
// emulatorlauncher, like retrogc-launcher/Platforms/Recalbox/retrogc.sh does, and give the screen
// back when they exit.

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <glob.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#include "card.h"
#include "log.h"
#include "platform.h"

namespace {

const char *const ShareDir = "/recalbox/share/system/retrogc";
const char *const StartupFile = "/recalbox/share/system/custom.sh";
const char *const BootScript = "/recalbox/share/system/retrogc/retrogc_ui.sh";
const char *const BiosDir = "/recalbox/share/bios";
const char *const RetroArch = "/usr/bin/retroarch";
const char *const RetroArchConfig = "/recalbox/share/system/configs/retroarch/retroarchcustom.cfg";
const char *const CoresDir = "/usr/lib/libretro";
const char *const GameLog = "/tmp/retrogc-game.log";

double now_s()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

bool file_exists(const std::string &path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

std::string base_name(const std::string &path)
{
    size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// Copies |src| to |dst| unless they already have the same size and modification time.
bool copy_if_changed(const std::string &src, const std::string &dst, std::string &error)
{
    struct stat s, d;
    if (stat(src.c_str(), &s) != 0) {
        error = "Missing system file: " + src;
        return false;
    }
    if (stat(dst.c_str(), &d) == 0 && d.st_size == s.st_size && d.st_mtime == s.st_mtime) return true;

    logf("Copying system file %s -> %s", src.c_str(), dst.c_str());
    FILE *in = fopen(src.c_str(), "rb");
    FILE *out = in ? fopen(dst.c_str(), "wb") : nullptr;
    bool ok = in && out;
    char buf[65536];
    size_t n;
    while (ok && (n = fread(buf, 1, sizeof(buf), in)) > 0) ok = fwrite(buf, 1, n, out) == n;
    if (in) fclose(in);
    if (out && fclose(out) != 0) ok = false;
    if (!ok) {
        error = "Could not copy " + base_name(src) + " to " + BiosDir;
        return false;
    }
    struct timespec times[2] = { s.st_atim, s.st_mtim };
    utimensat(AT_FDCWD, dst.c_str(), times, 0);
    return true;
}

// Where Recalbox expects a BIOS file, from its BIOS list (es_bios.xml: path="amiga/bios/kick40063.A600"
// for the Amiga cores, whose system directory is bios/amiga/bios), else the bios folder itself.
std::string bios_path(const std::string &name)
{
    for (const char *list : { "/recalbox/share/system/.emulationstation/es_bios.xml",
                              "/recalbox/share_init/system/.emulationstation/es_bios.xml" }) {
        FILE *f = fopen(list, "r");
        if (!f) continue;
        std::string xml;
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0) xml.append(buf, n);
        fclose(f);
        for (size_t p = 0; (p = xml.find("path=\"", p)) != std::string::npos;) {
            p += 6;
            size_t end = xml.find('"', p);
            if (end == std::string::npos) break;
            // a path attribute may list several files, separated by '|'
            std::string paths = xml.substr(p, end - p);
            for (size_t q = 0; q <= paths.size();) {
                size_t bar = paths.find('|', q);
                std::string rel = paths.substr(q, bar == std::string::npos ? std::string::npos : bar - q);
                if (rel.find("..") == std::string::npos && base_name(rel) == name) {
                    std::string dir = BiosDir;
                    for (size_t s = 0; (s = rel.find('/', s)) != std::string::npos; s++) {
                        mkdir((dir + "/" + rel.substr(0, s)).c_str(), 0755);
                    }
                    return dir + "/" + rel;
                }
                if (bar == std::string::npos) break;
                q = bar + 1;
            }
            p = end;
        }
        break;
    }
    return std::string(BiosDir) + "/" + name;
}

// Recalbox's emulatorlauncher (sets up controllers, video and per-system options), or "".
std::string find_emulator_launcher()
{
    std::string found;
    for (const char *pattern : { "/usr/lib/python3*/site-packages/configgen/emulatorlauncher.py",
                                 "/usr/lib/python3*/site-packages/configgen/emulatorlauncher.pyc" }) {
        glob_t g = {};
        if (glob(pattern, 0, nullptr, &g) == 0 && g.gl_pathc > 0) found = g.gl_pathv[0];
        globfree(&g);
        if (!found.empty()) break;
    }
    return found;
}

class RecalboxPlatform : public Platform {
public:
    const char *name() const override { return "Recalbox"; }
    std::string default_config() const override { return std::string(ShareDir) + "/retrogc-recalbox.ini"; }
    bool read_gamepads() const override { return true; }
    std::string card_own_mount() const override { return "/tmp/retrogc-card"; }
    std::string pad_config() const override { return "/recalbox/share/system/.emulationstation/es_input.cfg"; }

    void shutdown(bool, bool launched) override
    {
        if (launched) stop_game();
        unmap();
        set_console_graphics(false);
    }

    // ---------------------------------------------------------------- screen

    Screen poll_screen(bool visible, bool want_show, bool playing, Framebuffer &fb) override
    {
        if (visible || !want_show || playing || child_ > 0) return Screen::Unchanged;
        double now = now_s();
        if (now < next_try_) return Screen::Unchanged;
        next_try_ = now + 0.5;

        // Mapped again every time: a game may have changed the video mode (CRT setups do)
        unmap();
        std::string err = map(fb);
        if (!err.empty()) {
            if (err != last_error_) logf("Cannot show the launcher screen: %s", err.c_str());
            last_error_ = err;
            // fb0 may appear a bit later at boot: keep trying for a while
            return ++failures_ >= 20 ? Screen::Failed : Screen::Unchanged;
        }
        failures_ = 0;
        last_error_.clear();
        set_console_graphics(true);
        return Screen::Shown;
    }

    // ---------------------------------------------------------------- games

    std::string card_error(const Card &card) const override
    {
        return card.has_retroarch ? "" : "This card has no RetroArch section (\"retroarch\" in the .rgc file).";
    }

    std::string card_tag(const Card &card) const override
    {
        if (!card.has_retroarch) return "";
        std::string t = card.retroarch.system.empty() ? card.retroarch.core : card.retroarch.system;
        for (auto &c : t) c = (char)toupper((unsigned char)c);
        return t;
    }

    std::string launch(const Card &card) override
    {
        if (child_ > 0) stop_game();

        std::string rom, error;
        if (!card.resolve(card.retroarch.roms[0], rom, error)) return error;
        if (!file_exists(rom)) return "Missing game file: " + card.retroarch.roms[0];

        // BIOS / system files
        if (!card.retroarch.runtimes.empty()) mkdir(BiosDir, 0755);
        for (const std::string &r : card.retroarch.runtimes) {
            std::string src;
            if (!card.resolve(r, src, error)) return error;
            if (!copy_if_changed(src, bios_path(base_name(src)), error)) return error;
        }

        // Recalbox's own launcher when the card names a system, else RetroArch directly
        std::vector<std::string> args;
        std::string launcher = card.retroarch.system.empty() ? "" : find_emulator_launcher();
        if (!launcher.empty()) {
            args = { "python3", launcher, "-system", card.retroarch.system, "-rom", rom,
                     "-emulator", "libretro", "-core", card.retroarch.core };
        } else {
            std::string core = std::string(CoresDir) + "/" + card.retroarch.core + "_libretro.so";
            if (!file_exists(core)) return "Core not installed: " + core;
            args = { RetroArch, "-L", core };
            if (file_exists(RetroArchConfig)) args.insert(args.end(), { "--config", RetroArchConfig });
            args.push_back(rom);
            logf(card.retroarch.system.empty() ? "No retroarch.system in the card: running RetroArch directly"
                                               : "Recalbox emulatorlauncher not found: running RetroArch directly");
        }

        std::string line;
        for (const auto &a : args) line += (line.empty() ? "" : " ") + a;
        logf("Running: %s (output in %s)", line.c_str(), GameLog);

        unmap(); // the game takes the screen
        pid_t pid = fork();
        if (pid < 0) return std::string("Cannot start the game: ") + strerror(errno);
        if (pid == 0) {
            setsid(); // its own process group: stop_game() signals all of it
            int log = open(GameLog, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (log >= 0) {
                dup2(log, 1);
                dup2(log, 2);
            }
            std::vector<char *> argv;
            for (auto &a : args) argv.push_back((char *)a.c_str());
            argv.push_back(nullptr);
            execvp(argv[0], argv.data());
            _exit(127);
        }
        child_ = pid;
        started_ = now_s();
        return "";
    }

    bool game_running() override
    {
        if (child_ <= 0) return false;
        int status = 0;
        if (waitpid(child_, &status, WNOHANG) != child_) return true;
        int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        logf("Game exited (code %d) after %.0f s", code, now_s() - started_);
        if (now_s() - started_ < 3 && code != 0) logf("It exited right away: see %s", GameLog);
        child_ = 0;
        kill_leftovers();
        return false;
    }

    void stop_game() override
    {
        if (child_ <= 0) return;
        logf("Stopping the game (PID %d)", (int)child_);
        // emulatorlauncher stops its emulator on SIGINT; then SIGTERM, then SIGKILL
        for (int sig : { SIGINT, SIGTERM, SIGKILL }) {
            kill(-child_, sig);
            for (int i = 0; i < 15; i++) {
                if (waitpid(child_, nullptr, WNOHANG) == child_) {
                    child_ = 0;
                    break;
                }
                usleep(100 * 1000);
            }
            if (child_ == 0) break;
        }
        if (child_ > 0) waitpid(child_, nullptr, 0);
        child_ = 0;
        kill_leftovers();
    }

    // ---------------------------------------------------------------- settings

    std::string boot_label() const override { return "AT RECALBOX BOOT"; }
    std::vector<std::string> boot_choices() const override { return { "SHOW LAUNCHER", "EMULATIONSTATION" }; }
    int boot_mode(bool) const override { return hook_installed() ? 0 : 1; }

    void set_boot_mode(int mode, bool &show_at_boot) override
    {
        show_at_boot = true;
        bool want_hook = mode == 0;
        if (want_hook == hook_installed()) return;
        // Through bash: the share partition may be exFAT (no exec permission)
        std::string cmd = std::string("bash ") + BootScript + (want_hook ? " --boot on" : " --boot off");
        int rc = system((cmd + " >/dev/null 2>&1").c_str());
        logf("%s: exit %d", cmd.c_str(), rc);
    }

    std::string leave_label() const override { return "START EMULATIONSTATION"; }

    bool leave() override
    {
        // EmulationStation needs the screen: start it once we have exited
        logf("Starting EmulationStation");
        int rc = system("(sleep 1; if command -v es >/dev/null 2>&1; then es start; "
                        "else /etc/init.d/S31emulationstation start; fi) >/dev/null 2>&1 &");
        if (rc != 0) logf("Could not start EmulationStation (exit %d)", rc);
        return true;
    }

    std::string menu_hint() const override { return ""; }

private:
    std::string map(Framebuffer &fb)
    {
        fd_ = open("/dev/fb0", O_RDWR | O_CLOEXEC);
        if (fd_ < 0) return std::string("/dev/fb0: ") + strerror(errno);
        struct fb_var_screeninfo var = {};
        struct fb_fix_screeninfo fix = {};
        if (ioctl(fd_, FBIOGET_VSCREENINFO, &var) || ioctl(fd_, FBIOGET_FSCREENINFO, &fix)) {
            unmap();
            return "cannot read the framebuffer mode";
        }
        if (var.bits_per_pixel != 32 && var.bits_per_pixel != 16) {
            // Ask for 32 bpp; some drivers only do 16
            var.bits_per_pixel = 32;
            ioctl(fd_, FBIOPUT_VSCREENINFO, &var);
            ioctl(fd_, FBIOGET_VSCREENINFO, &var);
            ioctl(fd_, FBIOGET_FSCREENINFO, &fix);
        }
        if (var.bits_per_pixel != 32 && var.bits_per_pixel != 16) {
            unmap();
            return "unsupported framebuffer depth (" + std::to_string(var.bits_per_pixel) + " bpp)";
        }
        map_len_ = fix.smem_len;
        void *mem = mmap(nullptr, map_len_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
        if (mem == MAP_FAILED) {
            unmap();
            return std::string("cannot map the framebuffer: ") + strerror(errno);
        }
        map_ = (uint8_t *)mem;
        fb.mem = map_ + (size_t)var.yoffset * fix.line_length + (size_t)var.xoffset * var.bits_per_pixel / 8;
        fb.width = (int)var.xres;
        fb.height = (int)var.yres;
        fb.stride = (int)fix.line_length;
        fb.bpp = (int)var.bits_per_pixel;
        fb.pan_fd = fd_;
        return "";
    }

    void unmap()
    {
        if (map_) munmap(map_, map_len_);
        map_ = nullptr;
        if (fd_ >= 0) close(fd_);
        fd_ = -1;
    }

    // KD_GRAPHICS: the kernel console stops drawing its text and cursor over our screen.
    void set_console_graphics(bool on)
    {
        if (on == console_graphics_) return;
        int tty = open("/dev/tty0", O_RDWR | O_CLOEXEC);
        if (tty < 0) tty = open("/dev/tty1", O_RDWR | O_CLOEXEC);
        if (tty < 0) return;
        if (ioctl(tty, KDSETMODE, on ? KD_GRAPHICS : KD_TEXT) == 0) console_graphics_ = on;
        close(tty);
    }

    // A RetroArch left behind by emulatorlauncher would keep the screen
    static void kill_leftovers() { system("pkill -9 -x retroarch >/dev/null 2>&1"); }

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

    int fd_ = -1;
    uint8_t *map_ = nullptr;
    size_t map_len_ = 0;
    bool console_graphics_ = false;
    pid_t child_ = 0;
    double started_ = 0;
    double next_try_ = 0;
    int failures_ = 0;
    std::string last_error_;
};

} // namespace

std::unique_ptr<Platform> make_recalbox_platform() { return std::make_unique<RecalboxPlatform>(); }
