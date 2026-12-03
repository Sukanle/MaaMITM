#include "wcas_controller.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>

#include <linux/input-event-codes.h>

namespace
{

WCASController* self(void* arg)
{
    return static_cast<WCASController*>(arg);
}

bool contains_ci(std::string_view haystack, std::string_view needle)
{
    if (needle.empty()) {
        return true;
    }
    const auto it = std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end(), [](char lhs, char rhs) {
        return tolower(static_cast<unsigned char>(lhs)) == tolower(static_cast<unsigned char>(rhs));
    });
    return it != haystack.end();
}

int64_t window_area(const WCASWindow& window)
{
    return static_cast<int64_t>(window.width) * window.height;
}

bool parse_window_list(const json::value& result, std::vector<WCASWindow>& windows, std::string& error)
{
    if (!result.is_array()) {
        error = "window.list returned a non-array";
        return false;
    }

    windows.clear();
    for (const auto& item : result.as_array()) {
        if (!item.is_object()) {
            continue;
        }
        const auto& object = item.as_object();
        WCASWindow window;
        if (auto it = object.find("index"); it) {
            window.index = static_cast<int32_t>(it->as_integer());
        }
        if (auto it = object.find("app_id"); it) {
            window.app_id = it->as_string();
        }
        if (auto it = object.find("title"); it) {
            window.title = it->as_string();
        }
        if (auto it = object.find("width"); it) {
            window.width = static_cast<int32_t>(it->as_integer());
        }
        if (auto it = object.find("height"); it) {
            window.height = static_cast<int32_t>(it->as_integer());
        }
        if (auto it = object.find("pid"); it) {
            window.pid = static_cast<int32_t>(it->as_integer());
        }
        if (auto it = object.find("selected"); it) {
            window.selected = it->as_boolean();
        }
        windows.push_back(std::move(window));
    }
    return true;
}

} // namespace

WCASController::WCASController(WCASControllerConfig config)
    : config_(std::move(config))
    , client_(config_.socket_path)
{
}

WCASController::~WCASController()
{
    stop_frames();
    client_.close();
}

MaaCustomControllerCallbacks* WCASController::callbacks()
{
    static MaaCustomControllerCallbacks callbacks {
        .connect = &WCASController::connect,
        .connected = &WCASController::connected,
        .request_uuid = &WCASController::request_uuid,
        .get_features = &WCASController::get_features,
        .start_app = &WCASController::start_app,
        .stop_app = &WCASController::stop_app,
        .screencap = &WCASController::screencap,
        .click = &WCASController::click,
        .swipe = &WCASController::swipe,
        .touch_down = &WCASController::touch_down,
        .touch_move = &WCASController::touch_move,
        .touch_up = &WCASController::touch_up,
        .click_key = &WCASController::click_key,
        .input_text = &WCASController::input_text,
        .key_down = &WCASController::key_down,
        .key_up = &WCASController::key_up,
        .scroll = &WCASController::scroll,
        .relative_move = &WCASController::relative_move,
        .shell = &WCASController::shell,
        .inactive = &WCASController::inactive,
        .get_info = &WCASController::get_info,
    };
    return &callbacks;
}

void WCASController::log(const std::string& message) const
{
    fprintf(stderr, "[wcas_maa] %s\n", message.c_str());
}

bool WCASController::rpc(const std::string& method, const json::object& params, json::value& result, std::string& error)
{
    if (!client_.call(method, params, result, error)) {
        if (!client_.is_connected()) {
            connected_.store(false, std::memory_order_release);
        }
        log(method + ": " + error);
        return false;
    }
    return true;
}

