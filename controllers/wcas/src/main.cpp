#include <stdint.h>
#include <stdlib.h>

#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#ifdef WCAS_MAA_HAVE_BOOST_PROGRAM_OPTIONS
#include <boost/program_options.hpp>
#endif

#include "MaaFramework/MaaAPI.h"

#include "wcas_controller.h"

namespace
{

struct Options
{
    std::string socket_path;
    std::string probe_image;
    std::string resource_dir;
    std::string entry;
    std::string window_title;
    std::string window_app_id;
    int32_t window_index = -1;
    bool win32_vk_code = false;
    bool auto_select_window = true;
    bool stop_app_detach = false;
    bool raw_size = false;
    bool list_windows = false;
    bool print_info = false;
    bool verbose = false;
    int32_t frames_fps = 0;
};

enum class ParseResult
{
    Ok,
    Help,
    Error,
};

#ifdef WCAS_MAA_HAVE_BOOST_PROGRAM_OPTIONS

namespace po = boost::program_options;

ParseResult parse_options(int argc, char** argv, Options& options)
{
    bool no_select_window = false;

    po::options_description visible("options");
    // clang-format off
    visible.add_options()
        ("help,h", "show this help")
        ("socket", po::value<std::string>(&options.socket_path)->value_name("PATH"),
            "WCAS UDS socket (default: $XDG_RUNTIME_DIR/wcas/latest)")
        ("win32-vk", po::bool_switch(&options.win32_vk_code),
            "key codes use Win32 VK values instead of Linux evdev values")
        ("window", po::value<int32_t>(&options.window_index)->value_name("INDEX"),
            "select this WCAS window index after connecting")
        ("window-title", po::value<std::string>(&options.window_title)->value_name("TEXT"),
            "select the largest window whose title contains TEXT")
        ("window-app-id", po::value<std::string>(&options.window_app_id)->value_name("TEXT"),
            "select the largest window whose app_id contains TEXT")
        ("no-select-window", po::bool_switch(&no_select_window),
            "keep the WCAS window selection untouched")
        ("frames", po::value<int32_t>(&options.frames_fps)->value_name("FPS"),
            "subscribe to WCAS continuous frames instead of per-shot capture")
        ("raw-size", po::bool_switch(&options.raw_size),
            "ask MaaFramework to use the raw screenshot size")
        ("stop-app-detach", po::bool_switch(&options.stop_app_detach),
            "map StopApp to a no-op instead of WCAS `stop`")
        ("list-windows", po::bool_switch(&options.list_windows),
            "print WCAS windows and exit")
        ("info", po::bool_switch(&options.print_info),
            "connect, print controller info and exit")
        ("probe", po::value<std::string>(&options.probe_image)->value_name("IMAGE"),
            "connect and save one screenshot, then exit")
        ("resource", po::value<std::string>(&options.resource_dir)->value_name("DIR"),
            "MaaFramework resource directory")
        ("entry", po::value<std::string>(&options.entry)->value_name("NAME"),
            "pipeline entry to run after connecting")
        ("verbose", po::bool_switch(&options.verbose),
            "print connection and window details");
    // clang-format on

    try {
        po::variables_map variables;
        po::store(po::parse_command_line(argc, argv, visible), variables);
        po::notify(variables);

        if (variables.count("help") != 0) {
            std::cout << visible << '\n';
            return ParseResult::Help;
        }
        if (variables.count("frames") != 0 && options.frames_fps <= 0) {
            std::cerr << "Invalid --frames value\n";
            return ParseResult::Error;
        }
    }
    catch (const po::error& error) {
        std::cerr << "wcas_maa_adapter: " << error.what() << '\n';
        std::cerr << visible << '\n';
        return ParseResult::Error;
    }

    options.auto_select_window = !no_select_window;
    return ParseResult::Ok;
}

#else

void print_usage(const char* program)
{
    std::cerr << "Usage: " << program << " [options]\n"
              << "  --socket PATH        WCAS UDS socket (default: $XDG_RUNTIME_DIR/wcas/latest)\n"
              << "  --win32-vk           Key codes use Win32 VK values instead of Linux evdev values\n"
              << "  --window INDEX       Select this WCAS window index after connecting\n"
              << "  --window-title TEXT  Select the largest window whose title contains TEXT\n"
              << "  --window-app-id TEXT Select the largest window whose app_id contains TEXT\n"
              << "  --no-select-window   Keep the WCAS window selection untouched\n"
              << "  --frames FPS         Subscribe to WCAS continuous frames instead of per-shot capture\n"
              << "  --raw-size           Ask MaaFramework to use the raw screenshot size\n"
              << "  --stop-app-detach    Map StopApp to a no-op instead of WCAS `stop`\n"
              << "  --list-windows       Print WCAS windows and exit\n"
              << "  --info               Connect, print controller info and exit\n"
              << "  --probe IMAGE        Connect and save one screenshot, then exit\n"
              << "  --resource DIR       MaaFramework resource directory\n"
              << "  --entry NAME         Pipeline entry to run after connecting\n"
              << "  --verbose            Print connection and window details\n";
}

bool parse_int(const std::string& text, int32_t& value)
{
    char* end = nullptr;
    const long parsed = std::strtol(text.c_str(), &end, 10);
    if (end == text.c_str() || *end != '\0' || parsed < std::numeric_limits<int32_t>::min()
        || parsed > std::numeric_limits<int32_t>::max()) {
        return false;
    }
    value = static_cast<int32_t>(parsed);
    return true;
}

ParseResult parse_options(int argc, char** argv, Options& options)
{
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument == "--socket" && i + 1 < argc) {
            options.socket_path = argv[++i];
        }
        else if (argument == "--win32-vk") {
            options.win32_vk_code = true;
        }
        else if (argument == "--window" && i + 1 < argc) {
            if (!parse_int(argv[++i], options.window_index)) {
                std::cerr << "Invalid --window value\n";
                return ParseResult::Error;
            }
        }
        else if (argument == "--window-title" && i + 1 < argc) {
            options.window_title = argv[++i];
        }
        else if (argument == "--window-app-id" && i + 1 < argc) {
            options.window_app_id = argv[++i];
        }
        else if (argument == "--no-select-window") {
            options.auto_select_window = false;
        }
        else if (argument == "--frames" && i + 1 < argc) {
            if (!parse_int(argv[++i], options.frames_fps) || options.frames_fps <= 0) {
                std::cerr << "Invalid --frames value\n";
                return ParseResult::Error;
            }
        }
        else if (argument == "--raw-size") {
            options.raw_size = true;
        }
        else if (argument == "--stop-app-detach") {
            options.stop_app_detach = true;
        }
        else if (argument == "--list-windows") {
            options.list_windows = true;
        }
        else if (argument == "--info") {
            options.print_info = true;
        }
        else if (argument == "--probe" && i + 1 < argc) {
            options.probe_image = argv[++i];
        }
        else if (argument == "--resource" && i + 1 < argc) {
            options.resource_dir = argv[++i];
        }
        else if (argument == "--entry" && i + 1 < argc) {
            options.entry = argv[++i];
        }
        else if (argument == "--verbose") {
            options.verbose = true;
        }
        else if (argument == "--help" || argument == "-h") {
            print_usage(argv[0]);
            return ParseResult::Help;
        }
        else {
            std::cerr << "Unknown argument: " << argument << '\n';
            print_usage(argv[0]);
            return ParseResult::Error;
        }
    }
    return ParseResult::Ok;
}

