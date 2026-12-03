#include "wcas_client.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string_view>
#include <system_error>
#include <vector>

namespace
{

constexpr uint64_t kSdmMagic = 0x5743415353444D31ULL; // "WCASSDM1"
constexpr uint32_t kSdmVersion = 1;
constexpr uint32_t kSdmMaxSlots = 64;

enum class SlotState : uint32_t
{
    Free = 0,
    Writing = 1,
    Ready = 2,
    Reading = 3,
};

struct SdmFrame
{
    const uint8_t* data = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    uint32_t format = 0;
    uint32_t seq = 0;
    uint32_t slot = 0;
    uint32_t data_size = 0;
};

struct SdmHeader
{
    uint64_t magic = 0;
    uint32_t version = 0;
    uint32_t slot_count = 0;
    uint32_t slot_bytes = 0;
    uint32_t header_bytes = 0;
    std::atomic<uint32_t> latest_seq { 0 };
};

struct SdmSlot
{
    std::atomic<uint32_t> state { static_cast<uint32_t>(SlotState::Free) };
    std::atomic<uint32_t> seq { 0 };
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    uint32_t format = 0;
    uint32_t data_size = 0;
    uint32_t data_offset = 0;
    uint64_t timestamp_ns = 0;
};

static_assert(std::atomic<uint32_t>::is_always_lock_free);
static_assert(sizeof(SdmHeader) == 32);
static_assert(sizeof(SdmSlot) == 40);

bool write_all(int fd, const void* data, size_t size)
{
    const auto* bytes = static_cast<const uint8_t*>(data);
    while (size > 0) {
        const ssize_t written = ::write(fd, bytes, size);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        bytes += written;
        size -= static_cast<size_t>(written);
    }
    return true;
}

bool read_all(int fd, void* data, size_t size)
{
    auto* bytes = static_cast<uint8_t*>(data);
    while (size > 0) {
        const ssize_t received = ::read(fd, bytes, size);
        if (received < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (received == 0) {
            return false;
        }
        bytes += received;
        size -= static_cast<size_t>(received);
    }
    return true;
}

bool is_newer(uint32_t lhs, uint32_t rhs)
{
    return static_cast<std::int32_t>(lhs - rhs) > 0;
}

} // namespace

class SdmReader
{
public:
    ~SdmReader() { close(); }

    bool open(const std::string& name, std::string& error)
    {
        close();
        if (name.empty()) {
            error = "empty SDM channel name";
            return false;
        }

        const std::string shm_name = "/" + name;
        fd_ = ::shm_open(shm_name.c_str(), O_RDWR | O_CLOEXEC, 0);
        if (fd_ < 0) {
            error = "shm_open " + shm_name + ": " + strerror(errno);
            return false;
        }

        struct stat status { };
        if (::fstat(fd_, &status) != 0) {
            error = "fstat " + shm_name + ": " + strerror(errno);
            close();
            return false;
        }

        size_ = static_cast<size_t>(status.st_size);
        base_ = static_cast<uint8_t*>(::mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0));
        if (base_ == MAP_FAILED) {
            base_ = nullptr;
            error = "mmap " + shm_name + ": " + strerror(errno);
            close();
            return false;
        }

        header_ = reinterpret_cast<SdmHeader*>(base_);
        if (header_->magic != kSdmMagic || header_->version != kSdmVersion) {
            error = "SDM header mismatch";
            close();
            return false;
        }
        if (header_->slot_count == 0 || header_->slot_count > kSdmMaxSlots || header_->header_bytes > size_) {
            error = "SDM layout invalid";
            close();
            return false;
        }

        const size_t required = header_->header_bytes + static_cast<size_t>(header_->slot_count) * header_->slot_bytes;
        if (required > size_) {
            error = "SDM segment too small";
            close();
            return false;
        }

        slots_ = reinterpret_cast<SdmSlot*>(base_ + sizeof(SdmHeader));
        name_ = name;
        return true;
    }

