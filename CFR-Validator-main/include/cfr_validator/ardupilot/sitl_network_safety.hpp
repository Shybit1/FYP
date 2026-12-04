#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace cfr_validator::ardupilot {

struct SitlSocketBinding {
    std::string protocol;
    std::string local_address;
    std::uint16_t local_port = 0;
    std::string state;
    bool wildcard = false;
};

struct SitlNetworkIsolationEvidence {
    bool verified = false;
    std::uint32_t process_id = 0;
    std::string process_name;
    std::string network_namespace;
    std::string runner_network_namespace;
    std::vector<std::string> interfaces;
    std::vector<std::string> ipv4_routes;
    std::vector<std::string> ipv6_routes;
    std::vector<SitlSocketBinding> socket_bindings;
    std::string reason;

    nlohmann::json to_json() const;
};

SitlNetworkIsolationEvidence verify_sitl_network_isolation(
    std::uint32_t process_id,
    const std::string& proc_root = "/proc");

} // namespace cfr_validator::ardupilot
