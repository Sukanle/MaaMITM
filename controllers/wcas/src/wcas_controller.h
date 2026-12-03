#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "MaaFramework/MaaAPI.h"

#include "wcas_client.h"


struct WCASControllerConfig
{
    std::string socket_path;
    bool win32_vk_code = false;

    /// Window to select after connecting. -1 means "keep the WCAS selection,
    /// otherwise pick the largest window".
    int32_t window_index = -1;
    std::string window_title;
    std::string window_app_id;
    bool auto_select_window = true;

    /// Subscribe to WCAS continuous frames instead of calling capture_sdm for
    /// every screencap. 0 disables the subscription.
    int32_t frames_fps = 0;

    /// Map StopApp to WCAS `stop`. Disable when the host owns the target
    /// lifecycle and only wants to detach.
    bool stop_app_stops_session = true;

    bool verbose = false;
};

class WCASController
{
public:
    explicit WCASController(WCASControllerConfig config);
    ~WCASController();

    WCASController(const WCASController&) = delete;
    WCASController& operator=(const WCASController&) = delete;

    static MaaCustomControllerCallbacks* callbacks();

    /// List windows through a short-lived connection. Used by CLI diagnostics.
    static bool list_windows(const std::string& socket_path, std::vector<WCASWindow>& windows, std::string& error);

private:
    static MaaBool connect(void* arg);
    static MaaBool connected(void* arg);
    static MaaBool request_uuid(void* arg, MaaStringBuffer* buffer);
    static MaaControllerFeature get_features(void* arg);
    static MaaBool start_app(const char* intent, void* arg);
    static MaaBool stop_app(const char* intent, void* arg);
    static MaaBool screencap(void* arg, MaaImageBuffer* buffer);
    static MaaBool click(int32_t x, int32_t y, void* arg);
    static MaaBool swipe(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t duration, void* arg);
    static MaaBool touch_down(int32_t contact, int32_t x, int32_t y, int32_t pressure, void* arg);
    static MaaBool touch_move(int32_t contact, int32_t x, int32_t y, int32_t pressure, void* arg);
    static MaaBool touch_up(int32_t contact, void* arg);
    static MaaBool click_key(int32_t keycode, void* arg);
    static MaaBool input_text(const char* text, void* arg);
    static MaaBool key_down(int32_t keycode, void* arg);
    static MaaBool key_up(int32_t keycode, void* arg);
    static MaaBool scroll(int32_t dx, int32_t dy, void* arg);
    static MaaBool relative_move(int32_t dx, int32_t dy, void* arg);
    static MaaBool shell(const char* cmd, int64_t timeout, void* arg, MaaStringBuffer* buffer);
    static MaaBool inactive(void* arg);
    static MaaBool get_info(void* arg, MaaStringBuffer* buffer);

    bool connect_impl(std::string& error);
    bool rpc(const std::string& method, const json::object& params, json::value& result, std::string& error);
    bool select_window(std::string& error);
    bool start_frames(std::string& error);
    bool refresh_frames_channel(std::string& error);
    void stop_frames();
    bool read_frame(WcasFrame& frame, std::string& error);

    std::string key_name(int32_t keycode) const;
    std::string pointer_button(int32_t contact) const;
    void log(const std::string& message) const;

    WCASControllerConfig config_;
    mutable std::mutex mutex_;
    WcasClient client_;
    std::string uuid_;
    int32_t width_ = 0;
    int32_t height_ = 0;
    double cursor_x_ = 0;
    double cursor_y_ = 0;
    std::atomic_bool connected_ { false };
    bool has_touch_ = false;
    bool has_relative_pointer_ = false;
    bool has_sdm_ = false;
    bool can_input_ = false;
    bool frames_running_ = false;
    int32_t selected_window_ = -1;
    std::string relative_mode_;
    std::chrono::steady_clock::time_point status_time_;
    json::value status_cache_;
    std::chrono::steady_clock::time_point frames_status_time_;
};
