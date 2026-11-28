#pragma once
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace arcidx {
using Bytes = std::vector<std::uint8_t>;

class Error : public std::runtime_error {
public: using std::runtime_error::runtime_error;
};

struct ArchiveFingerprint {
    std::uint64_t size{};
    std::int64_t mtime_ns{};
    std::string sha256;
    std::string canonical_path;
    bool operator==(const ArchiveFingerprint&) const = default;
};

struct CheckpointKey {
    std::string archive_id;
    std::string format;
    std::string solid_group;
    std::uint64_t output_offset{};
    bool operator==(const CheckpointKey&) const = default;
};

struct Checkpoint {
    CheckpointKey key;
    std::string backend_id;
    std::uint32_t backend_version{};
    Bytes state;
};
}
