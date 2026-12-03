#include <MaaFramework/MaaAPI.h>
#include <MaaPlugin/MaaCustomControllerPlugin.h>

#include <new>
#include <string>
#include <utility>

#include <meojson/json.hpp>

#include "wcas_controller.h"

namespace
{

std::string get_string(const json::object& object, const std::string& key, std::string fallback = { })
{
    if (auto it = object.find(key); it && it->is_string()) {
        return it->as_string();
    }
    return fallback;
}

bool get_bool(const json::object& object, const std::string& key, bool fallback)
{
    if (auto it = object.find(key); it && it->is_boolean()) {
        return it->as_boolean();
    }
    return fallback;
}

int32_t get_int32(const json::object& object, const std::string& key, int32_t fallback)
{
    if (auto it = object.find(key); it && it->is_number()) {
        return static_cast<int32_t>(it->as_integer());
    }
    return fallback;
}

double get_double(const json::object& object, const std::string& key, double fallback)
{
    if (auto it = object.find(key); it && it->is_number()) {
        return it->as_double();
    }
    return fallback;
}

bool parse_config(const json::object& object, WCASControllerConfig& config)
{
    config.socket_path = get_string(object, "socket");
    config.window_index = get_int32(object, "window_index", -1);
    config.window_title = get_string(object, "window_title");
    config.window_app_id = get_string(object, "window_app_id");
    config.frames_fps = get_double(object, "frames_fps", 0.0);
    config.win32_vk_code = get_bool(object, "use_win32_vk_code", get_bool(object, "win32_vk_code", false));
    config.stop_app_stops_session = !get_bool(object, "stop_app_detach", false);
    config.auto_select_window = get_bool(object, "auto_select_window", true);
    config.verbose = get_bool(object, "verbose", false);

    if (config.window_index < -1 || config.frames_fps < 0.0 || config.frames_fps > 240.0) {
        return false;
    }
    return true;
}

} // namespace

uint32_t GetApiVersion(void)
{
    return MAA_CUSTOM_CONTROLLER_PLUGIN_API_VERSION;
}

MaaBool CreateCustomController(const char* config_json, MaaCustomControllerPluginInstance* instance)
{
    if (!instance || instance->callbacks || instance->callbacks_size || instance->controller_arg) {
        return false;
    }

    try {
        auto parsed = json::parse(config_json ? config_json : "{}");
        if (!parsed || !parsed->is_object()) {
            return false;
        }

        WCASControllerConfig config;
        if (!parse_config(parsed->as_object(), config)) {
            return false;
        }

        auto* controller = new (std::nothrow) WCASController(std::move(config));
        if (!controller) {
            return false;
        }

        instance->callbacks = WCASController::callbacks();
        instance->callbacks_size = sizeof(MaaCustomControllerCallbacks);
        instance->controller_arg = controller;
        return true;
    }
    catch (...) {
        return false;
    }
}

void ReleaseCustomController(void* controller_arg)
{
    delete static_cast<WCASController*>(controller_arg);
}
