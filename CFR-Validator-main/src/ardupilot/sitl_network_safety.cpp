#include "cfr_validator/ardupilot/sitl_network_safety.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string_view>

namespace cfr_validator::ardupilot {
namespace {

bool read_file(const std::filesystem::path& path, std::string& content) {
    std::ifstream input(path);
    if (!input) return false;
    content.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    return input.good() || input.eof();
}

bool parse_hex_byte(std::string_view text, unsigned char& value) {
    unsigned int parsed = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed, 16);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size() || parsed > 255) {
        return false;
    }
    value = static_cast<unsigned char>(parsed);
    return true;
}

bool parse_hex(std::string_view text, std::uint32_t& value, std::size_t expected_size) {
    if (text.size() != expected_size) return false;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value, 16);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}

bool parse_decimal(std::string_view text) {
    unsigned int value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value, 10);
    return !text.empty() && result.ec == std::errc{} &&
           result.ptr == text.data() + text.size();
}

bool all_zero_hex(std::string_view text) {
    return !text.empty() &&
           std::all_of(text.begin(), text.end(), [](char value) { return value == '0'; });
}

bool is_hex_text(std::string_view text) {
    return !text.empty() &&
           std::all_of(text.begin(), text.end(), [](char value) {
               return (value >= '0' && value <= '9') ||
                      (value >= 'a' && value <= 'f') ||
                      (value >= 'A' && value <= 'F');
           });
}

bool decode_ipv4(std::string_view address, std::array<unsigned char, 4>& bytes) {
    if (address.size() != 8) return false;
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        const auto offset = (bytes.size() - index - 1) * 2;
        if (!parse_hex_byte(address.substr(offset, 2), bytes[index])) return false;
    }
    return true;
}

bool loopback_ipv4(const std::array<unsigned char, 4>& address) {
    return address[0] == 127;
}

std::string ipv4_text(const std::array<unsigned char, 4>& address) {
    return std::to_string(address[0]) + "." + std::to_string(address[1]) + "." +
           std::to_string(address[2]) + "." + std::to_string(address[3]);
}

bool decode_local_endpoint(
    std::string_view endpoint,
    bool ipv6,
    std::string& address,
    std::uint16_t& port,
    bool& loopback,
    bool& wildcard) {
    const auto separator = endpoint.find(':');
    if (separator == std::string_view::npos) return false;
    const auto encoded_address = endpoint.substr(0, separator);
    const auto encoded_port = endpoint.substr(separator + 1);
    unsigned int parsed_port = 0;
    const auto result = std::from_chars(
        encoded_port.data(), encoded_port.data() + encoded_port.size(), parsed_port, 16);
    if (result.ec != std::errc{} || result.ptr != encoded_port.data() + encoded_port.size() ||
        parsed_port > 65535) {
        return false;
    }
    port = static_cast<std::uint16_t>(parsed_port);

    if (!ipv6) {
        std::array<unsigned char, 4> bytes{};
        if (!decode_ipv4(encoded_address, bytes)) return false;
        address = ipv4_text(bytes);
        wildcard = bytes == std::array<unsigned char, 4>{0, 0, 0, 0};
        loopback = loopback_ipv4(bytes);
        return true;
    }

    if (encoded_address.size() != 32) return false;
    wildcard = encoded_address == "00000000000000000000000000000000";
    loopback =
        encoded_address == "00000000000000000000000001000000" ||
        encoded_address == "00000000000000000000000000000001";
    address = wildcard ? "::" : (loopback ? "::1" : "non-loopback IPv6");
    return true;
}

