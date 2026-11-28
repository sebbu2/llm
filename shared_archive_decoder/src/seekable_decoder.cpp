#include "arcidx/seekable_decoder.hpp"
#include "arcidx/types.hpp"

namespace arcidx {
SeekableDecoder::SeekableDecoder(CheckpointManager& m,std::string a,std::string f,std::string g,
 Restore restore,Read read,Position pos):manager_(m),archive_id_(std::move(a)),format_(std::move(f)),
 solid_group_(std::move(g)),restore_(std::move(restore)),read_(std::move(read)),position_(std::move(pos)){}
Bytes SeekableDecoder::read_at(std::uint64_t offset,std::size_t length,const Bytes& initial){
 auto cp=manager_.nearest(archive_id_,format_,solid_group_,offset);
 if(cp)restore_(cp->state);else restore_(initial);
 auto pos=position_();if(pos>offset)throw Error("restored decoder is beyond requested offset");
 while(pos<offset){auto want=(std::size_t)std::min<std::uint64_t>(offset-pos,1024*1024);auto discarded=read_(want);if(discarded.empty())throw Error("unexpected end while seeking");pos=position_();}
 Bytes out;out.reserve(length);
 while(out.size()<length){auto part=read_(length-out.size());if(part.empty())break;out.insert(out.end(),part.begin(),part.end());}
 return out;
}
}
