#include "arcidx/index.hpp"
#include "arcidx/zstd_frames.hpp"
#include "arcidx/zip_directory.hpp"
#include "arcidx/zip_entry.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
#include <zstd.h>
#include <bzlib.h>
#include <zlib.h>
int main(){
 using namespace arcidx;
 auto zp=std::filesystem::temp_directory_path()/"arcidx-minimal.zip";
 auto w16=[](std::ofstream&f,uint16_t v){char b[2]={(char)v,(char)(v>>8)};f.write(b,2);};
 auto w32=[&](std::ofstream&f,uint32_t v){w16(f,v&65535);w16(f,v>>16);};
 {std::ofstream zf(zp,std::ios::binary);
  // Empty local file header, then one central directory record, then EOCD.
  w32(zf,0x04034b50);w16(zf,20);w16(zf,0);w16(zf,0);w16(zf,0);w16(zf,0);w32(zf,0);w32(zf,0);w32(zf,0);w16(zf,1);w16(zf,0);zf.put('x');
  uint32_t cdpos=31;w32(zf,0x02014b50);w16(zf,20);w16(zf,20);w16(zf,0);w16(zf,0);w16(zf,0);w16(zf,0);w32(zf,0);w32(zf,0);w32(zf,0);w16(zf,1);w16(zf,0);w16(zf,0);w16(zf,0);w16(zf,0);w32(zf,0);w32(zf,0);zf.put('x');
  w32(zf,0x06054b50);w16(zf,0);w16(zf,0);w16(zf,1);w16(zf,1);w32(zf,47);w32(zf,cdpos);w16(zf,0);
 }
 auto zd=read_zip_directory(zp);assert(zd.entries.size()==1&&zd.entries[0].name=="x"&&zd.entries[0].method==0);
 auto zr=read_zip_entry(zp,zd.entries[0]);assert(zr.empty());
 std::filesystem::remove(zp);
 // Exercise ZIP method 8 with a real raw-DEFLATE payload and CRC verification.
 auto dp=std::filesystem::temp_directory_path()/"arcidx-deflated-entry.zip";
 std::string plain="a real DEFLATE ZIP entry with enough data to exercise the inflater";
 z_stream dz{};assert(deflateInit2(&dz,6,Z_DEFLATED,-MAX_WBITS,8,Z_DEFAULT_STRATEGY)==Z_OK);
 std::vector<unsigned char> packed(deflateBound(&dz,plain.size()));dz.next_in=(Bytef*)plain.data();dz.avail_in=plain.size();dz.next_out=packed.data();dz.avail_out=packed.size();assert(deflate(&dz,Z_FINISH)==Z_STREAM_END);packed.resize(dz.total_out);deflateEnd(&dz);
 uLong crc=crc32(0L,Z_NULL,0);crc=crc32(crc,(const Bytef*)plain.data(),plain.size());
 {std::ofstream q(dp,std::ios::binary);w32(q,0x04034b50);w16(q,20);w16(q,0);w16(q,8);w16(q,0);w16(q,0);w32(q,(uint32_t)crc);w32(q,packed.size());w32(q,plain.size());w16(q,1);w16(q,0);q.put('d');q.write((char*)packed.data(),packed.size());}
 ZipEntry de;de.name="d";de.method=8;de.crc32=(uint32_t)crc;de.compressed_size=packed.size();de.uncompressed_size=plain.size();
 auto decoded=read_zip_entry(dp,de);assert(std::string(decoded.begin(),decoded.end())==plain);
 auto partial=read_zip_entry_range(dp,de,4,12);assert(std::string(partial.begin(),partial.end())==plain.substr(4,12));
 std::filesystem::remove(dp);
 // ZIP method 12: BZIP2 payload, including size and CRC checks.
 auto bp=std::filesystem::temp_directory_path()/"arcidx-bzip2-entry.zip";
 std::string bplain="BZIP2-compressed ZIP payload used to test method twelve";
 unsigned int bcap=(unsigned int)(bplain.size()*2+600);std::vector<char> bpacked(bcap);
 int brc=BZ2_bzBuffToBuffCompress(bpacked.data(),&bcap,(char*)bplain.data(),(unsigned)bplain.size(),9,0,30);
 assert(brc==BZ_OK);bpacked.resize(bcap);
 uLong bcrc=crc32(0L,Z_NULL,0);bcrc=crc32(bcrc,(const Bytef*)bplain.data(),bplain.size());
 {std::ofstream q(bp,std::ios::binary);w32(q,0x04034b50);w16(q,20);w16(q,0);w16(q,12);w16(q,0);w16(q,0);w32(q,(uint32_t)bcrc);w32(q,bpacked.size());w32(q,bplain.size());w16(q,1);w16(q,0);q.put('b');q.write(bpacked.data(),bpacked.size());}
 ZipEntry be;be.name="b";be.method=12;be.crc32=(uint32_t)bcrc;be.compressed_size=bpacked.size();be.uncompressed_size=bplain.size();
 auto bdecoded=read_zip_entry(bp,be);assert(std::string(bdecoded.begin(),bdecoded.end())==bplain);
 auto bpartial=read_zip_entry_range(bp,be,7,9);assert(std::string(bpartial.begin(),bpartial.end())==bplain.substr(7,9));
 std::filesystem::remove(bp);
 auto p=std::filesystem::temp_directory_path()/"arcidx-test.zst";
 std::string a="first frame payload",b="second frame payload";
 std::ofstream o(p,std::ios::binary);std::vector<char>c(ZSTD_compressBound(a.size()));auto n=ZSTD_compress(c.data(),c.size(),a.data(),a.size(),1);o.write(c.data(),n);c.resize(ZSTD_compressBound(b.size()));n=ZSTD_compress(c.data(),c.size(),b.data(),b.size(),1);o.write(c.data(),n);o.close();
 auto f=scan_zstd_frames(p);assert(f.size()==2);auto r=read_zstd_range(p,f,a.size()+2,5);assert(std::string(r.begin(),r.end())=="cond ");
 auto fp=fingerprint(p);Index ix;ix.fingerprint=fp;ix.points.push_back({0,0,{1,2,3}});auto ip=p.string()+".idx";save(ip,ix);auto loaded=load(ip,fp);assert(loaded.points.size()==1&&loaded.points[0].state.size()==3);
 std::filesystem::remove(p);std::filesystem::remove(ip);std::cout<<"ok\n";
}
