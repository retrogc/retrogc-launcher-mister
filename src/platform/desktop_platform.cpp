// The desktop preview (SDL window) and --screenshot: always shown, starts nothing. Labels, hints
// and card checks come from the platform being previewed (|target_|), which is never
// initialised: only its side-effect free methods are called.

#include <cctype>

#include "card.h"
#include "log.h"
#include "platform.h"

namespace {

class DesktopPlatform : public Platform {
public:
    explicit DesktopPlatform(std::unique_ptr<Platform> target) : target_(std::move(target)) {}

    const char *name() const override { return target_->name(); }
    std::string default_config() const override
    {
        std::string n = target_->name();
        for (auto &c : n) c = (char)std::tolower((unsigned char)c);
        return "retrogc-" + n + ".ini"; // in the current directory
    }
    bool owns_screen() const override { return false; }

    Screen poll_screen(bool, bool, bool, Framebuffer &) override { return Screen::Unchanged; }

    std::string card_error(const Card &card) const override { return target_->card_error(card); }
    std::string card_tag(const Card &card) const override { return target_->card_tag(card); }

    std::string launch(const Card &card) override
    {
        logf("Preview: would start %s on %s", card.name.c_str(), target_->name());
        return "";
    }

    std::string boot_label() const override { return target_->boot_label(); }
    std::vector<std::string> boot_choices() const override { return target_->boot_choices(); }
    int boot_mode(bool show_at_boot) const override
    {
        return disabled_ ? (int)target_->boot_choices().size() - 1 : show_at_boot ? 0 : 1;
    }

    void set_boot_mode(int mode, bool &show_at_boot) override
    {
        // No boot hook to change here: the last choice is "disabled"
        disabled_ = mode == (int)target_->boot_choices().size() - 1;
        if (!disabled_) show_at_boot = mode == 0;
    }

    std::string leave_label() const override { return target_->leave_label(); }
    bool leave() override { return false; }
    std::string menu_hint() const override { return target_->menu_hint(); }

private:
    std::unique_ptr<Platform> target_;
    bool disabled_ = false;
};

} // namespace

std::unique_ptr<Platform> make_desktop_platform(std::unique_ptr<Platform> target)
{
    return std::make_unique<DesktopPlatform>(std::move(target));
}
