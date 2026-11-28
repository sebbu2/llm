#pragma once
#include "types.hpp"
#include <filesystem>
#include <optional>

namespace arcidx {
class CheckpointStore {
public:
    explicit CheckpointStore(std::filesystem::path path);
    void save(const ArchiveFingerprint&, const std::vector<Checkpoint>&);
    std::optional<std::vector<Checkpoint>> load_if_valid(const ArchiveFingerprint&) const;
private:
    std::filesystem::path path_;
};
}
