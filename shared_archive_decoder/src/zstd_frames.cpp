#include "arcidx/zstd_frames.hpp"
#include <zstd.h>
#include <zlib.h>
#include <fstream>
#include <array>
#include <algorithm>
#include <limits>
#include <memory>
#include <stdexcept>

namespace arcidx {
namespace {
constexpr size_t kBufferSize=64*1024;
struct DStreamDeleter { void operator()(ZSTD_DStream* p) const { ZSTD_freeDStream(p); } };
using DStream=std::unique_ptr<ZSTD_DStream,DStreamDeleter>;
DStream make_stream(){DStream s(ZSTD_createDStream());if(!s)throw std::runtime_error("cannot allocate Zstandard decoder");size_t r=ZSTD_initDStream(s.get());if(ZSTD_isError(r))throw std::runtime_error(std::string("Zstandard initialization failed: ")+ZSTD_getErrorName(r));return s;}
void add_checked(uint64_t& a,uint64_t b,const char* what){if(b>std::numeric_limits<uint64_t>::max()-a)throw std::runtime_error(what);a+=b;}
}

std::vector<ZstdFrame> scan_zstd_frames_file(const std::filesystem::path& path,uint64_t base,uint64_t bytes){
 std::ifstream file(path,std::ios::binary);if(!file)throw std::runtime_error("cannot open Zstandard input");
 if(base>static_cast<uint64_t>(std::numeric_limits<std::streamoff>::max())||bytes>static_cast<uint64_t>(std::numeric_limits<std::streamoff>::max())-base)throw std::runtime_error("Zstandard input range is too large");
 file.seekg(static_cast<std::streamoff>(base));if(!file)throw std::runtime_error("cannot seek to Zstandard payload");
 std::array<uint8_t,kBufferSize> input{},output{};
 size_t have=0,pos=0;uint64_t loaded=0,consumed=0,frame_start=0,frame_output=0,logical=0;
 bool frame_active=false;auto stream=make_stream();std::vector<ZstdFrame> frames;
 while(true){
   if(pos==have && loaded<bytes){size_t want=static_cast<size_t>(std::min<uint64_t>(input.size(),bytes-loaded));file.read(reinterpret_cast<char*>(input.data()),static_cast<std::streamsize>(want));size_t got=static_cast<size_t>(file.gcount());if(got!=want)throw std::runtime_error("truncated Zstandard payload");loaded+=got;have=got;pos=0;}
   if(pos==have){if(loaded==bytes)break;continue;}
   ZSTD_inBuffer in{input.data(),have,pos};ZSTD_outBuffer out{output.data(),output.size(),0};
   size_t before=pos;size_t ret=ZSTD_decompressStream(stream.get(),&out,&in);if(ZSTD_isError(ret))throw std::runtime_error(std::string("Zstandard frame scan failed: ")+ZSTD_getErrorName(ret));
   size_t used=in.pos-before;pos=in.pos;add_checked(consumed,used,"Zstandard compressed offset overflow");
   if(out.pos){frame_active=true;add_checked(frame_output,out.pos,"Zstandard frame output size overflow");}
   if(ret==0){frame_active=true;uint64_t csize=consumed-frame_start;if(csize==0)throw std::runtime_error("empty Zstandard frame");frames.push_back({frame_start,csize,logical,frame_output});add_checked(logical,frame_output,"Zstandard logical size overflow");frame_start=consumed;frame_output=0;frame_active=false;size_t r=ZSTD_initDStream(stream.get());if(ZSTD_isError(r))throw std::runtime_error("cannot reset Zstandard decoder");}
   if(used==0&&out.pos==0){
     if(pos==have&&loaded<bytes){continue;}
     throw std::runtime_error("Zstandard decoder made no progress (truncated or invalid frame)");
   }
   if(pos==have&&loaded<bytes){size_t remain=have-pos;(void)remain;have=0;pos=0;}
 }
 if(bytes==0||frames.empty()||frame_active||consumed!=bytes||frame_start!=bytes)throw std::runtime_error("Zstandard payload is empty, truncated, or has trailing data");
 return frames;
}

namespace {
void decode_frame(const std::filesystem::path& path,uint64_t base,const ZstdFrame& frame,
                  uint64_t request_begin,uint64_t request_end,std::vector<uint8_t>& result,
                  uint64_t& decoded_total,uLong& crc){
 std::ifstream file(path,std::ios::binary);if(!file)throw std::runtime_error("cannot open Zstandard input");
 uint64_t absolute=base+frame.compressed_offset;if(absolute>static_cast<uint64_t>(std::numeric_limits<std::streamoff>::max()))throw std::runtime_error("Zstandard frame offset too large");
 file.seekg(static_cast<std::streamoff>(absolute));if(!file)throw std::runtime_error("cannot seek to Zstandard frame");
 DStream stream=make_stream();std::array<uint8_t,kBufferSize> input{},output{};uint64_t loaded=0,consumed=0,produced=0;size_t have=0,pos=0;bool ended=false;
 while(true){
   if(pos==have&&loaded<frame.compressed_size){size_t want=static_cast<size_t>(std::min<uint64_t>(input.size(),frame.compressed_size-loaded));file.read(reinterpret_cast<char*>(input.data()),static_cast<std::streamsize>(want));size_t got=static_cast<size_t>(file.gcount());if(got!=want)throw std::runtime_error("truncated Zstandard frame");loaded+=got;have=got;pos=0;}
   if(pos==have&&loaded==frame.compressed_size)break;
   ZSTD_inBuffer in{input.data(),have,pos};ZSTD_outBuffer out{output.data(),output.size(),0};size_t before=pos;size_t ret=ZSTD_decompressStream(stream.get(),&out,&in);if(ZSTD_isError(ret))throw std::runtime_error(std::string("Zstandard range decode failed: ")+ZSTD_getErrorName(ret));size_t used=in.pos-before;pos=in.pos;add_checked(consumed,used,"Zstandard frame input overflow");
   if(out.pos){uint64_t out_begin=produced;add_checked(produced,out.pos,"Zstandard frame output overflow");crc=crc32(crc,output.data(),static_cast<uInt>(out.pos));uint64_t a=std::max(out_begin,request_begin),b=std::min(produced,request_end);if(a<b)result.insert(result.end(),output.begin()+static_cast<std::ptrdiff_t>(a-out_begin),output.begin()+static_cast<std::ptrdiff_t>(b-out_begin));}
   if(ret==0){if(consumed!=frame.compressed_size||loaded!=frame.compressed_size||pos!=have)throw std::runtime_error("unexpected trailing bytes in Zstandard frame");ended=true;break;}
   if(used==0&&out.pos==0){if(pos==have&&loaded<frame.compressed_size)continue;throw std::runtime_error("Zstandard decoder made no progress");}
   if(pos==have&&loaded<frame.compressed_size){have=0;pos=0;}
 }
 if(!ended||produced!=frame.logical_size||consumed!=frame.compressed_size)throw std::runtime_error("Zstandard frame size mismatch or truncated frame");add_checked(decoded_total,produced,"Zstandard decoded size overflow");
}
}

std::vector<uint8_t> read_zstd_range_file(const std::filesystem::path& path,uint64_t base,const std::vector<ZstdFrame>& frames,uint64_t expected_size,uint32_t expected_crc,uint64_t off,uint64_t len,bool verify){
 if(off>expected_size||len>expected_size-off)throw std::out_of_range("Zstandard range outside entry");if(len>SIZE_MAX)throw std::runtime_error("requested Zstandard range too large");
 std::vector<uint8_t> result;result.reserve(static_cast<size_t>(len));uint64_t logical=0,decoded_total=0;uLong crc=crc32(0L,Z_NULL,0);uint64_t end=off+len;
 for(const auto& frame:frames){if(frame.logical_offset!=logical)throw std::runtime_error("non-contiguous Zstandard frame index");uint64_t frame_end=logical;add_checked(frame_end,frame.logical_size,"Zstandard frame range overflow");bool hit=frame_end>off&&logical<end;bool decode=verify||hit;if(decode){uint64_t rb=hit?std::max(off,logical)-logical:0;uint64_t re=hit?std::min(end,frame_end)-logical:0;decode_frame(path,base,frame,rb,re,result,decoded_total,crc);}logical=frame_end;}
 if(logical!=expected_size)throw std::runtime_error("Zstandard indexed size differs from ZIP size");if(verify&&(decoded_total!=expected_size||static_cast<uint32_t>(crc)!=expected_crc))throw std::runtime_error("ZIP Zstandard CRC or size mismatch");if(result.size()!=len)throw std::runtime_error("Zstandard range result size mismatch");return result;
}

// Compatibility whole-file helpers retain their original semantics.
std::vector<ZstdFrame> scan_zstd_frames(const std::filesystem::path& p){
 std::ifstream in(p,std::ios::binary|std::ios::ate);if(!in)throw std::runtime_error("open input");auto n=in.tellg();if(n<0)throw std::runtime_error("cannot size input");return scan_zstd_frames_file(p,0,static_cast<uint64_t>(n));
}
std::vector<uint8_t> read_zstd_range(const std::filesystem::path& p,const std::vector<ZstdFrame>& frames,uint64_t off,uint64_t len){
 uint64_t total=0;for(const auto& f:frames)add_checked(total,f.logical_size,"Zstandard logical size overflow");return read_zstd_range_file(p,0,frames,total,0,off,len,false);
}
}
