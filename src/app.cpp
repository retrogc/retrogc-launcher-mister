#include "app.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <sys/ioctl.h>
#include <unistd.h>
#include <vector>

#include "card.h"
#include "card_monitor.h"
#include "image.h"
#include "log.h"
#include "lvgl.h"
#include "platform.h"
#include "settings.h"
#include "ui.h"

#ifndef RETROGC_VERSION
#define RETROGC_VERSION "0.0.0"
#endif

namespace {

volatile sig_atomic_t g_quit = 0;
volatile sig_atomic_t g_show = 0;

void on_signal(int sig)
{
    if (sig == SIGUSR1) g_show = 1;
    else g_quit = 1;
}

double now_s()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

uint32_t tick_ms()
{
    return (uint32_t)(now_s() * 1000.0);
}

enum class Action { None, Play, Cancel, Up, Down, Left, Right, Settings, ToggleCard, Quit };

// ------------------------------------------------------------------ input (evdev)

// Reads keyboards and, on the MiSTer, Main_MiSTer's "MiSTer virtual input" (pads mapped to keys
// while the Linux framebuffer is shown: A=Enter, B=Esc, d-pad=arrows, L/R=PgUp/PgDn); on Recalbox,
// gamepads too. Nothing is grabbed: Main_MiSTer (its OSD button / F12 still open the menu) and the
// emulators keep seeing everything.
class EvdevInput {
public:
    ~EvdevInput()
    {
        for (auto &d : devs_) close(d.fd);
    }

    // Also read gamepads (joysticks): A = play, B = back, X / Y / Select = settings, d-pad and
    // left stick = directions. Off on the MiSTer, where Main_MiSTer maps pads to keys itself.
    void set_gamepads(bool on) { gamepads_ = on; }
    // EmulationStation's es_input.cfg: pads it lists use their configured a / b / x / y / start /
    // select buttons (generic pads number their buttons in any order)
    void set_pad_config(const std::string &path)
    {
        std::ifstream f(path);
        std::stringstream ss;
        ss << f.rdbuf();
        pad_config_ = ss.str();
    }

    void poll(std::vector<Action> &out)
    {
        double now = now_s();
        if (now - last_scan_ > 2.0) {
            last_scan_ = now;
            rescan();
        }

        for (size_t i = 0; i < devs_.size(); i++) {
            struct input_event ev;
            ssize_t n;
            while ((n = read(devs_[i].fd, &ev, sizeof(ev))) == (ssize_t)sizeof(ev)) {
                if (ev.type == EV_ABS) {
                    axis(devs_[i], ev.code, ev.value, out);
                    continue;
                }
                if (ev.type != EV_KEY || ev.value == 0) continue;
                bool repeat = ev.value == 2;
                auto mapped = devs_[i].buttons.find(ev.code);
                if (mapped != devs_[i].buttons.end()) {
                    if (!repeat) out.push_back(mapped->second);
                    continue;
                }
                switch (ev.code) {
                case KEY_ENTER:
                case KEY_KPENTER:
                    if (!repeat) out.push_back(Action::Play);
                    break;
                case KEY_SPACE: // pad X
                case KEY_TAB:   // pad Y
                case KEY_S:
                    if (!repeat) out.push_back(Action::Settings);
                    break;
                case KEY_LEFT:
                    out.push_back(Action::Left);
                    break;
                case KEY_RIGHT:
                    out.push_back(Action::Right);
                    break;
                case KEY_ESC:
                case KEY_BACKSPACE:
                    if (!repeat) out.push_back(Action::Cancel);
                    break;
                case KEY_UP:
                case KEY_PAGEUP:
                    out.push_back(Action::Up);
                    break;
                case KEY_DOWN:
                case KEY_PAGEDOWN:
                    out.push_back(Action::Down);
                    break;
                // gamepads
                case BTN_SOUTH:
                case BTN_START:
                    if (!repeat) out.push_back(Action::Play);
                    break;
                case BTN_EAST:
                    if (!repeat) out.push_back(Action::Cancel);
                    break;
                case BTN_NORTH:
                case BTN_WEST:
                case BTN_SELECT:
                    if (!repeat) out.push_back(Action::Settings);
                    break;
                // generic USB pads (no gamepad layout): first buttons
                case BTN_TRIGGER:
                    if (!repeat) out.push_back(Action::Play);
                    break;
                case BTN_THUMB:
                    if (!repeat) out.push_back(Action::Cancel);
                    break;
                case BTN_THUMB2:
                case BTN_TOP:
                    if (!repeat) out.push_back(Action::Settings);
                    break;
                case BTN_DPAD_UP: out.push_back(Action::Up); break;
                case BTN_DPAD_DOWN: out.push_back(Action::Down); break;
                case BTN_DPAD_LEFT: out.push_back(Action::Left); break;
                case BTN_DPAD_RIGHT: out.push_back(Action::Right); break;
                default: break;
                }
            }
            if (n < 0 && errno == ENODEV) { // unplugged, or Main_MiSTer restarted
                close(devs_[i].fd);
                devs_.erase(devs_.begin() + i--);
            }
        }
    }

