#pragma once
#include "checkpoint_manager.hpp"
#include <functional>

namespace arcidx {

// restore() must restore a complete decoder pipeline snapshot. The caller
// supplies a factory/initial-state callback because compressed input sources
// and format-specific stream graphs differ by archive format.
class SeekableDecoder {
public:
    using Restore = std::function<void(const Bytes&)>;
    using Read = std::function<Bytes(std::size_t)>;
    using Position = std::function<std::uint64_t()>;

    SeekableDecoder(CheckpointManager& manager, std::string archive_id,
                    std::string format, std::string solid_group,
                    Restore restore, Read read, Position position);

    Bytes read_at(std::uint64_t offset, std::size_t length,
                  const Bytes& initial_state);
private:
    CheckpointManager& manager_;
    std::string archive_id_, format_, solid_group_;
    Restore restore_;
    Read read_;
    Position position_;
};
}