bool WCASController::connect_impl(std::string& error)
{
    if (!client_.connect(error)) {
        return false;
    }

    json::value hello;
    if (!rpc("hello", json::object { }, hello, error) || !hello.is_object()) {
        if (error.empty()) {
            error = "WCAS hello returned an unexpected payload";
        }
        return false;
    }

    const auto& hello_object = hello.as_object();

    has_sdm_ = false;
    can_input_ = false;
    has_touch_ = false;
    has_relative_pointer_ = false;

    if (auto caps_it = hello_object.find("capabilities"); caps_it && caps_it->is_array()) {
        for (const auto& capability : caps_it->as_array()) {
            if (!capability.is_string()) {
                continue;
            }
            const std::string name = capability.as_string();
            if (name == "sdm") {
                has_sdm_ = true;
            }
            else if (name == "input" || name == "pointer" || name == "keyboard") {
                can_input_ = true;
            }
        }
    }

    if (auto frame_it = hello_object.find("frame"); frame_it && frame_it->is_object()) {
        const auto& frame = frame_it->as_object();
        if (auto width_it = frame.find("width"); width_it) {
            width_ = static_cast<int32_t>(width_it->as_integer());
        }
        if (auto height_it = frame.find("height"); height_it) {
            height_ = static_cast<int32_t>(height_it->as_integer());
        }
    }
    if (auto pid_it = hello_object.find("pid"); pid_it) {
        uuid_ = "wcas-" + pid_it->to_string();
    }
    else {
        uuid_ = "wcas";
    }
    if (auto touch_it = hello_object.find("touch"); touch_it) {
        has_touch_ = touch_it->as_boolean();
    }
    if (auto relative_it = hello_object.find("relative_pointer"); relative_it) {
        has_relative_pointer_ = relative_it->as_boolean();
    }

    cursor_x_ = width_ / 2.0;
    cursor_y_ = height_ / 2.0;

    if (config_.verbose) {
        log("connected to " + client_.socket_path()
            + " transport=" + (hello_object.contains("transport") ? hello_object.at("transport").as_string() : "unknown")
            + " touch=" + (has_touch_ ? "yes" : "no") + " relative_pointer=" + (has_relative_pointer_ ? "yes" : "no")
            + " sdm=" + (has_sdm_ ? "yes" : "no"));
    }
    if (!has_sdm_) {
        log("warning: WCAS did not advertise the sdm capability; screencap will fail");
    }

    if (config_.frames_fps > 0) {
        std::string frames_error;
        if (!start_frames(frames_error)) {
            log("warning: frames.subscribe failed, falling back to capture_sdm: " + frames_error);
        }
    }

    if (config_.auto_select_window) {
        std::string window_error;
        if (!select_window(window_error)) {
            const bool explicit_target = config_.window_index >= 0 || !config_.window_title.empty() || !config_.window_app_id.empty();
            if (explicit_target) {
                error = "window selection failed: " + window_error;
                return false;
            }
            log("warning: window selection failed: " + window_error);
        }
    }

    if (!client_.is_connected()) {
        error = "WCAS connection closed during setup";
        return false;
    }

    connected_.store(true, std::memory_order_release);
    return true;
}

MaaBool WCASController::connect(void* arg)
{
    auto* controller = self(arg);
    if (!controller) {
        return false;
    }

    std::lock_guard lock(controller->mutex_);
    controller->connected_.store(false, std::memory_order_release);
    controller->stop_frames();
    controller->client_.close();
    controller->selected_window_ = -1;
    controller->relative_mode_.clear();
    controller->status_cache_ = { };
    controller->status_time_ = { };

    std::string error;
    if (!controller->connect_impl(error)) {
        controller->log("connect failed: " + error);
        controller->client_.close();
        return false;
    }
    return true;
}

MaaBool WCASController::connected(void* arg)
{
    const auto* controller = self(arg);
    return controller && controller->connected_.load(std::memory_order_acquire);
}

MaaBool WCASController::request_uuid(void* arg, MaaStringBuffer* buffer)
{
    auto* controller = self(arg);
    if (!controller || !buffer) {
        return false;
    }
    std::lock_guard lock(controller->mutex_);
    return MaaStringBufferSet(buffer, controller->uuid_.c_str());
}

MaaControllerFeature WCASController::get_features(void* arg)
{
    std::ignore = arg;
    return MaaControllerFeature_UseMouseDownAndUpInsteadOfClick | MaaControllerFeature_UseKeyboardDownAndUpInsteadOfClick;
}

MaaBool WCASController::start_app(const char* intent, void* arg)
{
    std::ignore = intent;
    auto* controller = self(arg);
    if (!controller) {
        return false;
    }
    std::lock_guard lock(controller->mutex_);
    if (!controller->connected_.load(std::memory_order_acquire)) {
        return false;
    }

    // The WCAS process owns the target lifecycle, so StartApp is idempotent:
    // succeed only when the already-launched target is still alive.
    json::value status;
    std::string error;
    if (!controller->rpc("status", json::object { }, status, error) || !status.is_object()) {
        return false;
    }
    const auto& object = status.as_object();
    const auto alive_it = object.find("alive");
    return alive_it && alive_it->as_boolean();
}