#endif

bool save_cached_image(MaaController* controller, const std::string& path)
{
    auto buffer = MaaImageBufferCreate();
    if (!buffer) {
        return false;
    }

    const bool ok = MaaControllerCachedImage(controller, buffer) && !MaaImageBufferIsEmpty(buffer);
    if (!ok) {
        MaaImageBufferDestroy(buffer);
        return false;
    }

    // MaaFramework already owns PNG encoding; write its bytes directly so the
    // adapter has no image-codec dependency of its own.
    const uint8_t* data = MaaImageBufferGetEncoded(buffer);
    const MaaSize size = MaaImageBufferGetEncodedSize(buffer);
    std::ofstream out(path, std::ios::binary);
    if (data == nullptr || size == 0 || !out
        || !out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size))) {
        MaaImageBufferDestroy(buffer);
        return false;
    }

    MaaImageBufferDestroy(buffer);
    return true;
}

bool print_windows(const std::string& socket_path)
{
    std::vector<WCASWindow> windows;
    std::string error;
    if (!WCASController::list_windows(socket_path, windows, error)) {
        std::cerr << "Failed to list WCAS windows: " << error << '\n';
        return false;
    }

    if (windows.empty()) {
        std::cout << "No WCAS windows\n";
        return true;
    }

    std::cout << "index  selected  size        pid    app_id  title\n";
    for (const auto& window : windows) {
        std::cout << window.index << "      " << (window.selected ? "*" : "-") << "         " << window.width << "x" << window.height
                  << "  " << window.pid << "  " << window.app_id << "  \"" << window.title << "\"\n";
    }
    return true;
}

} // namespace

