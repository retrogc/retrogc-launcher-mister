// Watches for the RETROGC card, like retrogc.sh: the device /dev/disk/by-label/RETROGC appears,
// the MiSTer automounter mounts it, we keep it mounted read-only while it is inserted, then it
// disappears. poll() is called from the main loop and never blocks.
#pragma once

#include <string>

class CardMonitor {
public:
    enum class Event { None, Inserted, Removed };

    // |label|: volume label to watch. |simulated_dir|: desktop preview, the "card" is this
    // directory and toggle() inserts / removes it.
    explicit CardMonitor(std::string label = "RETROGC", std::string simulated_dir = {});

    Event poll();

    // Mount point of the inserted card ("" when none).
    const std::string &mount_point() const { return mount_point_; }

    // Desktop preview only.
    void toggle() { sim_inserted_ = !sim_inserted_; }

    // Recalbox, like its retrogc.sh: find the card with blkid when /dev/disk/by-label is missing,
    // and mount it read-only at |own_mount| when nothing automounts it within |wait_s| seconds.
    void set_fallbacks(std::string own_mount, double wait_s)
    {
        own_mount_ = std::move(own_mount);
        mount_wait_ = wait_s;
    }

private:
    enum class State { NoDevice, WaitMount, Mounted };

    void remount_read_only(const char *reason);
    bool device_present();
    void unmount_own();

    std::string device_link_;
    std::string device_;
    std::string mount_point_;
    State state_ = State::NoDevice;
    double last_check_ = 0;

    std::string sim_dir_;
    bool sim_inserted_ = false;
    bool sim_reported_ = false;
    std::string label_;
    std::string own_mount_; // "" = no fallbacks (MiSTer)
    double mount_wait_ = 5;
    double detected_at_ = 0;
    bool mounted_by_us_ = false;
    double last_blkid_ = -10;
};