MaaBool WCASController::stop_app(const char* intent, void* arg)
{
    std::ignore = intent;
    auto* controller = self(arg);
    if (!controller) {
        return false;
    }
    std::lock_guard lock(controller->mutex_);
    if (!controller->config_.stop_app_stops_session) {
        if (controller->config_.verbose) {
            controller->log("StopApp requested; leaving the WCAS session running");
        }
        return true;
    }

    controller->stop_frames();
    json::value result;
    std::string error;
    if (!controller->rpc("stop", json::object { }, result, error)) {
        return false;
    }
    controller->connected_.store(false, std::memory_order_release);
    return true;
}

MaaBool WCASController::screencap(void* arg, MaaImageBuffer* buffer)
{
    auto* controller = self(arg);
    if (!controller || !buffer) {
        return false;
    }

    std::lock_guard lock(controller->mutex_);
    WcasFrame frame;
    std::string error;
    const bool ok = controller->read_frame(frame, error);
    if (!ok) {
        if (!controller->client_.is_connected()) {
            controller->connected_.store(false, std::memory_order_release);
        }
        controller->log("screencap failed: " + error);
        return false;
    }

    // MaaImageBufferSetRawData takes an OpenCV type code; CV_8UC3 is 16.
    constexpr int32_t kMaaImageTypeBgr8 = 16;
    controller->width_ = frame.width;
    controller->height_ = frame.height;
    return MaaImageBufferSetRawData(buffer, frame.bgr.data(), frame.width, frame.height, kMaaImageTypeBgr8);
}

bool WCASController::read_frame(WcasFrame& frame, std::string& error)
{
    if (!frames_running_ || !client_.has_channel()) {
        return client_.capture(frame, error);
    }

    bool frames_healthy = true;
    const auto now = std::chrono::steady_clock::now();
    if (now - frames_status_time_ >= std::chrono::seconds(1)) {
        std::string status_error;
        if (!refresh_frames_channel(status_error)) {
            if (config_.verbose) {
                log("frames.status failed: " + status_error);
            }
            frames_healthy = false;
        }
    }

    if (frames_healthy) {
        // A subscribed channel can briefly have no ready slot while the pump is
        // writing. Retry before falling back.
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (client_.read_channel(frame, error)) {
                return true;
            }
            if (attempt + 1 < 3) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
    }

    // Do not call capture_sdm while the WCAS pump is still running: two
    // concurrent capture paths on the WCAS side are not guaranteed to be safe.
    if (config_.verbose) {
        log("subscribed frame unavailable, restarting with capture_sdm: " + error);
    }
    stop_frames();
    const bool ok = client_.capture(frame, error);
    if (config_.frames_fps > 0) {
        std::string restart_error;
        if (!start_frames(restart_error) && config_.verbose) {
            log("failed to restart frames.subscribe: " + restart_error);
        }
    }
    return ok;
}

bool WCASController::start_frames(std::string& error)
{
    json::value result;
    if (!rpc("frames.subscribe", json::object { { "fps", config_.frames_fps } }, result, error)) {
        return false;
    }
    if (!result.is_object()) {
        error = "frames.subscribe returned a non-object";
        return false;
    }

    const auto& object = result.as_object();
    const auto channel_it = object.find("channel");
    if (!channel_it || !channel_it->is_string()) {
        error = "frames.subscribe did not return an SDM channel";
        return false;
    }
    if (!client_.open_channel(channel_it->as_string(), error)) {
        return false;
    }

    frames_running_ = true;
    frames_status_time_ = std::chrono::steady_clock::now();
    if (config_.verbose) {
        log("subscribed to WCAS frames at " + std::to_string(config_.frames_fps) + " fps");
    }
    return true;
}