    // Drops pending events (the button that showed our screen must not also press "Play").
    void flush()
    {
        std::vector<Action> ignored;
        poll(ignored);
    }

private:
    struct Axis {
        int min = 0, max = 0;
        int dir = 0; // -1, 0, 1: last direction sent
    };
    struct Dev {
        int fd;
        std::string node;
        Axis axes[ABS_HAT0Y + 1]; // ABS_X, ABS_Y, ABS_HAT0X, ABS_HAT0Y
        std::map<int, Action> buttons; // from es_input.cfg
    };

    static std::string attr(const std::string &tag, const char *name)
    {
        std::string key = std::string(" ") + name + "=\"";
        size_t p = tag.find(key);
        if (p == std::string::npos) return "";
        p += key.size();
        return tag.substr(p, tag.find('"', p) - p);
    }

    // The <inputConfig> of this pad: same SDL GUID (bus, vendor, product, version; the CRC part is
    // ignored), else the same name.
    std::map<int, Action> pad_buttons(int fd, const char *name) const
    {
        std::map<int, Action> m;
        if (pad_config_.empty()) return m;
        struct input_id id = {};
        ioctl(fd, EVIOCGID, &id);
        char guid[33];
        auto le16 = [](char *o, unsigned v) { sprintf(o, "%02x%02x", v & 0xff, (v >> 8) & 0xff); };
        le16(guid, id.bustype), le16(guid + 4, 0), le16(guid + 8, id.vendor), le16(guid + 12, 0);
        le16(guid + 16, id.product), le16(guid + 20, 0), le16(guid + 24, id.version), le16(guid + 28, 0);

        std::string block, by_name;
        for (size_t p = 0; (p = pad_config_.find("<inputConfig ", p)) != std::string::npos; p++) {
            size_t end = pad_config_.find("</inputConfig>", p);
            std::string b = pad_config_.substr(p, end == std::string::npos ? std::string::npos : end - p);
            std::string head = b.substr(0, b.find('>'));
            if (attr(head, "type") != "joystick") continue;
            std::string g = attr(head, "deviceGUID");
            if (g.size() == 32 && g.compare(0, 4, guid, 4) == 0 && g.compare(8, 24, guid + 8, 24) == 0) {
                block = b;
                break;
            }
            if (by_name.empty() && attr(head, "deviceName") == name) by_name = b;
        }
        if (block.empty()) block = by_name;
        for (size_t p = 0; (p = block.find("<input ", p)) != std::string::npos; p++) {
            std::string tag = block.substr(p, block.find('>', p) - p);
            if (attr(tag, "type") != "button") continue;
            std::string what = attr(tag, "name"), code = attr(tag, "code");
            if (code.empty()) continue;
            int c = atoi(code.c_str());
            if (what == "a" || what == "start") m[c] = Action::Play;
            else if (what == "b") m[c] = Action::Cancel;
            else if (what == "x" || what == "y" || what == "select") m[c] = Action::Settings;
        }
        return m;
    }