    bool read_latest(SdmFrame& frame, std::string& error)
    {
        frame = { };
        if (!header_ || !slots_) {
            error = "SDM channel is not open";
            return false;
        }

        for (int attempt = 0; attempt < 8; ++attempt) {
            int best = -1;
            uint32_t best_seq = 0;
            for (uint32_t i = 0; i < header_->slot_count; ++i) {
                if (slots_[i].state.load(std::memory_order_acquire) != static_cast<uint32_t>(SlotState::Ready)) {
                    continue;
                }
                const uint32_t seq = slots_[i].seq.load(std::memory_order_acquire);
                if (best < 0 || is_newer(seq, best_seq)) {
                    best = static_cast<int>(i);
                    best_seq = seq;
                }
            }
            if (best < 0) {
                error = "no ready SDM frame";
                return false;
            }

            uint32_t expected = static_cast<uint32_t>(SlotState::Ready);
            if (!slots_[best]
                     .state.compare_exchange_strong(expected, static_cast<uint32_t>(SlotState::Reading), std::memory_order_acq_rel)) {
                continue;
            }

            const SdmSlot& slot = slots_[best];
            if (slot.data_offset > size_ || slot.data_size > size_ - slot.data_offset) {
                slots_[best].state.store(static_cast<uint32_t>(SlotState::Free), std::memory_order_release);
                error = "SDM slot range invalid";
                return false;
            }

            frame.data = base_ + slot.data_offset;
            frame.width = slot.width;
            frame.height = slot.height;
            frame.stride = slot.stride;
            frame.format = slot.format;
            frame.seq = slot.seq.load(std::memory_order_acquire);
            frame.slot = static_cast<uint32_t>(best);
            frame.data_size = slot.data_size;
            return true;
        }

        error = "SDM slot is busy";
        return false;
    }

    void release(SdmFrame& frame)
    {
        if (!slots_ || frame.slot >= header_->slot_count) {
            frame = { };
            return;
        }
        auto& slot = slots_[frame.slot];
        if (slot.seq.load(std::memory_order_acquire) == frame.seq
            && slot.state.load(std::memory_order_acquire) == static_cast<uint32_t>(SlotState::Reading)) {
            slot.state.store(static_cast<uint32_t>(SlotState::Free), std::memory_order_release);
        }
        frame = { };
    }

private:
    void close()
    {
        if (base_) {
            ::munmap(base_, size_);
            base_ = nullptr;
        }
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
        header_ = nullptr;
        slots_ = nullptr;
        size_ = 0;
        name_.clear();
    }

    int fd_ = -1;
    uint8_t* base_ = nullptr;
    size_t size_ = 0;
    SdmHeader* header_ = nullptr;
    SdmSlot* slots_ = nullptr;
    std::string name_;
};

WcasClient::WcasClient(std::string socket_path)
    : socket_path_(std::move(socket_path))
    , sdm_(std::make_unique<SdmReader>())
{
}

WcasClient::~WcasClient()
{
    close();
}

std::vector<std::string> WcasClient::resolve_socket_candidates(std::string& error) const
{
    if (!socket_path_.empty()) {
        return { socket_path_ };
    }

    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    if (!runtime || !*runtime) {
        error = "XDG_RUNTIME_DIR is not set; pass --socket";
        return { };
    }

    const auto dir = std::filesystem::path(runtime) / "wcas";
    std::vector<std::string> candidates;
    const auto add_candidate = [&candidates](const std::filesystem::path& path) {
        const std::string text = path.string();
        if (std::find(candidates.begin(), candidates.end(), text) == candidates.end()) {
            candidates.push_back(text);
        }
    };

    std::error_code ec;
    const auto latest = dir / "latest";
    const auto target = std::filesystem::read_symlink(latest, ec);
    if (!ec && !target.empty()) {
        const auto resolved = target.is_absolute() ? target : dir / target;
        if (std::filesystem::exists(resolved, ec) && !ec) {
            add_candidate(resolved);
        }
    }
    else {
        // Some filesystems cannot create symlinks; WCAS then writes the path
        // into `latest` as plain text.
        ec.clear();
        if (std::filesystem::is_regular_file(latest, ec) && !ec) {
            std::ifstream file(latest);
            std::string line;
            if (std::getline(file, line) && !line.empty()) {
                if (line.back() == '\r') {
                    line.pop_back();
                }
                std::filesystem::path path(line);
                if (!path.is_absolute()) {
                    path = dir / path;
                }
                if (std::filesystem::exists(path, ec) && !ec) {
                    add_candidate(path);
                }
            }
        }
    }

    // `latest` may point at a dead socket after SIGKILL. Keep it first, then
    // try the newest other sockets in descending mtime order.
    struct SocketEntry
    {
        std::filesystem::path path;
        std::filesystem::file_time_type time;
    };

    std::vector<SocketEntry> sockets;
    std::filesystem::directory_iterator iterator(dir, ec);
    if (!ec) {
        for (const auto& entry : iterator) {
            if (entry.path().extension() != ".sock") {
                continue;
            }
            std::error_code time_error;
            const auto time = entry.last_write_time(time_error);
            if (time_error) {
                continue;
            }
            sockets.push_back({ entry.path(), time });
        }
    }
    std::sort(sockets.begin(), sockets.end(), [](const SocketEntry& lhs, const SocketEntry& rhs) { return lhs.time > rhs.time; });
    for (const auto& entry : sockets) {
        add_candidate(entry.path);
    }

    if (candidates.empty()) {
        error = "no WCAS socket under " + dir.string();
    }
    return candidates;
}