bool inspect_ipv4_routes(
    const std::filesystem::path& path,
    SitlNetworkIsolationEvidence& evidence,
    std::string& failure) {
    std::ifstream input(path);
    if (!input) {
        failure = "Unable to inspect IPv4 route table: " + path.string();
        return false;
    }

    std::string line;
    constexpr std::array<std::string_view, 11> expected_header{
        "Iface", "Destination", "Gateway", "Flags", "RefCnt", "Use",
        "Metric", "Mask", "MTU", "Window", "IRTT"};
    if (!std::getline(input, line)) {
        failure = "Missing or malformed IPv4 route table header: " + path.string();
        return false;
    }

    std::istringstream header(line);
    std::string header_field;
    bool valid_header = true;
    for (const auto expected_field : expected_header) {
        if (!(header >> header_field) || header_field != expected_field) {
            valid_header = false;
            break;
        }
    }
    if (header >> header_field) valid_header = false;
    if (!valid_header) {
        failure = "Missing or malformed IPv4 route table header: " + path.string();
        return false;
    }

    while (std::getline(input, line)) {
        evidence.ipv4_routes.push_back(line);
        std::istringstream row(line);
        std::string interface;
        std::string destination;
        std::string gateway;
        std::string flags;
        std::string ref_count;
        std::string use;
        std::string metric;
        std::string mask;
        std::string mtu;
        std::string window;
        std::string irtt;
        std::string extra;
        if (!(row >> interface >> destination >> gateway >> flags >> ref_count >> use >>
              metric >> mask >> mtu >> window >> irtt) ||
            (row >> extra)) {
            failure = "Malformed IPv4 route entry: " + line;
            return false;
        }

        std::uint32_t destination_value = 0;
        std::uint32_t gateway_value = 0;
        std::uint32_t flags_value = 0;
        std::uint32_t mask_value = 0;
        if (!parse_hex(destination, destination_value, 8) ||
            !parse_hex(gateway, gateway_value, 8) ||
            !parse_hex(flags, flags_value, 4) ||
            !parse_hex(mask, mask_value, 8) ||
            !parse_decimal(ref_count) || !parse_decimal(use) ||
            !parse_decimal(metric) || !parse_decimal(mtu) ||
            !parse_decimal(window) || !parse_decimal(irtt)) {
            failure = "Malformed IPv4 route entry: " + line;
            return false;
        }

        // /proc/net/route stores IPv4 addresses in host byte order.
        const bool reviewed_loopback_route =
            interface == "lo" && destination_value == 0x0000007FU &&
            gateway_value == 0 && flags_value == 0x0001U &&
            mask_value == 0x000000FFU && metric == "0";
        if (!reviewed_loopback_route) {
            failure = "Unreviewed or external IPv4 route rejected: " + line;
            return false;
        }
    }
    return true;
}

bool inspect_ipv6_routes(
    const std::filesystem::path& path,
    SitlNetworkIsolationEvidence& evidence,
    std::string& failure) {
    std::ifstream input(path);
    if (!input) {
        failure = "Unable to inspect IPv6 route table: " + path.string();
        return false;
    }

    std::string line;
    std::size_t kernel_reject_default_routes = 0;
    while (std::getline(input, line)) {
        evidence.ipv6_routes.push_back(line);
        std::istringstream row(line);
        std::string destination;
        std::string destination_prefix;
        std::string source;
        std::string source_prefix;
        std::string next_hop;
        std::string metric;
        std::string ref_count;
        std::string use;
        std::string flags;
        std::string interface;
        std::string extra;
        if (!(row >> destination >> destination_prefix >> source >> source_prefix >>
              next_hop >> metric >> ref_count >> use >> flags >> interface) ||
            (row >> extra)) {
            failure = "Malformed IPv6 route entry: " + line;
            return false;
        }

        std::uint32_t parsed = 0;
        if (destination.size() != 32 || !is_hex_text(destination) ||
            source.size() != 32 || !all_zero_hex(source) ||
            next_hop.size() != 32 || !all_zero_hex(next_hop) ||
            !parse_hex(destination_prefix, parsed, 2) ||
            !parse_hex(source_prefix, parsed, 2) ||
            !parse_hex(metric, parsed, 8) ||
            !parse_hex(ref_count, parsed, 8) ||
            !parse_hex(use, parsed, 8) ||
            !parse_hex(flags, parsed, 8)) {
            failure = "Malformed IPv6 route entry: " + line;
            return false;
        }

        const bool exact_kernel_reject_default_route =
            destination == "00000000000000000000000000000000" &&
            destination_prefix == "00" &&
            source == "00000000000000000000000000000000" &&
            source_prefix == "00" &&
            next_hop == "00000000000000000000000000000000" &&
            metric == "ffffffff" &&
            ref_count == "00000001" &&
            use == "00000000" &&
            flags == "00200200" &&
            interface == "lo";
        if (exact_kernel_reject_default_route) {
            // These are the exact pair of kernel-initialized reject/no-nexthop
            // sentinels observed in a fresh loopback-only network namespace.
            if (++kernel_reject_default_routes > 2) {
                failure = "Unexpected duplicate kernel IPv6 reject default route: " + line;
                return false;
            }
            continue;
        }

        const bool reviewed_loopback_destination =
            destination == "00000000000000000000000001000000" ||
            destination == "00000000000000000000000000000001";
        if (!reviewed_loopback_destination || destination_prefix != "80" ||
            source_prefix != "00" || interface != "lo") {
            failure = "Unreviewed or external IPv6 route rejected: " + line;
            return false;
        }
    }
    if (input.bad()) {
        failure = "Unable to read IPv6 route table: " + path.string();
        return false;
    }
    if (kernel_reject_default_routes != 0 && kernel_reject_default_routes != 2) {
        failure = "Incomplete kernel IPv6 reject default route pair";
        return false;
    }
    return true;
}

