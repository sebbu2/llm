#include "arcidx/zstd_frames.hpp"
#include <zstd.h>
#include <fstream>
#include <stdexcept>
#include <algorithm>
namespace arcidx {
std::vector<ZstdFrame> scan_zstd_frames(const std::filesystem::path&p){
 std::ifstream in(p,std::ios::binary);if(!in)throw std::runtime_error("open input");std::vector<uint8_t>b((std::istreambuf_iterator<char>(in)),{});std::vector<ZstdFrame>out;
 size_t pos=0;uint64_t logical=0;
 while(pos<b.size()){
 size_t frame=ZSTD_findFrameCompressedSize(b.data()+pos,b.size()-pos);if(ZSTD_isError(frame)||!frame)throw std::runtime_error("not a valid concatenated zstd frame sequence");
 unsigned long long sz=ZSTD_getFrameContentSize(b.data()+pos,frame);if(sz==ZSTD_CONTENTSIZE_UNKNOWN||sz==ZSTD_CONTENTSIZE_ERROR)throw std::runtime_error("frame must declare decompressed size for indexing");
 out.push_back({pos,frame,logical,sz});logical+=sz;pos+=frame;
 }return out;
}
std::vector<uint8_t> read_zstd_range(const std::filesystem::path&p,const std::vector<ZstdFrame>&f,uint64_t off,uint64_t len){
 std::ifstream in(p,std::ios::binary);if(!in)throw std::runtime_error("open input");std::vector<uint8_t>result;uint64_t end=off+len;
 for(auto&x:f){uint64_t xe=x.logical_offset+x.logical_size;if(xe<=off||x.logical_offset>=end)continue;
 std::vector<uint8_t>c(x.compressed_size),d(x.logical_size);in.seekg(x.compressed_offset);in.read((char*)c.data(),c.size());if(!in)throw std::runtime_error("frame read");
 size_t n=ZSTD_decompress(d.data(),d.size(),c.data(),c.size());if(ZSTD_isError(n)||n!=d.size())throw std::runtime_error("frame decode");
 uint64_t a=std::max(off,x.logical_offset)-x.logical_offset,b=std::min(end,xe)-x.logical_offset;result.insert(result.end(),d.begin()+a,d.begin()+b);
 }return result;
}
}