bool WcasClient::connect(std::string& error)
{
    close();
    error.clear();

    const auto candidates = resolve_socket_candidates(error);
    if (candidates.empty()) {
        return false;
    }

    std::string last_error;
    for (const auto& candidate : candidates) {
        socket_path_ = candidate;
        std::string attempt_error;
        if (connect_socket(attempt_error)) {
            return true;
        }
        last_error = std::move(attempt_error);
    }

    error = last_error.empty() ? "failed to connect to WCAS" : last_error;
    if (candidates.size() > 1) {
        error += " (tried " + std::to_string(candidates.size()) + " sockets)";
    }
    return false;
}

bool WcasClient::connect_socket(std::string& error)
{
    fd_ = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd_ < 0) {
        error = "socket: " + std::string(strerror(errno));
        return false;
    }

    sockaddr_un address { };
    address.sun_family = AF_UNIX;
    if (socket_path_.size() >= sizeof(address.sun_path)) {
        error = "WCAS socket path is too long";
        close();
        return false;
    }
    memcpy(address.sun_path, socket_path_.c_str(), socket_path_.size() + 1);

    if (::connect(fd_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        error = "connect " + socket_path_ + ": " + strerror(errno);
        close();
        return false;
    }
    return true;
}

void WcasClient::close()
{
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    // Drop the mapping together with the session; a reconnected WCAS process
    // may reuse the same channel name for a different shared-memory segment.
    sdm_ = std::make_unique<SdmReader>();
    sdm_name_.clear();
}

bool WcasClient::call(const std::string& method, const json::object& params, json::value& result, std::string& error)
{
    error.clear();
    result = { };
    if (fd_ < 0) {
        error = "WCAS is not connected";
        return false;
    }

    json::object request {
        { "jsonrpc", "2.0" },
        { "id", next_id_++ },
        { "method", method },
        { "params", params },
    };
    const std::string payload = json::value(std::move(request)).to_string();
    if (payload.size() > std::numeric_limits<uint32_t>::max()) {
        error = "WCAS request is too large";
        return false;
    }

    const auto length = htonl(static_cast<uint32_t>(payload.size()));
    if (!write_all(fd_, &length, sizeof(length)) || !write_all(fd_, payload.data(), payload.size())) {
        error = "write WCAS request: " + std::string(strerror(errno));
        close();
        return false;
    }

    uint32_t response_length = 0;
    if (!read_all(fd_, &response_length, sizeof(response_length))) {
        error = "read WCAS response length";
        close();
        return false;
    }
    response_length = ntohl(response_length);
    if (response_length == 0 || response_length > 32u * 1024u * 1024u) {
        error = "invalid WCAS response length";
        close();
        return false;
    }

    std::string response(response_length, '\0');
    if (!read_all(fd_, response.data(), response.size())) {
        error = "read WCAS response";
        close();
        return false;
    }

    auto parsed = json::parse(response);
    if (!parsed || !parsed->is_object()) {
        error = "invalid WCAS JSON response";
        return false;
    }

    const auto& object = parsed->as_object();
    if (auto error_it = object.find("error"); error_it) {
        const auto& value = *error_it;
        if (value.is_object()) {
            const auto& error_object = value.as_object();
            const auto message_it = error_object.find("message");
            error = message_it && message_it->is_string() ? message_it->as_string() : "WCAS request failed";
        }
        else {
            error = "WCAS request failed";
        }
        return false;
    }

    const auto result_it = object.find("result");
    if (!result_it) {
        result = json::object { };
        return true;
    }
    result = *result_it;
    return true;
}