    // An axis sends one action when it crosses half its range (edge-triggered, like a key press).
    static void axis(Dev &d, int code, int value, std::vector<Action> &out)
    {
        if (code != ABS_X && code != ABS_Y && code != ABS_HAT0X && code != ABS_HAT0Y) return;
        Axis &a = d.axes[code];
        if (a.max <= a.min) return;
        int center = (a.min + a.max) / 2, half = (a.max - a.min) / 4; // a quarter of the range from the center
        int dir = value < center - half ? -1 : value > center + half ? 1 : 0;
        if (dir == a.dir) return;
        a.dir = dir;
        if (dir == 0) return;
        bool horizontal = code == ABS_X || code == ABS_HAT0X;
        out.push_back(horizontal ? (dir < 0 ? Action::Left : Action::Right) : (dir < 0 ? Action::Up : Action::Down));
    }

    void rescan()
    {
        DIR *d = opendir("/dev/input");
        if (!d) return;
        while (struct dirent *e = readdir(d)) {
            if (strncmp(e->d_name, "event", 5)) continue;
            std::string node = std::string("/dev/input/") + e->d_name;
            if (std::any_of(devs_.begin(), devs_.end(), [&](const Dev &x) { return x.node == node; })) continue;

            int fd = open(node.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) continue;
            char name[128] = {};
            ioctl(fd, EVIOCGNAME(sizeof(name)), name);

            unsigned long keys[KEY_MAX / (8 * sizeof(long)) + 1] = {};
            ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys);
            auto has = [&](int k) { return (keys[k / (8 * sizeof(long))] >> (k % (8 * sizeof(long)))) & 1; };

            bool main_virtual = !strcmp(name, "MiSTer virtual input");
            bool keyboard = has(KEY_ENTER) && has(KEY_A) && has(KEY_Z) && strcmp(name, "retrogc-keyboard") != 0;
            bool gamepad = gamepads_ && (has(BTN_SOUTH) || has(BTN_JOYSTICK));
            if (main_virtual || keyboard || gamepad) {
                logf("Input: %s (%s)%s", node.c_str(), name, gamepad && !keyboard ? " gamepad" : "");
                Dev dev{ fd, node, {}, {} };
                if (gamepad) {
                    dev.buttons = pad_buttons(fd, name);
                    if (!dev.buttons.empty()) logf("Input: %s uses the EmulationStation mapping", name);
                }
                for (int code : { ABS_X, ABS_Y, ABS_HAT0X, ABS_HAT0Y }) {
                    struct input_absinfo info = {};
                    if (gamepad && ioctl(fd, EVIOCGABS(code), &info) == 0) {
                        dev.axes[code].min = info.minimum;
                        dev.axes[code].max = info.maximum;
                    }
                }
                devs_.push_back(dev);
            } else {
                close(fd);
            }
        }
        closedir(d);
    }

    std::vector<Dev> devs_;
    double last_scan_ = -10;
    bool gamepads_ = false;
    std::string pad_config_;
};

// ------------------------------------------------------------------ the launcher

class App {
public:
    explicit App(const Options &o)
        : opt_(o),
          platform_(o.mode == Options::Mode::Device ? make_device_platform() : make_desktop_platform(make_device_platform())),
          monitor_("RETROGC", o.mode == Options::Mode::Device ? "" : o.card_dir)
    {
    }

    int run();

private:
    enum class Phase { Waiting, Countdown, Ready, Playing, Error };

