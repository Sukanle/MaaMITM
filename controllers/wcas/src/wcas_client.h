#pragma once

#include <memory>
#include <stdint.h>
#include <string>
#include <vector>

#include <meojson/json.hpp>


class SdmReader;

struct WCASWindow {
    int32_t index = -1;
    std::string app_id;
    std::string title;
    int32_t width = 0;
    int32_t height = 0;
    int32_t pid = 0;
    bool selected = false;
};

/// One decoded frame in packed 8-bit BGR: three channels, no row padding.
/// This is the client/SDK boundary; no OpenCV types cross it.
struct WcasFrame {
    std::vector<uint8_t> bgr;
    int32_t width = 0;
    int32_t height = 0;

    bool empty() const { return width <= 0 || height <= 0 || bgr.empty(); }
};

class WcasClient {
public:
    explicit WcasClient(std::string socket_path = {});
    ~WcasClient();

    WcasClient(const WcasClient &) = delete;
    WcasClient &operator=(const WcasClient &) = delete;

    bool connect(std::string &error);
    void close();

    bool is_connected() const { return fd_ >= 0; }

    const std::string &socket_path() const { return socket_path_; }

    bool call(const std::string &method, const json::object &params, json::value &result, std::string &error);

    /// Request a fresh frame through `capture_sdm` and read it from shared memory.
    bool capture(WcasFrame &frame, std::string &error);

    /// Open a previously announced SDM channel, reusing the current mapping.
    bool open_channel(const std::string &channel, std::string &error);

    /// Read the newest ready frame from the currently open SDM channel.
    bool read_channel(WcasFrame &frame, std::string &error);

    bool has_channel() const { return sdm_ != nullptr && !sdm_name_.empty(); }

    const std::string &channel_name() const { return sdm_name_; }

private:
    bool connect_socket(std::string &error);
    std::vector<std::string> resolve_socket_candidates(std::string &error) const;
    bool read_slot(WcasFrame &frame, std::string &error);

    std::string socket_path_;
    int fd_ = -1;
    uint64_t next_id_ = 1;
    std::string sdm_name_;
    std::unique_ptr<SdmReader> sdm_;
};