bool WcasClient::capture(WcasFrame& frame, std::string& error)
{
    json::value result;
    if (!call("capture_sdm", json::object { }, result, error)) {
        return false;
    }
    if (!result.is_object()) {
        error = "capture_sdm returned a non-object";
        return false;
    }

    const auto& object = result.as_object();
    const auto channel_it = object.find("channel");
    if (!channel_it || !channel_it->is_string()) {
        error = "capture_sdm did not return an SDM channel";
        return false;
    }

    if (!open_channel(channel_it->as_string(), error)) {
        return false;
    }
    return read_channel(frame, error);
}

bool WcasClient::open_channel(const std::string& channel, std::string& error)
{
    if (channel.empty()) {
        error = "empty SDM channel";
        return false;
    }
    if (channel == sdm_name_ && sdm_) {
        return true;
    }
    if (!sdm_->open(channel, error)) {
        sdm_name_.clear();
        return false;
    }
    sdm_name_ = channel;
    return true;
}

bool WcasClient::read_channel(WcasFrame& frame, std::string& error)
{
    if (!sdm_ || sdm_name_.empty()) {
        error = "SDM channel is not open";
        return false;
    }
    return read_slot(frame, error);
}

bool WcasClient::read_slot(WcasFrame& frame, std::string& error)
{
    frame.bgr.clear();
    frame.width = 0;
    frame.height = 0;

    SdmFrame slot;
    if (!sdm_->read_latest(slot, error)) {
        return false;
    }

    const auto release = [this, &slot]() {
        sdm_->release(slot);
    };

    if (slot.width == 0 || slot.height == 0 || slot.stride == 0 || slot.data == nullptr || slot.data_size == 0) {
        release();
        error = "invalid SDM frame metadata";
        return false;
    }

    const uint32_t channels = slot.format == 1 ? 3 : (slot.format == 2 ? 4 : 0);
    if (channels == 0) {
        release();
        error = "unsupported SDM pixel format " + std::to_string(slot.format);
        return false;
    }
    if (static_cast<uint64_t>(slot.stride) < static_cast<uint64_t>(slot.width) * channels) {
        release();
        error = "invalid SDM stride";
        return false;
    }
    if (static_cast<uint64_t>(slot.stride) * slot.height > slot.data_size) {
        release();
        error = "SDM frame is smaller than its metadata";
        return false;
    }

    const size_t row_bytes = static_cast<size_t>(slot.width) * 3;
    frame.bgr.resize(row_bytes * slot.height);
    frame.width = static_cast<int32_t>(slot.width);
    frame.height = static_cast<int32_t>(slot.height);

    if (slot.format == 1) {
        for (uint32_t y = 0; y < slot.height; ++y) {
            memcpy(frame.bgr.data() + static_cast<size_t>(y) * row_bytes, slot.data + static_cast<size_t>(y) * slot.stride, row_bytes);
        }
    }
    else {
        for (uint32_t y = 0; y < slot.height; ++y) {
            const auto* src = slot.data + static_cast<size_t>(y) * slot.stride;
            auto* dst = frame.bgr.data() + static_cast<size_t>(y) * row_bytes;
            for (uint32_t x = 0; x < slot.width; ++x) {
                dst[x * 3 + 0] = src[x * 4 + 0];
                dst[x * 3 + 1] = src[x * 4 + 1];
                dst[x * 3 + 2] = src[x * 4 + 2];
            }
        }
    }

    release();
    return !frame.empty();
}