bool WCASController::refresh_frames_channel(std::string& error)
{
    json::value result;
    if (!rpc("frames.status", json::object { }, result, error)) {
        return false;
    }
    if (!result.is_object()) {
        error = "frames.status returned a non-object";
        return false;
    }

    const auto& object = result.as_object();
    if (auto it = object.find("running"); it && !it->as_boolean()) {
        error = "WCAS frame pump is not running";
        return false;
    }

    const auto channel_it = object.find("channel");
    if (!channel_it || !channel_it->is_string()) {
        error = "frames.status did not return a channel";
        return false;
    }

    const std::string channel = channel_it->as_string();
    if (channel != client_.channel_name()) {
        // WCAS recreates the SDM segment when the frame grows beyond the
        // current slot size; follow the new channel instead of reading stale
        // frames from the old mapping.
        if (!client_.open_channel(channel, error)) {
            return false;
        }
        if (config_.verbose) {
            log("SDM channel changed to " + channel);
        }
    }

    frames_status_time_ = std::chrono::steady_clock::now();
    return true;
}

void WCASController::stop_frames()
{
    if (!frames_running_) {
        return;
    }
    frames_running_ = false;
    if (!client_.is_connected()) {
        return;
    }

    json::value result;
    std::string error;
    if (!client_.call("frames.unsubscribe", json::object { }, result, error) && config_.verbose) {
        log("frames.unsubscribe failed: " + error);
    }
}

bool WCASController::select_window(std::string& error)
{
    json::value result;
    if (!rpc("window.list", json::object { }, result, error)) {
        return false;
    }

    std::vector<WCASWindow> windows;
    if (!parse_window_list(result, windows, error)) {
        return false;
    }

    if (windows.empty()) {
        if (config_.verbose) {
            log("WCAS reported no windows yet; keeping the current target");
        }
        return true;
    }

    int32_t pick = -1;
    if (config_.window_index >= 0) {
        const auto it =
            std::find_if(windows.begin(), windows.end(), [this](const WCASWindow& window) { return window.index == config_.window_index; });
        if (it == windows.end()) {
            error = "window index " + std::to_string(config_.window_index) + " not found";
            return false;
        }
        pick = it->index;
    }
    else if (!config_.window_title.empty() || !config_.window_app_id.empty()) {
        const WCASWindow* match = nullptr;
        for (const auto& window : windows) {
            if (!contains_ci(window.title, config_.window_title) || !contains_ci(window.app_id, config_.window_app_id)) {
                continue;
            }
            if (!match || window_area(window) > window_area(*match)) {
                match = &window;
            }
        }
        if (!match) {
            error = "no window matches the requested title/app_id";
            return false;
        }
        pick = match->index;
    }
    else {
        // Launchers often expose zero-sized helper surfaces and may leave the
        // WCAS selection on one of them. Ignore those when preserving a
        // selection, and fall back to the largest window.
        const WCASWindow* match = nullptr;
        for (const auto& window : windows) {
            if (!window.selected || window_area(window) <= 0) {
                continue;
            }
            if (!match || window_area(window) > window_area(*match)) {
                match = &window;
            }
        }
        if (!match) {
            for (const auto& window : windows) {
                if (!match || window_area(window) > window_area(*match)) {
                    match = &window;
                }
            }
        }
        pick = match->index;
    }

    const auto target = std::find_if(windows.begin(), windows.end(), [pick](const WCASWindow& window) { return window.index == pick; });
    if (target != windows.end() && target->selected) {
        selected_window_ = pick;
        return true;
    }

    json::value select_result;
    if (!rpc("window.select", json::object { { "index", pick } }, select_result, error)) {
        return false;
    }
    selected_window_ = pick;
    if (config_.verbose && target != windows.end()) {
        log("selected window " + std::to_string(pick) + " \"" + target->title + "\" (" + std::to_string(target->width) + "x"
            + std::to_string(target->height) + ")");
    }
    return true;
}

MaaBool WCASController::click(int32_t x, int32_t y, void* arg)
{
    auto* controller = self(arg);
    if (!controller) {
        return false;
    }
    std::lock_guard lock(controller->mutex_);
    json::value result;
    std::string error;
    if (!controller->rpc("pointer.click", json::object { { "x", x }, { "y", y } }, result, error)) {
        return false;
    }
    controller->cursor_x_ = x;
    controller->cursor_y_ = y;
    return true;
}

