#include "arcidx/checkpoint_manager.hpp"
#include <algorithm>

namespace arcidx {
CheckpointManager::CheckpointManager(std::uint64_t interval):interval_(interval){
 if(!interval_)throw Error("checkpoint interval must be nonzero");
}
void CheckpointManager::maybe_capture(const std::string& aid,const std::string& fmt,
 const std::string& group,const DecoderPipeline& p){
 const auto pos=p.output_position();
 if(pos<next_capture_)return;
 Checkpoint c;c.key={aid,fmt,group,pos};c.backend_id="pipeline";c.backend_version=1;c.state=p.save_pipeline_state();
 checkpoints_.push_back(std::move(c));
 next_capture_=((pos/interval_)+1)*interval_;
}
std::optional<Checkpoint> CheckpointManager::nearest(const std::string& aid,const std::string& fmt,
 const std::string& group,std::uint64_t target)const{
 const Checkpoint* best=nullptr;
 for(const auto& c:checkpoints_)if(c.key.archive_id==aid&&c.key.format==fmt&&c.key.solid_group==group&&c.key.output_offset<=target)
   if(!best||c.key.output_offset>best->key.output_offset)best=&c;
 if(!best)return std::nullopt;return *best;
}
}
