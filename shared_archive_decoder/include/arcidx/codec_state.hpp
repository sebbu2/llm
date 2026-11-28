#pragma once
#include "types.hpp"
#include <memory>

namespace arcidx {

// Every codec backend must serialize *all* state required to continue decoding.
// State includes dictionaries/model arenas, range coder state, filters, input
// positions and any pending bytes. Raw object-memory dumps are forbidden.
class CodecState {
public:
    virtual ~CodecState() = default;
    virtual std::string backend_id() const = 0;
    virtual std::uint32_t backend_version() const = 0;
    virtual Bytes save_state() const = 0;
    virtual void load_state(const Bytes& state) = 0;
    virtual std::uint64_t output_position() const = 0;
};

// A decoder pipeline can contain multiple coders and filters. Implementations
// must preserve graph order and each node's state. The base interface is
// deliberately codec-neutral; SDK/UnRAR-specific implementations belong in
// separate translation units linked by the consuming application.
class DecoderPipeline {
public:
    virtual ~DecoderPipeline() = default;
    virtual Bytes decode(std::size_t max_output) = 0;
    virtual Bytes save_pipeline_state() const = 0;
    virtual void load_pipeline_state(const Bytes&) = 0;
    virtual std::uint64_t output_position() const = 0;
    virtual bool finished() const = 0;
};

struct BackendDescriptor {
    std::string id;
    std::uint32_t version{};
    bool supports_state_export{};
    bool supports_state_import{};
};
}
