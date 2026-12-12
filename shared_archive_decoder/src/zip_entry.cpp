#include "arcidx/zip_entry.hpp"
#include <zlib.h>
#include <bzlib.h>
#include <fstream>
#include <array>
#include <algorithm>
#include <stdexcept>
namespace arcidx { namespace {
uint16_t u16(const uint8_t*p){return uint16_t(p[0]|(p[1]<<8));}
uint32_t u32(const uint8_t*p){return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);}
std::vector<uint8_t> read_exact(std::ifstream&f,uint64_t off,size_t n){std::vector<uint8_t>b(n);f.seekg((std::streamoff)off);f.read((char*)b.data(),n);if((size_t)f.gcount()!=n)throw std::runtime_error("truncated ZIP entry");return b;}
struct Payload {uint64_t offset;};
Payload payload_offset(std::ifstream&f,const ZipEntry&e){
 auto h=read_exact(f,e.local_header_offset,30);if(u32(h.data())!=0x04034b50)throw std::runtime_error("bad local ZIP header signature");
 uint16_t flags=u16(h.data()+6),method=u16(h.data()+8),nl=u16(h.data()+26),el=u16(h.data()+28);
 if(method!=e.method||flags!=e.flags)throw std::runtime_error("local/central ZIP header mismatch");
 auto name=read_exact(f,e.local_header_offset+30,nl);if(std::string(name.begin(),name.end())!=e.name)throw std::runtime_error("local/central filename mismatch");
 uint64_t off=e.local_header_offset+30ull+nl+el;
 if(off>UINT64_MAX-e.compressed_size)throw std::runtime_error("ZIP payload offset overflow");
 return {off};
}
void crc_check(const std::vector<uint8_t>&d,const ZipEntry&e){uLong c=crc32(0L,Z_NULL,0);size_t pos=0;while(pos<d.size()){uInt n=(uInt)std::min<size_t>(d.size()-pos,UINT_MAX);c=crc32(c,d.data()+pos,n);pos+=n;}if((uint32_t)c!=e.crc32)throw std::runtime_error("ZIP CRC-32 mismatch");}
std::vector<uint8_t> bunzip(const std::vector<uint8_t>& in,uint64_t expected){
 if(expected>SIZE_MAX)throw std::runtime_error("BZIP2 output too large for address space");
 bz_stream z{};int rc=BZ2_bzDecompressInit(&z,0,0);if(rc!=BZ_OK)throw std::runtime_error("BZIP2 decoder init failed");
 std::vector<uint8_t> out;out.reserve((size_t)std::min<uint64_t>(expected,64*1024*1024));
 std::array<char,65536> block{};size_t pos=0;
 try {
  for(;;){
   if(z.avail_in==0&&pos<in.size()){size_t n=std::min<size_t>(in.size()-pos,UINT_MAX);z.next_in=(char*)in.data()+pos;z.avail_in=(unsigned)n;pos+=n;}
   z.next_out=block.data();z.avail_out=(unsigned)block.size();rc=BZ2_bzDecompress(&z);
   size_t produced=block.size()-z.avail_out;
   if(produced>expected-out.size())throw std::runtime_error("BZIP2 output exceeds declared ZIP size");
   out.insert(out.end(),(uint8_t*)block.data(),(uint8_t*)block.data()+produced);
   if(rc==BZ_STREAM_END)break;
   if(rc!=BZ_OK)throw std::runtime_error("invalid BZIP2 ZIP payload");
   if(z.avail_in==0&&pos==in.size()&&produced==0)throw std::runtime_error("truncated BZIP2 ZIP payload");
  }
  if(pos-z.avail_in!=in.size())throw std::runtime_error("trailing bytes in BZIP2 ZIP payload");
  if(out.size()!=expected)throw std::runtime_error("ZIP uncompressed size mismatch");
 } catch(...){BZ2_bzDecompressEnd(&z);throw;}
 BZ2_bzDecompressEnd(&z);return out;
}
std::vector<uint8_t> inflate_raw(const std::vector<uint8_t>&in,uint64_t expected){
 z_stream z{};if(inflateInit2(&z,-MAX_WBITS)!=Z_OK)throw std::runtime_error("inflate init failed");
 std::vector<uint8_t>out;out.reserve((size_t)std::min<uint64_t>(expected,64*1024*1024));
 std::array<uint8_t,65536>b{};size_t pos=0;int ret=Z_OK;
 while(ret!=Z_STREAM_END){if(!z.avail_in&&pos<in.size()){size_t n=std::min<size_t>(in.size()-pos,UINT_MAX);z.next_in=(Bytef*)in.data()+pos;z.avail_in=(uInt)n;pos+=n;}
 z.next_out=b.data();z.avail_out=b.size();ret=inflate(&z,Z_NO_FLUSH);if(ret!=Z_OK&&ret!=Z_STREAM_END){inflateEnd(&z);throw std::runtime_error(std::string("invalid raw DEFLATE payload ret=")+std::to_string(ret)+(z.msg?std::string(" msg=")+z.msg:""));}
 size_t n=b.size()-z.avail_out;if(n>expected-out.size()){inflateEnd(&z);throw std::runtime_error("ZIP output exceeds declared size");}out.insert(out.end(),b.begin(),b.begin()+n);
 if(ret!=Z_STREAM_END&&!z.avail_in&&pos==in.size()&&n==0){inflateEnd(&z);throw std::runtime_error("truncated DEFLATE payload");}
 }
 bool consumed=(pos-z.avail_in)==in.size();inflateEnd(&z);if(!consumed)throw std::runtime_error("trailing bytes in DEFLATE payload");
 if(out.size()!=expected)throw std::runtime_error("ZIP uncompressed size mismatch");return out;
}
}
std::vector<uint8_t> read_zip_entry(const std::filesystem::path&p,const ZipEntry&e,ZipReadOptions opt){
 if(e.encrypted||e.strong_encryption)throw std::runtime_error("encrypted ZIP entries are not yet supported");
 if(e.uncompressed_size>SIZE_MAX||e.compressed_size>SIZE_MAX)throw std::runtime_error("ZIP entry too large for address space");
 std::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error("cannot open ZIP");
 auto po=payload_offset(f,e);auto in=read_exact(f,po.offset,(size_t)e.compressed_size);std::vector<uint8_t>out;
 if(e.method==0){if(e.compressed_size!=e.uncompressed_size)throw std::runtime_error("stored ZIP size mismatch");out=std::move(in);}
 else if(e.method==8)out=inflate_raw(in,e.uncompressed_size);
 else if(e.method==12)out=bunzip(in,e.uncompressed_size);
 else throw std::runtime_error("unsupported ZIP compression method: "+std::to_string(e.method));
 if(opt.verify_crc)crc_check(out,e);return out;
}
std::vector<uint8_t> read_zip_entry_range(const std::filesystem::path&p,const ZipEntry&e,uint64_t off,uint64_t len,ZipReadOptions opt){
 if(off>e.uncompressed_size||len>e.uncompressed_size-off)throw std::out_of_range("ZIP range outside entry");
 if(e.method==0&&!e.encrypted){std::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error("cannot open ZIP");auto po=payload_offset(f,e);auto r=read_exact(f,po.offset+off,(size_t)len);if(opt.verify_crc&&off==0&&len==e.uncompressed_size)crc_check(r,e);return r;}
 auto all=read_zip_entry(p,e,opt);return {all.begin()+off,all.begin()+off+len};
}
}
