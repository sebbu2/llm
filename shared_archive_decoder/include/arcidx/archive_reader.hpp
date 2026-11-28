#pragma once
#include "types.hpp"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace arcidx {
struct EntryInfo {
    std::uint64_t index{};
    std::string pathname;
    std::uint64_t size{};
    bool size_known{};
    bool encrypted{};
    bool directory{};
    std::int64_t mtime{};
};

struct ReadResult {
    Bytes data;
    bool eof{};
};

// Sequential extraction backend using the system libarchive. Supports all
// formats/filters compiled into that libarchive build. read_at() is a correct
// reopen-and-discard fallback, not a persistent solid decoder checkpoint.
class ArchiveReader {
public:
    explicit ArchiveReader(std::filesystem::path archive,
                           std::optional<std::string> passphrase = std::nullopt);
    std::vector<EntryInfo> list() const;
    Bytes read_entry(std::uint64_t entry_index) const;
    ReadResult read_at(std::uint64_t entry_index, std::uint64_t offset,
                       std::size_t length) const;
    const ArchiveFingerprint& fingerprint() const noexcept { return fingerprint_; }
private:
    std::filesystem::path path_;
    std::optional<std::string> passphrase_;
    ArchiveFingerprint fingerprint_;
};
}