    // display
    bool create_display(int w, int h);
    static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px);

    // flow
    void on_inserted();
    void on_removed();
    void start_game();
    void handle(Action a);
    void update_visibility();
    void tick();
    void refresh();
    void set_waiting();

    int screenshot();

    // settings panel
    void open_settings();
    void close_settings();
    void settings_rows();
    void change_setting(int delta);
    static constexpr int SettingsCount = 4;
    int autostart() const { return opt_.autostart >= -1 ? opt_.autostart : settings_.autostart; }

    Options opt_;
    std::unique_ptr<Platform> platform_;
    Settings settings_;
    std::string config_path_;
    bool settings_open_ = false;
    int settings_sel_ = 0;
    CardMonitor monitor_;
    Ui ui_;
    EvdevInput evdev_;

    lv_display_t *disp_ = nullptr;
    std::vector<uint8_t> shadow_;
    Framebuffer fb_;
    // CRT "super resolutions" (1920x240...): the UI is drawn this many times narrower, each pixel
    // repeated horizontally (fonts have square pixels: drawn at 1920 wide, text would be unreadable)
    int scale_x_ = 1;
    bool visible_ = false; // our screen is what the TV shows
    bool want_show_ = true;
    double next_vis_check_ = 0;
    std::vector<Action> sdl_actions_;

    Phase phase_ = Phase::Waiting;
    bool has_card_ = false;
    Card card_;
    std::string error_;
    bool launched_ = false; // a core was loaded for the inserted card
    double countdown_start_ = 0;
};

App *g_app = nullptr;

bool App::create_display(int w, int h)
{
    ui_.destroy();
    if (disp_) lv_display_delete(disp_);
    disp_ = nullptr;

    if (opt_.mode == Options::Mode::Desktop) {
#if LV_USE_SDL
        disp_ = lv_sdl_window_create(w, h);
        lv_sdl_window_set_title(disp_, "RetroGC MiSTer launcher (preview)");
        lv_indev_t *kb = lv_sdl_keyboard_create();
        lv_group_t *g = lv_group_create();
        lv_indev_set_group(kb, g);

        // Keys go to a hidden object on the top layer (survives screen changes)
        lv_obj_t *catcher = lv_obj_create(lv_layer_top());
        lv_obj_add_flag(catcher, LV_OBJ_FLAG_HIDDEN);
        lv_group_add_obj(g, catcher);
        lv_obj_add_event_cb(
            catcher,
            [](lv_event_t *e) {
                App *app = (App *)lv_event_get_user_data(e);
                uint32_t key = lv_event_get_key(e);
                Action a = Action::None;
                if (key == LV_KEY_ENTER) a = Action::Play;
                else if (key == LV_KEY_ESC || key == LV_KEY_BACKSPACE) a = Action::Cancel;
                else if (key == LV_KEY_UP) a = Action::Up;
                else if (key == LV_KEY_DOWN) a = Action::Down;
                else if (key == LV_KEY_LEFT) a = Action::Left;
                else if (key == LV_KEY_RIGHT) a = Action::Right;
                else if (key == ' ' || key == 's' || key == 'S') a = Action::Settings;
                else if (key == 'i' || key == 'I') a = Action::ToggleCard;
                else if (key == 'q' || key == 'Q') a = Action::Quit;
                if (a != Action::None) app->sdl_actions_.push_back(a);
            },
            LV_EVENT_KEY, this);
#else
        logf("This build has no SDL support (configure with -DRETROGC_SDL=ON)");
        return false;
#endif
    } else {
        disp_ = lv_display_create(w, h);
        lv_display_set_color_format(disp_, LV_COLOR_FORMAT_XRGB8888);
        shadow_.assign((size_t)w * h * 4, 0);
        lv_display_set_buffers(disp_, shadow_.data(), nullptr, (uint32_t)shadow_.size(), LV_DISPLAY_RENDER_MODE_DIRECT);
        lv_display_set_flush_cb(disp_, flush_cb);
        lv_display_set_user_data(disp_, this);
    }

    std::string footer = platform_->name();
    for (auto &c : footer) c = (char)std::toupper((unsigned char)c);
    if (footer == "MISTER") footer = "MISTER FPGA";
    ui_.create(w, h, RETROGC_VERSION, footer, settings_.scanlines);
    if (settings_open_) settings_rows();
    refresh();
    return true;
}

