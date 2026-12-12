#include "arcidx/zip_directory.hpp"
#include <fstream>
#include <stdexcept>
#include <array>
#include <algorithm>
namespace arcidx { namespace {
uint16_t u16(const uint8_t*p){return uint16_t(p[0]|(p[1]<<8));}
uint32_t u32(const uint8_t*p){return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);}
uint64_t u64(const uint8_t*p){return uint64_t(u32(p))|(uint64_t(u32(p+4))<<32);}
std::vector<uint8_t> readat(std::ifstream&f,uint64_t at,size_t n){std::vector<uint8_t>b(n);f.seekg((std::streamoff)at);f.read((char*)b.data(),n);if((size_t)f.gcount()!=n)throw std::runtime_error("truncated ZIP structure");return b;}
}
ZipDirectory read_zip_directory(const std::filesystem::path&p){
 std::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error("cannot open ZIP");f.seekg(0,std::ios::end);uint64_t size=f.tellg();if(size<22)throw std::runtime_error("file too small for ZIP EOCD");
 size_t tailn=(size_t)std::min<uint64_t>(size,65557);auto tail=readat(f,size-tailn,tailn);size_t eocd=tail.size();
 for(size_t i=tail.size()-22;;--i){if(u32(tail.data()+i)==0x06054b50u){uint16_t comment=u16(tail.data()+i+20);if(i+22+comment==tail.size()){eocd=i;break;}}if(i==0)break;}
 if(eocd==tail.size())throw std::runtime_error("ZIP EOCD not found");
 const uint8_t*e=tail.data()+eocd;uint64_t cdsize=u32(e+12),cdoff=u32(e+16);uint64_t count=u16(e+10);uint32_t disk=u16(e+4),cddisk=u16(e+6);
 if(disk||cddisk)throw std::runtime_error("multi-disk ZIP is not supported by this parser yet");
 bool zip64=count==0xffff||cdsize==0xffffffffu||cdoff==0xffffffffu;
 if(zip64){
  uint64_t absolute=size-tailn+eocd;if(absolute<20)throw std::runtime_error("missing ZIP64 locator");
  auto loc=readat(f,absolute-20,20);if(u32(loc.data())!=0x07064b50u)throw std::runtime_error("ZIP64 locator missing");
  if(u32(loc.data()+4)!=0||u32(loc.data()+16)!=1)throw std::runtime_error("multi-disk ZIP64 unsupported");
  auto z=readat(f,u64(loc.data()+8),56);if(u32(z.data())!=0x06064b50u)throw std::runtime_error("bad ZIP64 EOCD");
  count=u64(z.data()+32);cdsize=u64(z.data()+40);cdoff=u64(z.data()+48);
 }
 if(cdoff>size||cdsize>size-cdoff)throw std::runtime_error("central directory outside file");
 ZipDirectory out;out.central_directory_offset=cdoff;out.central_directory_size=cdsize;uint64_t pos=cdoff,end=cdoff+cdsize;
 while(pos<end){
  auto h=readat(f,pos,46);if(u32(h.data())!=0x02014b50u)throw std::runtime_error("invalid central directory signature");
  uint16_t flags=u16(h.data()+8),method=u16(h.data()+10),nl=u16(h.data()+28),el=u16(h.data()+30),cl=u16(h.data()+32);
  ZipEntry x;x.central_directory_index=out.entries.size();x.flags=flags;x.method=method;x.dos_time=u16(h.data()+12);x.dos_date=u16(h.data()+14);x.crc32=u32(h.data()+16);x.compressed_size=u32(h.data()+20);x.uncompressed_size=u32(h.data()+24);x.disk_start=u16(h.data()+34);x.local_header_offset=u32(h.data()+42);
  auto rest=readat(f,pos+46,(size_t)nl+el+cl);x.name.assign((char*)rest.data(),nl);
  size_t q=nl;while(q<nl+el){if(q+4>nl+el)throw std::runtime_error("bad ZIP extra field");uint16_t id=u16(rest.data()+q),n=u16(rest.data()+q+2);q+=4;if(q+n>nl+el)throw std::runtime_error("truncated ZIP extra field");
   if(id==0x9901){if(n!=7)throw std::runtime_error("invalid WinZip AES extra field");x.aes_version=u16(rest.data()+q);x.aes_vendor_id=u16(rest.data()+q+2);x.aes_strength=rest[q+4];x.aes_method=u16(rest.data()+q+5);if((x.aes_version!=1&&x.aes_version!=2)||x.aes_vendor_id!=0x4541||x.aes_strength<1||x.aes_strength>3||method!=99)throw std::runtime_error("invalid/unsupported WinZip AES metadata");x.aes=true;}
   if(id==0x0017){if(n<8)throw std::runtime_error("truncated PKWARE Strong Encryption extra field");x.strong_format=u16(rest.data()+q);x.strong_algorithm=u16(rest.data()+q+2);x.strong_bit_length=u16(rest.data()+q+4);x.strong_flags=u16(rest.data()+q+6);if(x.strong_format!=2)throw std::runtime_error("unsupported PKWARE Strong Encryption extra-field format");if(x.strong_flags!=1&&x.strong_flags!=2&&x.strong_flags!=3)throw std::runtime_error("PKWARE Strong Encryption requires unsupported certificate/reserved processing flags");if(x.strong_bit_length<32||x.strong_bit_length>448)throw std::runtime_error("invalid PKWARE Strong Encryption key length");x.strong_encryption=true;}
   if(id==1){size_t v=q;if(x.uncompressed_size==0xffffffffu){if(v+8>q+n)throw std::runtime_error("bad ZIP64 size extra");x.uncompressed_size=u64(rest.data()+v);v+=8;}
    if(x.compressed_size==0xffffffffu){if(v+8>q+n)throw std::runtime_error("bad ZIP64 compressed size");x.compressed_size=u64(rest.data()+v);v+=8;}
    if(x.local_header_offset==0xffffffffu){if(v+8>q+n)throw std::runtime_error("bad ZIP64 local offset");x.local_header_offset=u64(rest.data()+v);v+=8;}
    if(x.disk_start==0xffffu){if(v+4>q+n)throw std::runtime_error("bad ZIP64 disk");x.disk_start=u32(rest.data()+v);}
    x.zip64=true;
   }q+=n;
  }
  x.encrypted=(flags&1)!=0;bool strong_bits=(flags&0x41)==0x41;if(strong_bits&&!x.strong_encryption)throw std::runtime_error("PKWARE Strong Encryption flags are set but central extra field 0x0017 is missing");if(x.strong_encryption&&!strong_bits)throw std::runtime_error("PKWARE Strong Encryption extra field is present without both required general-purpose flag bits");if(x.aes&&!x.encrypted)throw std::runtime_error("WinZip AES entry missing encryption flag");
  if(x.disk_start)throw std::runtime_error("entry resides on another ZIP disk");
  out.entries.push_back(std::move(x));pos+=46+nl+el+cl;
 }
 if(pos!=end||out.entries.size()!=count)throw std::runtime_error("central directory count/size mismatch");
 return out;
}
}