int main(int argc, char** argv)
{
    Options options;
    const ParseResult parse_result = parse_options(argc, argv, options);
    if (parse_result == ParseResult::Help) {
        return 0;
    }
    if (parse_result == ParseResult::Error) {
        return 2;
    }

    if (options.list_windows) {
        return print_windows(options.socket_path) ? 0 : 1;
    }

    WCASControllerConfig config {
        .socket_path = options.socket_path,
        .win32_vk_code = options.win32_vk_code,
        .window_index = options.window_index,
        .window_title = options.window_title,
        .window_app_id = options.window_app_id,
        .auto_select_window = options.auto_select_window,
        .frames_fps = options.frames_fps,
        .stop_app_stops_session = !options.stop_app_detach,
        .verbose = options.verbose,
    };
    WCASController controller(std::move(config));

    auto* controller_handle = MaaCustomControllerCreate(WCASController::callbacks(), &controller);
    if (!controller_handle) {
        std::cerr << "Failed to create WCAS custom controller\n";
        return 1;
    }

    const auto destroy_controller = [&]() {
        MaaControllerDestroy(controller_handle);
    };

    if (options.raw_size) {
        bool value = true;
        if (!MaaControllerSetOption(controller_handle, MaaCtrlOption_ScreenshotUseRawSize, &value, sizeof(value))) {
            std::cerr << "Failed to enable raw-size screenshots\n";
            destroy_controller();
            return 1;
        }
    }

    const MaaStatus connection = MaaControllerWait(controller_handle, MaaControllerPostConnection(controller_handle));
    if (connection != MaaStatus_Succeeded || !MaaControllerConnected(controller_handle)) {
        std::cerr << "Failed to connect to WCAS\n";
        destroy_controller();
        return 1;
    }

    if (options.print_info) {
        MaaStringBuffer* buffer = MaaStringBufferCreate();
        const bool ok = buffer && MaaControllerGetInfo(controller_handle, buffer);
        if (!ok) {
            std::cerr << "Failed to read WCAS controller info\n";
            if (buffer) {
                MaaStringBufferDestroy(buffer);
            }
            destroy_controller();
            return 1;
        }
        std::cout << MaaStringBufferGet(buffer) << '\n';
        MaaStringBufferDestroy(buffer);
        destroy_controller();
        return 0;
    }

    if (!options.probe_image.empty()) {
        const MaaStatus capture = MaaControllerWait(controller_handle, MaaControllerPostScreencap(controller_handle));
        if (capture != MaaStatus_Succeeded || !save_cached_image(controller_handle, options.probe_image)) {
            std::cerr << "Failed to capture WCAS screenshot\n";
            destroy_controller();
            return 1;
        }
        std::cout << "Saved screenshot to " << options.probe_image << '\n';
        destroy_controller();
        return 0;
    }

    if (options.resource_dir.empty() || options.entry.empty()) {
        std::cerr << "WCAS connected. Pass --resource and --entry to run a task, or --probe to test capture.\n";
        destroy_controller();
        return 0;
    }

    MaaResource* resource = MaaResourceCreate();
    MaaTasker* tasker = MaaTaskerCreate();
    if (!resource || !tasker) {
        std::cerr << "Failed to create resource/tasker\n";
        MaaTaskerDestroy(tasker);
        MaaResourceDestroy(resource);
        destroy_controller();
        return 1;
    }

    const auto destroy_all = [&]() {
        MaaTaskerDestroy(tasker);
        MaaResourceDestroy(resource);
        destroy_controller();
    };

    const MaaResId resource_id = MaaResourcePostBundle(resource, options.resource_dir.c_str());
    const MaaStatus resource_status = MaaResourceWait(resource, resource_id);
    if (resource_status != MaaStatus_Succeeded) {
        std::cerr << "Failed to load MaaFramework resource\n";
        destroy_all();
        return 1;
    }

    if (!MaaTaskerBindResource(tasker, resource) || !MaaTaskerBindController(tasker, controller_handle)) {
        std::cerr << "Failed to bind resource/controller\n";
        destroy_all();
        return 1;
    }

    const MaaTaskId task_id = MaaTaskerPostTask(tasker, options.entry.c_str(), "{}");
    const MaaStatus task_status = MaaTaskerWait(tasker, task_id);
    destroy_all();
    return task_status == MaaStatus_Succeeded ? 0 : 1;
}