MaaBool WCASController::swipe(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t duration, void* arg)
{
    auto* controller = self(arg);
    if (!controller) {
        return false;
    }
    std::lock_guard lock(controller->mutex_);
    json::value result;
    std::string error;
    if (!controller->rpc(
            "pointer.drag",
            json::object {
                { "from_x", x1 },
                { "from_y", y1 },
                { "to_x", x2 },
                { "to_y", y2 },
                { "hold_ms", std::max<int32_t>(0, duration) },
            },
            result,
            error)) {
        return false;
    }
    controller->cursor_x_ = x2;
    controller->cursor_y_ = y2;
    return true;
}

MaaBool WCASController::touch_down(int32_t contact, int32_t x, int32_t y, int32_t pressure, void* arg)
{
    std::ignore = pressure;
    auto* controller = self(arg);
    if (!controller) {
        return false;
    }
    std::lock_guard lock(controller->mutex_);
    json::value result;
    std::string error;
    if (controller->has_touch_) {
        if (!controller->rpc("touch.down", json::object { { "contact", contact }, { "x", x }, { "y", y } }, result, error)) {
            return false;
        }
    }
    else if (!controller->rpc(
                 "pointer.down",
                 json::object { { "x", x }, { "y", y }, { "button", controller->pointer_button(contact) } },
                 result,
                 error)) {
        return false;
    }
    controller->cursor_x_ = x;
    controller->cursor_y_ = y;
    return true;
}

MaaBool WCASController::touch_move(int32_t contact, int32_t x, int32_t y, int32_t pressure, void* arg)
{
    std::ignore = pressure;
    auto* controller = self(arg);
    if (!controller) {
        return false;
    }
    std::lock_guard lock(controller->mutex_);
    json::value result;
    std::string error;
    if (controller->has_touch_) {
        if (!controller->rpc("touch.move", json::object { { "contact", contact }, { "x", x }, { "y", y } }, result, error)) {
            return false;
        }
    }
    else if (!controller->rpc("pointer.move", json::object { { "x", x }, { "y", y } }, result, error)) {
        return false;
    }
    controller->cursor_x_ = x;
    controller->cursor_y_ = y;
    return true;
}

MaaBool WCASController::touch_up(int32_t contact, void* arg)
{
    auto* controller = self(arg);
    if (!controller) {
        return false;
    }
    std::lock_guard lock(controller->mutex_);
    json::value result;
    std::string error;
    if (controller->has_touch_) {
        return controller->rpc("touch.up", json::object { { "contact", contact } }, result, error);
    }
    return controller->rpc("pointer.up", json::object { { "button", controller->pointer_button(contact) } }, result, error);
}

MaaBool WCASController::click_key(int32_t keycode, void* arg)
{
    auto* controller = self(arg);
    if (!controller) {
        return false;
    }
    std::lock_guard lock(controller->mutex_);
    const std::string key = controller->key_name(keycode);
    if (key.empty()) {
        return false;
    }
    json::value result;
    std::string error;
    return controller->rpc("key", json::object { { "combo", key }, { "hold_ms", 50 } }, result, error);
}

MaaBool WCASController::input_text(const char* text, void* arg)
{
    auto* controller = self(arg);
    if (!controller || !text) {
        return false;
    }
    std::lock_guard lock(controller->mutex_);
    json::value result;
    std::string error;
    return controller->rpc("type", json::object { { "text", text } }, result, error);
}

MaaBool WCASController::key_down(int32_t keycode, void* arg)
{
    auto* controller = self(arg);
    if (!controller) {
        return false;
    }
    std::lock_guard lock(controller->mutex_);
    const std::string key = controller->key_name(keycode);
    if (key.empty()) {
        return false;
    }
    json::value result;
    std::string error;
    return controller->rpc("key.down", json::object { { "combo", key } }, result, error);
}

MaaBool WCASController::key_up(int32_t keycode, void* arg)
{
    auto* controller = self(arg);
    if (!controller) {
        return false;
    }
    std::lock_guard lock(controller->mutex_);
    const std::string key = controller->key_name(keycode);
    if (key.empty()) {
        return false;
    }
    json::value result;
    std::string error;
    return controller->rpc("key.up", json::object { { "combo", key } }, result, error);
}