bool inspect_socket_table(
    const std::filesystem::path& path,
    const std::string& protocol,
    bool ipv6,
    SitlNetworkIsolationEvidence& evidence,
    std::string& failure) {
    std::ifstream input(path);
    if (!input) {
        failure = "Unable to inspect " + path.string();
        return false;
    }
    std::string line;
    if (!std::getline(input, line)) {
        failure = "Socket table is empty: " + path.string();
        return false;
    }
    while (std::getline(input, line)) {
        std::istringstream row(line);
        std::string slot;
        std::string local_endpoint;
        std::string remote_endpoint;
        std::string state;
        if (!(row >> slot >> local_endpoint >> remote_endpoint >> state)) {
            failure = "Malformed socket entry in " + path.string();
            return false;
        }

        SitlSocketBinding binding;
        binding.protocol = protocol;
        binding.state = state;
        bool loopback = false;
        bool wildcard = false;
        if (!decode_local_endpoint(local_endpoint, ipv6, binding.local_address,
                                   binding.local_port, loopback, wildcard)) {
            failure = "Unrecognized local endpoint in " + path.string();
            return false;
        }
        binding.wildcard = wildcard;
        evidence.socket_bindings.push_back(binding);
        if (wildcard) {
            failure = "Wildcard socket binding is prohibited: " + protocol + " " +
                      binding.local_address + ":" + std::to_string(binding.local_port);
            return false;
        }
        if (!loopback) {
            failure = "Non-loopback socket binding found: " + protocol + " " +
                      binding.local_address + ":" + std::to_string(binding.local_port);
            return false;
        }
    }
    return true;
}

} // namespace

nlohmann::json SitlNetworkIsolationEvidence::to_json() const {
    nlohmann::json bindings = nlohmann::json::array();
    for (const auto& binding : socket_bindings) {
        bindings.push_back({
            {"protocol", binding.protocol},
            {"local_address", binding.local_address},
            {"local_port", binding.local_port},
            {"state", binding.state},
            {"wildcard", binding.wildcard}
        });
    }
    return {
        {"verified", verified},
        {"process_id", process_id},
        {"process_name", process_name},
        {"network_namespace", network_namespace},
        {"runner_network_namespace", runner_network_namespace},
        {"interfaces", interfaces},
        {"ipv4_routes", ipv4_routes},
        {"ipv6_routes", ipv6_routes},
        {"socket_bindings", std::move(bindings)},
        {"reason", reason}
    };
}