// Copies what LVGL redrew from the RAM buffer to the framebuffer (uncached memory: only write
// the changed rows, never read it back).
void App::flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *)
{
    App *app = (App *)lv_display_get_user_data(disp);
    const Framebuffer &fb = app->fb_;
    if (app->platform_->owns_screen() && app->visible_ && fb.mem) {
        int w = lv_display_get_horizontal_resolution(disp);
        const int k = app->scale_x_;
        int x1 = std::max<int>(0, area->x1), x2 = std::min<int>(std::min(w, fb.width / k) - 1, area->x2);
        int y2 = std::min<int>(fb.height - 1, area->y2);
        if (x2 >= x1) {
            for (int y = std::max<int>(0, area->y1); y <= y2; y++) {
                const uint8_t *src = app->shadow_.data() + ((size_t)y * w + x1) * 4;
                if (k > 1) { // repeat every pixel k times
                    uint8_t *row = fb.mem + (size_t)y * fb.stride;
                    for (int x = x1; x <= x2; x++, src += 4) {
                        uint32_t px;
                        memcpy(&px, src, 4);
                        uint16_t px16 = (uint16_t)(((src[2] & 0xF8) << 8) | ((src[1] & 0xFC) << 3) | (src[0] >> 3));
                        for (int i = 0; i < k; i++) {
                            if (fb.bpp == 32) memcpy(row + ((size_t)x * k + i) * 4, &px, 4);
                            else memcpy(row + ((size_t)x * k + i) * 2, &px16, 2);
                        }
                    }
                } else if (fb.bpp == 32) {
                    memcpy(fb.mem + (size_t)y * fb.stride + x1 * 4, src, (size_t)(x2 - x1 + 1) * 4);
                } else { // RGB565 (16 bpp framebuffers, some Recalbox CRT setups)
                    uint16_t *dst = (uint16_t *)(fb.mem + (size_t)y * fb.stride) + x1;
                    for (int x = x1; x <= x2; x++, src += 4)
                        *dst++ = (uint16_t)(((src[2] & 0xF8) << 8) | ((src[1] & 0xFC) << 3) | (src[0] >> 3));
                }
            }
        }
        if (fb.pan_fd >= 0 && lv_display_flush_is_last(disp)) {
            struct fb_var_screeninfo var;
            if (ioctl(fb.pan_fd, FBIOGET_VSCREENINFO, &var) == 0) ioctl(fb.pan_fd, FBIOPAN_DISPLAY, &var);
        }
    }
    lv_display_flush_ready(disp);
}

void App::set_waiting()
{
    phase_ = Phase::Waiting;
    has_card_ = false;
    error_.clear();
    ui_.set_cover(nullptr);
}

void App::on_inserted()
{
    error_.clear();
    has_card_ = false;

    std::string def = Card::find_definition(monitor_.mount_point());
    if (def.empty()) {
        error_ = "No .rgc card file found on the card.";
    } else if (!Card::load(def, card_, error_)) {
        // error_ set
    } else {
        has_card_ = true;
        logf("Card: %s (%s)", card_.name.c_str(), def.c_str());
        error_ = platform_->card_error(card_);
    }

    Image cover;
    if (has_card_ && !card_.image_path().empty()) {
        std::string err;
        if (!image_load(card_.image_path(), cover, err)) logf("Cover %s: %s", card_.image_path().c_str(), err.c_str());
    }
    ui_.set_cover(cover.empty() ? nullptr : &cover);

    if (!error_.empty()) {
        phase_ = Phase::Error;
        want_show_ = true;
        refresh();
        return;
    }

    if (platform_->owns_screen() && platform_->start_at_once()) {
        start_game();
        return;
    }

    want_show_ = true;
    if (autostart() == 0) {
        start_game();
    } else if (autostart() > 0) {
        phase_ = Phase::Countdown;
        countdown_start_ = now_s();
    } else {
        phase_ = Phase::Ready;
    }
    refresh();
}

void App::on_removed()
{
    if (launched_ && platform_->owns_screen()) {
        platform_->stop_game();
        visible_ = false;
    }
    launched_ = false;
    want_show_ = true;
    set_waiting();
    refresh();
}

void App::start_game()
{
    if (!has_card_) return;

    std::string err = platform_->launch(card_);
    if (!err.empty()) {
        logf("Launch failed: %s", err.c_str());
        error_ = err;
        phase_ = Phase::Error;
        refresh();
        return;
    }
    if (platform_->owns_screen()) visible_ = false; // the game takes the screen

    launched_ = true;
    error_.clear();
    phase_ = Phase::Playing;
    refresh();
}

