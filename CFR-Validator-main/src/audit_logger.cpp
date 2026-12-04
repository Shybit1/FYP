#include "cfr_validator/validator.hpp"

#include <string>
#include <vector>

namespace cfr_validator {

void AuditLogger::record(
    std::uint64_t timestamp_ms,
    const std::string& command_id,
    const std::string& result,
    const std::string& reason_code,
    const std::string& failed_stage
) {
    Entry entry;
    entry.timestamp_ms = timestamp_ms;
    entry.command_id = command_id;
    entry.result = result;
    entry.reason_code = reason_code;
    entry.failed_stage = failed_stage;
    entries_.push_back(entry);
}

const std::vector<AuditLogger::Entry>& AuditLogger::entries() const {
    return entries_;
}

} // namespace cfr_validator