MaaBool WCASController::scroll(int32_t dx, int32_t dy, void* arg)
{
    auto* controller = self(arg);
    if (!controller) {
        return false;
    }
    std::lock_guard lock(controller->mutex_);
    json::value result;
    std::string error;
    return controller->rpc(
        "pointer.scroll",
        json::object {
            { "x", static_cast<int32_t>(controller->cursor_x_) },
            { "y", static_cast<int32_t>(controller->cursor_y_) },
            { "dx", dx },
            { "dy", dy },
        },
        result,
        error);
}

MaaBool WCASController::relative_move(int32_t dx, int32_t dy, void* arg)
{
    auto* controller = self(arg);
    if (!controller) {
        return false;
    }
    std::lock_guard lock(controller->mutex_);
    json::value result;
    std::string error;
    if (!controller->rpc("pointer.relative", json::object { { "dx", dx }, { "dy", dy } }, result, error)) {
        return false;
    }

    std::string mode = "unknown";
    if (result.is_object()) {
        const auto& object = result.as_object();
        if (auto it = object.find("mode"); it && it->is_string()) {
            mode = it->as_string();
        }
    }
    if (mode != controller->relative_mode_) {
        controller->relative_mode_ = mode;
        if (mode != "relative") {
            controller->log("relative pointer degraded to mode=" + mode);
        }
        else if (controller->config_.verbose) {
            controller->log("relative pointer mode=relative");
        }
    }
    return true;
}

MaaBool WCASController::shell(const char* cmd, int64_t timeout, void* arg, MaaStringBuffer* buffer)
{
    std::ignore = cmd;
    std::ignore = timeout;
    std::ignore = arg;
    std::ignore = buffer;
    return false;
}

MaaBool WCASController::inactive(void* arg)
{
    auto* controller = self(arg);
    if (!controller) {
        return false;
    }
    // Called when the tasker goes idle. Drop the frame subscription so WCAS stops
    // writing shared memory while nothing is reading; the next screencap will
    // capture on demand and resubscribe when frames_fps is set.
    std::lock_guard lock(controller->mutex_);
    controller->stop_frames();
    return true;
}

MaaBool WCASController::get_info(void* arg, MaaStringBuffer* buffer)
{
    auto* controller = self(arg);
    if (!controller || !buffer) {
        return false;
    }

    std::lock_guard lock(controller->mutex_);
    json::object info {
        { "adapter", "wcas" },
        { "socket", controller->client_.socket_path() },
        { "uuid", controller->uuid_ },
        { "connected", controller->connected_.load(std::memory_order_acquire) },
        { "window_index", controller->selected_window_ },
        { "frames_subscribed", controller->frames_running_ },
        { "sdm_channel", controller->client_.channel_name() },
        { "relative_mode", controller->relative_mode_ },
        { "capabilities",
          json::object {
              { "sdm", controller->has_sdm_ },
              { "input", controller->can_input_ },
              { "touch", controller->has_touch_ },
              { "relative_pointer", controller->has_relative_pointer_ },
          } },
    };

    if (controller->connected_.load(std::memory_order_acquire)) {
        // get_info() is called for every controller action notification, so
        // reuse a recent status snapshot instead of adding an RPC to each
        // click, swipe and screencap.
        constexpr auto kStatusTtl = std::chrono::seconds(1);
        const auto now = std::chrono::steady_clock::now();
        if (!controller->status_cache_.is_object() || now - controller->status_time_ >= kStatusTtl) {
            json::value status;
            std::string error;
            if (controller->rpc("status", json::object { }, status, error)) {
                controller->status_cache_ = std::move(status);
                controller->status_time_ = now;
            }
            else {
                controller->status_cache_ = json::object { { "error", error } };
                controller->status_time_ = now;
            }
        }
        info["status"] = controller->status_cache_;
    }

    const std::string text = json::value(std::move(info)).to_string();
    return MaaStringBufferSet(buffer, text.c_str());
}

bool WCASController::list_windows(const std::string& socket_path, std::vector<WCASWindow>& windows, std::string& error)
{
    WcasClient client(socket_path);
    if (!client.connect(error)) {
        return false;
    }

    json::value hello;
    if (!client.call("hello", json::object { }, hello, error)) {
        return false;
    }

    json::value result;
    if (!client.call("window.list", json::object { }, result, error)) {
        return false;
    }
    return parse_window_list(result, windows, error);
}