void App::handle(Action a)
{
    if (a == Action::ToggleCard) {
        monitor_.toggle();
        return;
    }
    if (a == Action::Quit) {
        g_quit = 1;
        return;
    }

    if (settings_open_) {
        switch (a) {
        case Action::Up: settings_sel_ = (settings_sel_ + SettingsCount - 1) % SettingsCount, settings_rows(); break;
        case Action::Down: settings_sel_ = (settings_sel_ + 1) % SettingsCount, settings_rows(); break;
        case Action::Left: change_setting(-1); break;
        case Action::Right:
        case Action::Play: change_setting(1); break;
        case Action::Cancel:
        case Action::Settings: close_settings(); break;
        default: break;
        }
        return;
    }

    switch (a) {
    case Action::Play:
        if (has_card_ && (phase_ == Phase::Countdown || phase_ == Phase::Ready || phase_ == Phase::Error)) start_game();
        break;
    case Action::Cancel:
        if (phase_ == Phase::Countdown) {
            phase_ = Phase::Ready;
            refresh();
        } else if (phase_ == Phase::Playing && !platform_->owns_screen()) {
            phase_ = Phase::Ready; // preview: "the game ended"
            refresh();
        }
        break;
    case Action::Up: ui_.scroll(-1); break;
    case Action::Down: ui_.scroll(1); break;
    case Action::Settings: open_settings(); break;
    default: break;
    }
}

// ------------------------------------------------------------------ settings panel

void App::open_settings()
{
    settings_open_ = true;
    settings_sel_ = 0;
    settings_rows();
}

void App::close_settings()
{
    settings_open_ = false;
    ui_.hide_settings();
}

void App::settings_rows()
{
    auto on_off = [](bool v) { return std::string(v ? "ON" : "OFF"); };
    std::string start = autostart() < 0 ? "OFF" : autostart() == 0 ? "AT ONCE" : std::to_string(autostart()) + " SEC";
    if (opt_.autostart >= -1) start += " (CMD LINE)";
    std::vector<std::string> boot = platform_->boot_choices();

    std::vector<SettingsRow> rows = {
        { "GAME AUTO START", start },
        { platform_->boot_label(), boot[platform_->boot_mode(settings_.show_at_boot)] },
        { "SCANLINES", on_off(settings_.scanlines) },
        { platform_->leave_label(), "" },
    };
    ui_.show_settings(rows, settings_sel_, "A / LEFT / RIGHT: CHANGE  ·  B: CLOSE");
}

void App::change_setting(int delta)
{
    switch (settings_sel_) {
    case 0: {
        static const int steps[] = { -1, 0, 5, 10, 30 };
        int i = 0;
        while (i < 4 && steps[i] != settings_.autostart) i++;
        settings_.autostart = steps[(i + 5 + delta) % 5];
        if (phase_ == Phase::Countdown && settings_.autostart < 0) phase_ = Phase::Ready;
        break;
    }
    case 1: {
        int n = (int)platform_->boot_choices().size();
        platform_->set_boot_mode((platform_->boot_mode(settings_.show_at_boot) + n + delta) % n, settings_.show_at_boot);
        break;
    }
    case 2:
        settings_.scanlines = !settings_.scanlines;
        ui_.set_scanlines(settings_.scanlines);
        break;
    case 3:
        if (delta > 0) {
            close_settings();
            if (platform_->owns_screen()) {
                if (platform_->leave()) g_quit = 1;
                visible_ = false;
            }
        }
        return;
    }

    settings_.save(config_path_);
    settings_rows();
    refresh();
}