SitlNetworkIsolationEvidence verify_sitl_network_isolation(
    std::uint32_t process_id,
    const std::string& proc_root) {
    SitlNetworkIsolationEvidence evidence;
    evidence.process_id = process_id;
    const auto reject = [&](std::string reason) {
        evidence.verified = false;
        evidence.reason = std::move(reason);
        return evidence;
    };
    if (process_id == 0) return reject("A positive ArduCopter SITL process ID is required");

    const auto process_root = std::filesystem::path(proc_root) / std::to_string(process_id);
    if (!read_file(process_root / "comm", evidence.process_name)) {
        return reject("Unable to read the configured SITL process identity");
    }
    while (!evidence.process_name.empty() &&
           (evidence.process_name.back() == '\n' || evidence.process_name.back() == '\r')) {
        evidence.process_name.pop_back();
    }
    if (evidence.process_name != "arducopter") {
        return reject("Configured process is not the ArduCopter SITL process");
    }

    std::error_code error;
    const auto namespace_path = process_root / "ns" / "net";
    const auto namespace_status = std::filesystem::symlink_status(namespace_path, error);
    if (error || !std::filesystem::is_symlink(namespace_status)) {
        return reject("Unable to verify the SITL network namespace");
    }
    evidence.network_namespace = std::filesystem::read_symlink(namespace_path, error).string();
    if (error || evidence.network_namespace.empty()) {
        return reject("Unable to read the SITL network namespace identity");
    }
    const auto runner_namespace_path = std::filesystem::path(proc_root) / "self" / "ns" / "net";
    evidence.runner_network_namespace =
        std::filesystem::read_symlink(runner_namespace_path, error).string();
    if (error || evidence.runner_network_namespace.empty()) {
        return reject("Unable to read the mission runner network namespace identity");
    }
    if (evidence.runner_network_namespace != evidence.network_namespace) {
        return reject("Mission runner and SITL must share the same network namespace");
    }

    std::string interface_table;
    if (!read_file(process_root / "net" / "dev", interface_table)) {
        return reject("Unable to inspect interfaces in the SITL network namespace");
    }
    std::istringstream interfaces(interface_table);
    std::string line;
    while (std::getline(interfaces, line)) {
        const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        auto name = line.substr(0, colon);
        if (name.find('|') != std::string::npos) continue;
        const auto first = name.find_first_not_of(" \t");
        if (first == std::string::npos) continue;
        const auto last = name.find_last_not_of(" \t");
        name = name.substr(first, last - first + 1);
        evidence.interfaces.push_back(name);
    }
    std::sort(evidence.interfaces.begin(), evidence.interfaces.end());
    evidence.interfaces.erase(
        std::unique(evidence.interfaces.begin(), evidence.interfaces.end()),
        evidence.interfaces.end());
    if (evidence.interfaces != std::vector<std::string>{"lo"}) {
        return reject("SITL network namespace must expose exactly the loopback interface");
    }

    const auto net_root = process_root / "net";
    std::string failure;
    if (!inspect_ipv4_routes(net_root / "route", evidence, failure) ||
        !inspect_ipv6_routes(net_root / "ipv6_route", evidence, failure)) {
        return reject(std::move(failure));
    }

    if (!inspect_socket_table(net_root / "tcp", "tcp", false, evidence, failure) ||
        !inspect_socket_table(net_root / "tcp6", "tcp6", true, evidence, failure) ||
        !inspect_socket_table(net_root / "udp", "udp", false, evidence, failure) ||
        !inspect_socket_table(net_root / "udp6", "udp6", true, evidence, failure)) {
        return reject(std::move(failure));
    }

    evidence.verified = true;
    evidence.reason =
        "ArduCopter SITL shares the runner namespace, has only reviewed loopback routes and the exact kernel IPv6 reject-route pair, and has loopback-only non-wildcard IP socket bindings";
    return evidence;
}

} // namespace cfr_validator::ardupilot
