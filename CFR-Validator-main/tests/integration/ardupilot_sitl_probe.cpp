#include "cfr_validator/ardupilot/ardupilot_adapter.hpp"
#include "cfr_validator/ardupilot/canonical_state_handoff.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace {

using Clock = std::chrono::steady_clock;
constexpr auto readiness_window = std::chrono::seconds(5);
constexpr auto max_observation = std::chrono::seconds(90);
constexpr auto poll_interval = std::chrono::milliseconds(50);

std::uint64_t epoch_ms() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
}

bool output_path_available(const std::filesystem::path& path) {
    std::error_code error;
    const bool exists = std::filesystem::exists(path, error);
    return !error && !exists;
}

} // namespace

int main(int argc, char** argv) {
    using cfr_validator::ardupilot::ArduPilotAdapterConfig;
    using cfr_validator::ardupilot::MavlinkArduPilotTransport;

    if (argc != 3 && argc != 4) {
        std::cerr << "usage: ardupilot_sitl_probe <raw-capture.jsonl> <readiness-samples.jsonl> [canonical-state.json]\n";
        return 2;
    }

    const std::filesystem::path raw_path(argv[1]);
    const std::filesystem::path samples_path(argv[2]);
    const std::filesystem::path canonical_state_path =
        argc == 4 ? std::filesystem::path(argv[3]) : std::filesystem::path{};
    if (raw_path == samples_path || !output_path_available(raw_path) ||
        !output_path_available(samples_path) ||
        (!canonical_state_path.empty() &&
         (canonical_state_path == raw_path || canonical_state_path == samples_path ||
          !output_path_available(canonical_state_path)))) {
        std::cerr << "SITL_READ_ONLY_PROBE_FAILED: output paths must be distinct and new\n";
        return 2;
    }
    std::ofstream raw_capture(raw_path, std::ios::out);
    std::ofstream readiness_samples(samples_path, std::ios::out);
    if (!raw_capture || !readiness_samples) {
        std::cerr << "SITL_READ_ONLY_PROBE_FAILED: unable to create evidence files\n";
        return 2;
    }

    auto config = ArduPilotAdapterConfig::deterministic_default();
    config.mavlink_host = "127.0.0.1";
    config.mission_readiness_window_ms =
        static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            readiness_window).count());
    if (const char* configured = std::getenv("MISSION_CONSOLE_SITL_MAVLINK_LISTEN_PORT")) {
        unsigned int port = 0;
        const std::string value(configured);
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), port);
        if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
            port == 0 || port > 65535) {
            std::cerr << "SITL_READ_ONLY_PROBE_FAILED: invalid loopback listen port\n";
            return 2;
        }
        config.mavlink_port = static_cast<std::uint16_t>(port);
    }

    std::mutex capture_mutex;
    std::atomic<bool> capture_write_failed{false};
    config.mavlink_datagram_observer =
        [&](bool outgoing, const std::string& peer_host, std::uint16_t peer_port,
            const std::uint8_t* bytes, std::size_t size) {
            std::lock_guard lock(capture_mutex);
            nlohmann::json record{
                {"direction", outgoing ? "TX" : "RX"},
                {"captured_at_epoch_ms", epoch_ms()},
                {"peer_host", peer_host},
                {"peer_port", peer_port},
                {"datagram_hex", nullptr}
            };
            std::string hex;
            hex.reserve(size * 2);
            for (std::size_t index = 0; index < size; ++index) {
                constexpr char digits[] = "0123456789abcdef";
                hex.push_back(digits[bytes[index] >> 4U]);
                hex.push_back(digits[bytes[index] & 0x0fU]);
            }
            record["datagram_hex"] = std::move(hex);
            raw_capture << record.dump() << '\n';
            if (!raw_capture) capture_write_failed = true;
        };

    MavlinkArduPilotTransport transport(config);
    if (!transport.connect()) {
        std::cout << nlohmann::json{
            {"result", "BLOCKED"},
            {"reason", "unable to bind the configured loopback UDP endpoint"},
            {"transport_connected", false},
            {"raw_capture_path", raw_path.string()},
            {"readiness_samples_path", samples_path.string()}
        }.dump() << '\n';
        return 1;
    }

    const auto started_at = Clock::now();
    const auto deadline = started_at + max_observation;
    std::optional<Clock::time_point> stable_since;
    nlohmann::json final_readiness = nlohmann::json::object();
    std::size_t sample_count = 0;
    bool canonical_state_written = canonical_state_path.empty();
    std::string canonical_state_error;

    while (Clock::now() < deadline) {
        const auto sampled_at = Clock::now();
        final_readiness = transport.get_read_only_telemetry_readiness();
        ++sample_count;
        readiness_samples << nlohmann::json{
            {"sample_index", sample_count},
            {"sampled_at_epoch_ms", epoch_ms()},
            {"readiness", final_readiness}
        }.dump() << '\n';
        if (!readiness_samples) {
            capture_write_failed = true;
            break;
        }

        if (final_readiness.value("status", "NOT_READY") == "READY") {
            if (!stable_since) stable_since = sampled_at;
            if (sampled_at - *stable_since >= readiness_window) {
                if (canonical_state_path.empty()) break;
                try {
                    const auto document =
                        cfr_validator::ardupilot::canonical_state_from_telemetry(
                            transport.get_telemetry());
                    std::ofstream output(canonical_state_path, std::ios::out);
                    if (!output) {
                        canonical_state_error =
                            "unable to create canonical state output";
                        break;
                    }
                    output << document.dump(2) << '\n';
                    output.flush();
                    canonical_state_written = output.good();
                    if (!canonical_state_written) {
                        canonical_state_error =
                            "unable to persist canonical state output";
                        break;
                    }
                    break;
                } catch (const std::exception& error) {
                    canonical_state_error = error.what();
                }
            }
        } else {
            stable_since.reset();
        }
        std::this_thread::sleep_until(std::min(sampled_at + poll_interval, deadline));
    }

    const auto finished_at = Clock::now();
    const auto stable_duration = stable_since
        ? std::chrono::duration_cast<std::chrono::milliseconds>(
              finished_at - *stable_since).count()
        : 0;
    const bool ready = stable_since && stable_duration >= readiness_window.count() &&
        final_readiness.value("status", "NOT_READY") == "READY";
    const bool connected_during_observation = transport.is_connected();
    transport.disconnect();
    raw_capture.flush();
    readiness_samples.flush();
    const bool capture_ok = !capture_write_failed && raw_capture.good() &&
                            readiness_samples.good();
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        finished_at - started_at).count();
    const bool completed = ready && capture_ok && canonical_state_written;
    const nlohmann::json summary{
        {"result", completed ? "PASS" : (ready ? "BLOCKED" : "NOT_READY")},
        {"readiness_status", final_readiness.value("status", "NOT_READY")},
        {"readiness", final_readiness},
        {"required_stable_duration_ms",
            std::chrono::duration_cast<std::chrono::milliseconds>(
                readiness_window).count()},
        {"stable_duration_ms", stable_duration},
        {"poll_interval_ms", poll_interval.count()},
        {"maximum_observation_ms",
            std::chrono::duration_cast<std::chrono::milliseconds>(
                max_observation).count()},
        {"observation_duration_ms", elapsed},
        {"readiness_sample_count", sample_count},
        {"transport_connected_during_observation", connected_during_observation},
        {"transport_disconnected_after_observation", !transport.is_connected()},
        {"capture_write_ok", capture_ok},
        {"canonical_state_path", canonical_state_path.empty()
            ? nlohmann::json(nullptr) : nlohmann::json(canonical_state_path.string())},
        {"canonical_state_written", canonical_state_written},
        {"canonical_state_error", canonical_state_error.empty()
            ? nlohmann::json(nullptr) : nlohmann::json(canonical_state_error)},
        {"raw_capture_path", raw_path.string()},
        {"readiness_samples_path", samples_path.string()},
        {"mission_upload_or_readback_called", false},
        {"flight_or_mode_command_called", false}
    };
    std::cout << summary.dump() << '\n';
    return completed ? 0 : 1;
}