// Keeps |visible_| in line with what the TV shows, and takes the screen when asked to.
void App::update_visibility()
{
    if (!platform_->owns_screen()) {
        visible_ = true;
        return;
    }

    if (g_show) {
        g_show = 0;
        want_show_ = true;
    }

    Framebuffer fb;
    switch (platform_->poll_screen(visible_, want_show_, phase_ == Phase::Playing, fb)) {
    case Platform::Screen::Unchanged: break;
    case Platform::Screen::Lost: visible_ = false; break;
    case Platform::Screen::Failed: want_show_ = false; break;
    case Platform::Screen::Shown: {
        bool resized = fb.width != fb_.width || fb.height != fb_.height || !disp_;
        fb_ = fb;
        if (resized) {
            // A 4:3 picture is about 4/3 x height wide: much wider modes are CRT super resolutions
            int natural_w = fb.height * 4 / 3;
            scale_x_ = fb.height < 300 && fb.width >= 2 * natural_w ? std::max(1, (fb.width + natural_w / 2) / natural_w) : 1;
            if (scale_x_ > 1) logf("CRT super resolution: drawing at %dx%d, each pixel %d times", fb.width / scale_x_, fb.height, scale_x_);
            create_display(fb.width / scale_x_, fb.height);
        }
        visible_ = true;
        want_show_ = false;
        evdev_.flush();
        lv_obj_invalidate(lv_screen_active());
        logf("Launcher screen shown (%dx%d, %d bpp)", fb.width, fb.height, fb.bpp);
        break;
    }
    }
}

void App::tick()
{
    // The game ended by itself (Recalbox: the emulator quit): back to the game info
    if (phase_ == Phase::Playing && launched_ && platform_->owns_screen() && !platform_->game_running()) {
        logf("Game ended");
        launched_ = false;
        phase_ = Phase::Ready;
        want_show_ = true;
        refresh();
    }

    if (phase_ == Phase::Countdown) {
        // The countdown only runs while the screen is shown
        // ... and stands still while the settings are open
        if (!visible_ || settings_open_) countdown_start_ = now_s();
        else if (now_s() - countdown_start_ >= autostart()) start_game();
        else refresh();
    }
}

void App::refresh()
{
    UiModel m;
    switch (phase_) {
    case Phase::Waiting: m.state = UiState::Waiting; break;
    case Phase::Countdown: m.state = UiState::Loading; break;
    case Phase::Ready: m.state = UiState::Ready; break;
    case Phase::Playing: m.state = UiState::Playing; break;
    case Phase::Error: m.state = UiState::Error; break;
    }

    if (!has_card_) {
        if (phase_ == Phase::Error) {
            m.title = "Unreadable card";
            m.description = "The card was detected but could not be read.";
        } else {
            m.title = "Insert a game card";
            m.description = "Plug in a Retro Game Card (USB stick or SD card labelled RETROGC). "
                            "The game starts automatically as soon as the card is detected.";
        }
    } else {
        m.title = card_.name;
        m.description = card_.description;
        m.platform = card_.platform;
        std::vector<std::string> by;
        if (!card_.developer.empty()) by.push_back(card_.developer);
        if (!card_.year.empty()) by.push_back(card_.year);
        for (size_t i = 0; i < by.size(); i++) m.byline += (i ? "  ·  " : "") + by[i];

        auto up = [](std::string s) {
            for (auto &c : s) c = (char)std::toupper((unsigned char)c);
            return s;
        };
        if (!card_.genre.empty()) m.tags.push_back(up(card_.genre));
        if (!card_.players.empty()) {
            std::string p = up(card_.players);
            m.tags.push_back(p.find("PLAYER") != std::string::npos ? p : p == "1" ? "1 PLAYER" : p + " PLAYERS");
        }
        std::string tag = platform_->card_tag(card_);
        if (!tag.empty()) m.tags.push_back(tag);
    }

    m.error = error_;
    m.progress = -1;
    const std::string menu_hint = "X: SETTINGS" + (platform_->menu_hint().empty() ? "" : "  ·  " + platform_->menu_hint());
    switch (phase_) {
    case Phase::Waiting:
        m.detail = "Waiting for a card…";
        m.hint = menu_hint;
        break;
    case Phase::Countdown: {
        double left = std::max(0.0, autostart() - (now_s() - countdown_start_));
        char buf[64];
        snprintf(buf, sizeof(buf), "Starting in %d…", (int)left + 1);
        m.detail = buf;
        m.progress = std::clamp((int)(100 * (1.0 - left / std::max(1, autostart()))), 0, 100);
        m.hint = "A: PLAY NOW  ·  B: CANCEL  ·  X: SETTINGS";
        break;
    }
    case Phase::Ready:
        m.detail = "Press A to play.";
        m.progress = 100;
        m.hint = "A: PLAY  ·  " + menu_hint;
        break;
    case Phase::Playing:
        m.detail = std::string("Running on ") + platform_->name();
        m.progress = 100;
        m.hint = menu_hint;
        break;
    case Phase::Error:
        m.detail = "Can't start the game";
        m.progress = 0;
        m.hint = has_card_ ? "A: RETRY  ·  " + menu_hint : menu_hint;
        break;
    }

    ui_.update(m);
}

