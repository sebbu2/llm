#include "arcidx/checkpoint_store.hpp"
#include "arcidx/types.hpp"
#include <fstream>
#include <limits>
#include <random>

namespace arcidx {
namespace {
constexpr char Magic[8] = {'A','R','C','I','D','X','0','1'};
constexpr std::uint32_t Version = 1;
void put_u32(Bytes& b, std::uint32_t v) { for(int i=0;i<4;++i)b.push_back((v>>(i*8))&255); }
void put_u64(Bytes& b, std::uint64_t v) { for(int i=0;i<8;++i)b.push_back((v>>(i*8))&255); }
void put_str(Bytes& b, const std::string& s) { if(s.size()>UINT32_MAX)throw Error("string too large"); put_u32(b,(std::uint32_t)s.size()); b.insert(b.end(),s.begin(),s.end()); }
void put_bytes(Bytes& b, const Bytes& x) { if(x.size()>UINT32_MAX)throw Error("state too large"); put_u32(b,(std::uint32_t)x.size()); b.insert(b.end(),x.begin(),x.end()); }
class Reader {
public:
 explicit Reader(const Bytes& b):b_(b){}
 std::uint32_t u32(){need(4);std::uint32_t v=0;for(int i=0;i<4;++i)v|=std::uint32_t(b_[p_++])<<(i*8);return v;}
 std::uint64_t u64(){need(8);std::uint64_t v=0;for(int i=0;i<8;++i)v|=std::uint64_t(b_[p_++])<<(i*8);return v;}
 std::string str(){auto n=u32();need(n);std::string s(b_.begin()+p_,b_.begin()+p_+n);p_+=n;return s;}
 Bytes bytes(){auto n=u32();need(n);Bytes x(b_.begin()+p_,b_.begin()+p_+n);p_+=n;return x;}
 bool done()const{return p_==b_.size();}
private:void need(std::size_t n){if(n>b_.size()-p_)throw Error("truncated checkpoint index");}const Bytes&b_;std::size_t p_{};
};
Bytes encode(const ArchiveFingerprint& fp,const std::vector<Checkpoint>& cps){
 Bytes b; b.insert(b.end(),Magic,Magic+8);put_u32(b,Version);
 put_u64(b,fp.size);put_u64(b,(std::uint64_t)fp.mtime_ns);
 put_str(b,fp.sha256);put_str(b,fp.canonical_path);
 if(cps.size()>UINT32_MAX)throw Error("too many checkpoints");put_u32(b,(std::uint32_t)cps.size());
 for(const auto& c:cps){put_str(b,c.key.archive_id);put_str(b,c.key.format);put_str(b,c.key.solid_group);put_u64(b,c.key.output_offset);put_str(b,c.backend_id);put_u32(b,c.backend_version);put_bytes(b,c.state);}
 return b;
}
std::vector<Checkpoint> decode(const Bytes& b,const ArchiveFingerprint& expected){
 if(b.size()<12 || !std::equal(Magic,Magic+8,b.begin()))throw Error("bad index magic");
 Bytes payload(b.begin()+8,b.end()); Reader r(payload);
 if(r.u32()!=Version)throw Error("unsupported index version");
 ArchiveFingerprint got;got.size=r.u64();got.mtime_ns=(std::int64_t)r.u64();got.sha256=r.str();got.canonical_path=r.str();
 if(got.size!=expected.size||got.mtime_ns!=expected.mtime_ns||got.sha256!=expected.sha256||got.canonical_path!=expected.canonical_path)throw Error("archive fingerprint mismatch");
 auto n=r.u32(); if(n>10000000)throw Error("unreasonable checkpoint count");
 std::vector<Checkpoint> out;out.reserve(n);
 for(std::uint32_t i=0;i<n;++i){Checkpoint c;c.key.archive_id=r.str();c.key.format=r.str();c.key.solid_group=r.str();c.key.output_offset=r.u64();c.backend_id=r.str();c.backend_version=r.u32();c.state=r.bytes();out.push_back(std::move(c));}
 if(!r.done())throw Error("trailing index data");
 return out;
}
}
CheckpointStore::CheckpointStore(std::filesystem::path p):path_(std::move(p)){}
void CheckpointStore::save(const ArchiveFingerprint& fp,const std::vector<Checkpoint>& cps){
 auto b=encode(fp,cps); auto tmp=path_;tmp += ".tmp";
 std::filesystem::create_directories(path_.parent_path().empty()?std::filesystem::path("."):path_.parent_path());
 {std::ofstream o(tmp,std::ios::binary|std::ios::trunc);if(!o)throw Error("cannot create temporary index");o.write(reinterpret_cast<const char*>(b.data()),(std::streamsize)b.size());o.flush();if(!o)throw Error("index write failed");}
 std::error_code ec;std::filesystem::rename(tmp,path_,ec);
 if(ec){std::filesystem::remove(path_,ec);ec.clear();std::filesystem::rename(tmp,path_,ec);}
 if(ec)throw Error("atomic index rename failed: "+ec.message());
}
std::optional<std::vector<Checkpoint>> CheckpointStore::load_if_valid(const ArchiveFingerprint& fp)const{
 if(!std::filesystem::exists(path_))return std::nullopt;
 std::ifstream in(path_,std::ios::binary);if(!in)return std::nullopt;
 in.seekg(0,std::ios::end);auto end=in.tellg();if(end<0||end>std::streamoff(1024LL*1024*1024))return std::nullopt;
 in.seekg(0);Bytes b((std::size_t)end);in.read(reinterpret_cast<char*>(b.data()),(std::streamsize)b.size());if(!in)return std::nullopt;
 try{return decode(b,fp);}catch(...){return std::nullopt;}
}
}