std::string WCASController::pointer_button(int32_t contact) const
{
    switch (contact) {
    case 1:
        return "right";
    case 2:
        return "middle";
    default:
        return "left";
    }
}

std::string WCASController::key_name(int32_t keycode) const
{
    if (config_.win32_vk_code) {
        switch (keycode) {
        case 0x08:
            return "BackSpace";
        case 0x09:
            return "Tab";
        case 0x0D:
            return "Return";
        case 0x1B:
            return "Escape";
        case 0x20:
            return "space";
        case 0x21:
            return "PageUp";
        case 0x22:
            return "PageDown";
        case 0x23:
            return "End";
        case 0x24:
            return "Home";
        case 0x25:
            return "Left";
        case 0x26:
            return "Up";
        case 0x27:
            return "Right";
        case 0x28:
            return "Down";
        case 0x2D:
            return "Insert";
        case 0x2E:
            return "Delete";
        case 0x10:
            return "Shift";
        case 0x11:
            return "Control";
        case 0x12:
            return "Alt";
        case 0x5B:
            return "Super";
        default:
            break;
        }
        if (keycode >= 'A' && keycode <= 'Z') {
            return std::string(1, static_cast<char>(tolower(keycode)));
        }
        if (keycode >= '0' && keycode <= '9') {
            return std::string(1, static_cast<char>(keycode));
        }
        if (keycode >= 0x70 && keycode <= 0x7B) {
            return "F" + std::to_string(keycode - 0x6F);
        }
        return { };
    }

    switch (keycode) {
    case KEY_ESC:
        return "Escape";
    case KEY_TAB:
        return "Tab";
    case KEY_ENTER:
        return "Return";
    case KEY_SPACE:
        return "space";
    case KEY_BACKSPACE:
        return "BackSpace";
    case KEY_DELETE:
        return "Delete";
    case KEY_INSERT:
        return "Insert";
    case KEY_HOME:
        return "Home";
    case KEY_END:
        return "End";
    case KEY_PAGEUP:
        return "PageUp";
    case KEY_PAGEDOWN:
        return "PageDown";
    case KEY_LEFT:
        return "Left";
    case KEY_RIGHT:
        return "Right";
    case KEY_UP:
        return "Up";
    case KEY_DOWN:
        return "Down";
    case KEY_LEFTSHIFT:
    case KEY_RIGHTSHIFT:
        return "Shift";
    case KEY_LEFTCTRL:
    case KEY_RIGHTCTRL:
        return "Control";
    case KEY_LEFTALT:
    case KEY_RIGHTALT:
        return "Alt";
    case KEY_LEFTMETA:
    case KEY_RIGHTMETA:
        return "Super";
    case KEY_CAPSLOCK:
        return "CapsLock";
    case KEY_GRAVE:
        return "`";
    case KEY_MINUS:
        return "-";
    case KEY_EQUAL:
        return "=";
    case KEY_LEFTBRACE:
        return "[";
    case KEY_RIGHTBRACE:
        return "]";
    case KEY_BACKSLASH:
        return "\\";
    case KEY_SEMICOLON:
        return ";";
    case KEY_APOSTROPHE:
        return "'";
    case KEY_COMMA:
        return ",";
    case KEY_DOT:
        return ".";
    case KEY_SLASH:
        return "/";
    case KEY_KPASTERISK:
        return "*";
    case KEY_KPMINUS:
        return "-";
    case KEY_KPPLUS:
        return "+";
    case KEY_KPDOT:
        return ".";
    case KEY_KPSLASH:
        return "/";
    case KEY_KPENTER:
        return "Return";
    default:
        break;
    }

    if (keycode >= KEY_A && keycode <= KEY_Z) {
        return std::string(1, static_cast<char>('a' + keycode - KEY_A));
    }
    if (keycode >= KEY_1 && keycode <= KEY_0) {
        const int number = keycode - KEY_1 + 1;
        return std::to_string(number % 10);
    }
    if (keycode >= KEY_F1 && keycode <= KEY_F12) {
        return "F" + std::to_string(keycode - KEY_F1 + 1);
    }
    if (keycode >= KEY_KP1 && keycode <= KEY_KP0) {
        const int number = keycode - KEY_KP1 + 1;
        return std::to_string(number % 10);
    }
    return { };
}