int App::screenshot()
{
    if (!create_display(opt_.width, opt_.height)) return 1;

    if (!opt_.card_dir.empty() && opt_.shot_state != "waiting") {
        monitor_.toggle();
        if (monitor_.poll() == CardMonitor::Event::Inserted) on_inserted();
        if (opt_.shot_state == "ready") phase_ = Phase::Ready;
        else if (opt_.shot_state == "playing") phase_ = Phase::Playing;
        else if (opt_.shot_state == "error") {
            error_ = "MiSTer ROM not found on the card: games/nes/missing.nes";
            phase_ = Phase::Error;
        } else if (opt_.shot_state == "loading") {
            phase_ = Phase::Countdown;
            countdown_start_ = now_s() - 2;
        }
        refresh();
    }
    if (opt_.shot_state == "settings") open_settings();

    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(disp_);
    lv_refr_now(disp_);
    if (!image_save_png(opt_.screenshot, shadow_.data(), opt_.width, opt_.height, opt_.width * 4)) {
        logf("Cannot write %s", opt_.screenshot.c_str());
        return 1;
    }
    logf("Saved %s (%dx%d)", opt_.screenshot.c_str(), opt_.width, opt_.height);
    return 0;
}

int App::run()
{
    config_path_ = !opt_.config.empty() ? opt_.config : platform_->default_config();
    if (settings_.load(config_path_)) logf("Settings: %s", config_path_.c_str());
    if (platform_->owns_screen()) want_show_ = settings_.show_at_boot;

    lv_init();
    lv_tick_set_cb(tick_ms);

    if (opt_.mode == Options::Mode::Screenshot) return screenshot();

    if (platform_->owns_screen()) {
        // The display is created when the screen is first shown (its size depends on the video mode).
        if (!platform_->init()) return 1;
        if (!platform_->card_own_mount().empty()) monitor_.set_fallbacks(platform_->card_own_mount(), 5);
        evdev_.set_gamepads(platform_->read_gamepads());
        if (!platform_->pad_config().empty()) evdev_.set_pad_config(platform_->pad_config());
    } else {
        if (!create_display(opt_.width, opt_.height)) return 1;
        if (!opt_.card_dir.empty()) logf("Preview: press I to insert / remove the card, Enter = A, Esc = B, Q quits");
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGUSR1, on_signal);

    while (!g_quit) {
        update_visibility();

        uint32_t idle = disp_ ? lv_timer_handler() : 50;

        std::vector<Action> actions;
        if (platform_->owns_screen()) {
            evdev_.poll(actions);
            if (!visible_) actions.clear();
        } else {
            actions.swap(sdl_actions_);
        }
        for (Action a : actions) handle(a);

        switch (monitor_.poll()) {
        case CardMonitor::Event::Inserted: on_inserted(); break;
        case CardMonitor::Event::Removed: on_removed(); break;
        case CardMonitor::Event::None: break;
        }

        tick();
        usleep(std::min<uint32_t>(std::max<uint32_t>(idle, 1), 10) * 1000);
    }

    logf("Exiting");
    if (platform_->owns_screen()) platform_->shutdown(visible_, launched_);
    ui_.destroy();
    return 0;
}

} // namespace

int run_app(const Options &options)
{
    App app(options);
    g_app = &app;
    return app.run();
}
