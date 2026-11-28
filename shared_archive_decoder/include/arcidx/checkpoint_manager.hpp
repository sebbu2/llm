#pragma once
#include "codec_state.hpp"
#include "checkpoint_store.hpp"
#include <functional>
#include <optional>

namespace arcidx {
class CheckpointManager {
public:
    explicit CheckpointManager(std::uint64_t interval_bytes);
    void maybe_capture(const std::string& archive_id,
                       const std::string& format,
                       const std::string& solid_group,
                       const DecoderPipeline& pipeline);
    std::optional<Checkpoint> nearest(const std::string& archive_id,
                                      const std::string& format,
                                      const std::string& solid_group,
                                      std::uint64_t target) const;
    const std::vector<Checkpoint>& checkpoints() const noexcept { return checkpoints_; }
    void replace(std::vector<Checkpoint> cps) { checkpoints_ = std::move(cps); }
private:
    std::uint64_t interval_;
    std::uint64_t next_capture_{};
    std::vector<Checkpoint> checkpoints_;
};
}
