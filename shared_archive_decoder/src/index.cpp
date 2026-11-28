#include "arcidx/index.hpp"
#include <fstream>
#include <stdexcept>
#include <openssl/sha.h>
#include <array>
#include <cstring>
namespace arcidx {
namespace {
template<class T> void put(std::ostream& o,T v){o.write(reinterpret_cast<const char*>(&v),sizeof(v));}
template<class T> T get(std::istream& i){T v{};i.read(reinterpret_cast<char*>(&v),sizeof(v));if(!i)throw std::runtime_error("truncated index");return v;}
void strput(std::ostream&o,const std::string&s){uint32_t n=s.size();put(o,n);o.write(s.data(),n);}
std::string strget(std::istream&i){auto n=get<uint32_t>(i);if(n>1024*1024)throw std::runtime_error("invalid string");std::string s(n,'\0');i.read(s.data(),n);if(!i)throw std::runtime_error("truncated string");return s;}
}
Fingerprint fingerprint(const std::filesystem::path&p){
 Fingerprint f; f.size=std::filesystem::file_size(p); f.mtime=std::filesystem::last_write_time(p).time_since_epoch().count();
 FILE* fp=fopen(p.string().c_str(),"rb");if(!fp)throw std::runtime_error("open fingerprint input");
 SHA256_CTX c;SHA256_Init(&c);std::array<unsigned char,65536>b{};size_t n;
 while((n=fread(b.data(),1,b.size(),fp)))SHA256_Update(&c,b.data(),n);
 fclose(fp);unsigned char d[SHA256_DIGEST_LENGTH];SHA256_Final(d,&c);
 char hex[65];for(int i=0;i<32;i++)sprintf(hex+i*2,"%02x",d[i]);hex[64]=0;f.sha256=hex;return f;
}
void save(const std::filesystem::path&p,const Index&x){
 auto tmp=p.string()+".tmp";std::ofstream o(tmp,std::ios::binary);if(!o)throw std::runtime_error("index write");
 o.write("ARCI",4);put(o,x.version);put(o,x.fingerprint.size);put(o,x.fingerprint.mtime);strput(o,x.fingerprint.sha256);
 uint32_t n=x.points.size();put(o,n);for(auto&c:x.points){put(o,c.logical);put(o,c.compressed);uint32_t z=c.state.size();put(o,z);o.write((char*)c.state.data(),z);}
 o.flush();if(!o)throw std::runtime_error("index write failed");o.close();std::filesystem::rename(tmp,p);
}
Index load(const std::filesystem::path&p,const Fingerprint&expected){
 std::ifstream i(p,std::ios::binary);if(!i)throw std::runtime_error("index missing");
 char m[4];i.read(m,4);if(std::memcmp(m,"ARCI",4))throw std::runtime_error("bad index magic");
 Index x;x.version=get<uint32_t>(i);x.fingerprint.size=get<uint64_t>(i);x.fingerprint.mtime=get<int64_t>(i);x.fingerprint.sha256=strget(i);
 if(x.version!=1||x.fingerprint.size!=expected.size||x.fingerprint.mtime!=expected.mtime||x.fingerprint.sha256!=expected.sha256)throw std::runtime_error("stale index");
 auto n=get<uint32_t>(i);if(n>10000000)throw std::runtime_error("invalid checkpoint count");
 for(uint32_t k=0;k<n;k++){Checkpoint c;c.logical=get<uint64_t>(i);c.compressed=get<uint64_t>(i);auto z=get<uint32_t>(i);if(z>64*1024*1024)throw std::runtime_error("state too large");c.state.resize(z);i.read((char*)c.state.data(),z);if(!i)throw std::runtime_error("truncated state");x.points.push_back(std::move(c));}return x;
}
}
