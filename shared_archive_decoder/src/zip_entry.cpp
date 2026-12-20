#include "arcidx/zip_entry.hpp"
#include "arcidx/zstd_frames.hpp"
#include <zlib.h>
#include <bzlib.h>
#include <lzma.h>
#include <zstd.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <archive.h>
#include <archive_entry.h>
#include <fstream>
#include <array>
#include <algorithm>
#include <stdexcept>
#include <memory>
#include <cstring>
namespace arcidx { namespace {
uint16_t u16(const uint8_t*p){return uint16_t(p[0]|(p[1]<<8));}
uint32_t u32(const uint8_t*p){return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);}
std::vector<uint8_t> read_exact(std::ifstream&f,uint64_t off,size_t n){std::vector<uint8_t>b(n);f.seekg((std::streamoff)off);f.read((char*)b.data(),n);if((size_t)f.gcount()!=n)throw std::runtime_error("truncated ZIP entry");return b;}
struct Payload {uint64_t offset;};
Payload payload_offset(std::ifstream&f,const ZipEntry&e){auto h=read_exact(f,e.local_header_offset,30);if(u32(h.data())!=0x04034b50)throw std::runtime_error("bad local ZIP header signature");uint16_t flags=u16(h.data()+6),method=u16(h.data()+8),nl=u16(h.data()+26),el=u16(h.data()+28);if(method!=e.method||flags!=e.flags)throw std::runtime_error("local/central ZIP header mismatch");auto name=read_exact(f,e.local_header_offset+30,nl);if(std::string(name.begin(),name.end())!=e.name)throw std::runtime_error("local/central filename mismatch");return {e.local_header_offset+30ull+nl+el};}
void crc_check(const std::vector<uint8_t>&d,const ZipEntry&e){uLong c=crc32(0L,Z_NULL,0);size_t pos=0;while(pos<d.size()){uInt n=(uInt)std::min<size_t>(d.size()-pos,UINT_MAX);c=crc32(c,d.data()+pos,n);pos+=n;}if((uint32_t)c!=e.crc32)throw std::runtime_error("ZIP CRC-32 mismatch");}
std::vector<uint8_t> inflate_raw(const std::vector<uint8_t>&in,uint64_t expected){z_stream z{};if(inflateInit2(&z,-MAX_WBITS)!=Z_OK)throw std::runtime_error("inflate init failed");std::vector<uint8_t>out;out.reserve((size_t)std::min<uint64_t>(expected,64*1024*1024));std::array<uint8_t,65536>b{};size_t pos=0;int ret=Z_OK;while(ret!=Z_STREAM_END){if(!z.avail_in&&pos<in.size()){size_t n=std::min<size_t>(in.size()-pos,UINT_MAX);z.next_in=(Bytef*)in.data()+pos;z.avail_in=(uInt)n;pos+=n;}z.next_out=b.data();z.avail_out=b.size();ret=inflate(&z,Z_NO_FLUSH);if(ret!=Z_OK&&ret!=Z_STREAM_END){inflateEnd(&z);throw std::runtime_error("invalid raw DEFLATE payload");}size_t n=b.size()-z.avail_out;if(n>expected-out.size()){inflateEnd(&z);throw std::runtime_error("ZIP output exceeds declared size");}out.insert(out.end(),b.begin(),b.begin()+n);if(ret!=Z_STREAM_END&&!z.avail_in&&pos==in.size()&&n==0){inflateEnd(&z);throw std::runtime_error("truncated DEFLATE payload");}}bool consumed=(pos-z.avail_in)==in.size();inflateEnd(&z);if(!consumed)throw std::runtime_error("trailing bytes in DEFLATE payload");if(out.size()!=expected)throw std::runtime_error("ZIP uncompressed size mismatch");return out;}

std::vector<uint8_t> inflate_raw_range(const std::vector<uint8_t>& in,const ZipEntry& e,uint64_t offset,uint64_t length,bool verify_crc){
 z_stream z{}; if(inflateInit2(&z,-MAX_WBITS)!=Z_OK) throw std::runtime_error("inflate init failed");
 std::vector<uint8_t> selected; if(length>SIZE_MAX) { inflateEnd(&z); throw std::runtime_error("requested ZIP range too large"); }
 selected.reserve((size_t)length); std::array<uint8_t,65536> buf{}; size_t input_pos=0; uint64_t output_pos=0; int rc=Z_OK; uLong crc=crc32(0L,Z_NULL,0);
 while(rc!=Z_STREAM_END){
   if(z.avail_in==0 && input_pos<in.size()){ size_t n=std::min<size_t>(in.size()-input_pos,UINT_MAX); z.next_in=(Bytef*)in.data()+input_pos; z.avail_in=(uInt)n; input_pos+=n; }
   z.next_out=buf.data(); z.avail_out=(uInt)buf.size(); rc=inflate(&z,Z_NO_FLUSH);
   if(rc!=Z_OK && rc!=Z_STREAM_END){ inflateEnd(&z); throw std::runtime_error("invalid raw DEFLATE payload"); }
   size_t made=buf.size()-z.avail_out;
   if((uint64_t)made>e.uncompressed_size-output_pos){ inflateEnd(&z); throw std::runtime_error("ZIP output exceeds declared size"); }
   if(verify_crc && made){ size_t left=made, at=0; while(left){uInt n=(uInt)std::min<size_t>(left,UINT_MAX);crc=crc32(crc,buf.data()+at,n);at+=n;left-=n;} }
   uint64_t chunk_end=output_pos+made, wanted_end=offset+length;
   uint64_t copy_begin=std::max(output_pos,offset), copy_end=std::min(chunk_end,wanted_end);
   if(copy_end>copy_begin){ size_t begin=(size_t)(copy_begin-output_pos), count=(size_t)(copy_end-copy_begin); selected.insert(selected.end(),buf.begin()+begin,buf.begin()+begin+count); }
   output_pos=chunk_end;
   if(rc!=Z_STREAM_END && z.avail_in==0 && input_pos==in.size() && made==0){inflateEnd(&z);throw std::runtime_error("truncated DEFLATE payload");}
 }
 bool consumed=(input_pos-z.avail_in)==in.size(); inflateEnd(&z);
 if(!consumed) throw std::runtime_error("trailing bytes in DEFLATE payload");
 if(output_pos!=e.uncompressed_size) throw std::runtime_error("ZIP uncompressed size mismatch");
 if(selected.size()!=length) throw std::runtime_error("DEFLATE range extraction produced an incomplete range");
 if(verify_crc && (uint32_t)crc!=e.crc32) throw std::runtime_error("ZIP CRC-32 mismatch");
 return selected;
}

// File-backed raw-DEFLATE range reader. Unlike the vector-backed variant,
// this keeps both compressed input and discarded output bounded for large
// archive members. It still starts at the beginning of the stream; persistent
// restart checkpoints are a separate feature.
std::vector<uint8_t> stored_range_file(std::ifstream& file,uint64_t data_offset,
                                       const ZipEntry& e,uint64_t offset,uint64_t length,
                                       bool verify_crc){
 if(length>SIZE_MAX) throw std::runtime_error("requested ZIP range too large");
 std::vector<uint8_t> selected; selected.reserve((size_t)length);
 std::array<uint8_t,65536> buf{}; uint64_t pos=0; uLong crc=crc32(0L,Z_NULL,0);
 while(pos<e.uncompressed_size){
   size_t n=(size_t)std::min<uint64_t>(buf.size(),e.uncompressed_size-pos);
   file.clear(); file.seekg((std::streamoff)(data_offset+pos));
   file.read((char*)buf.data(),(std::streamsize)n);
   if((size_t)file.gcount()!=n) throw std::runtime_error("truncated stored ZIP entry");
   if(verify_crc) crc=crc32(crc,buf.data(),(uInt)n);
   uint64_t end=pos+n, wanted_end=offset+length;
   uint64_t begin=std::max(pos,offset), copy_end=std::min(end,wanted_end);
   if(copy_end>begin){size_t at=(size_t)(begin-pos), count=(size_t)(copy_end-begin);selected.insert(selected.end(),buf.begin()+at,buf.begin()+at+count);}
   pos=end;
 }
 if(selected.size()!=length) throw std::runtime_error("stored ZIP range extraction produced an incomplete range");
 if(verify_crc && (uint32_t)crc!=e.crc32) throw std::runtime_error("ZIP CRC-32 mismatch");
 return selected;
}

std::vector<uint8_t> inflate_raw_range_file(std::ifstream& file,uint64_t data_offset,
                                            uint64_t compressed_size,const ZipEntry& e,
                                            uint64_t offset,uint64_t length,bool verify_crc){
 z_stream z{};
 if(inflateInit2(&z,-MAX_WBITS)!=Z_OK) throw std::runtime_error("inflate init failed");
 std::vector<uint8_t> selected;
 if(length>SIZE_MAX){inflateEnd(&z);throw std::runtime_error("requested ZIP range too large");}
 selected.reserve((size_t)length);
 std::array<uint8_t,65536> input{}, output{};
 uint64_t input_read=0, output_pos=0;
 int rc=Z_OK; uLong crc=crc32(0L,Z_NULL,0);
 while(rc!=Z_STREAM_END){
   if(z.avail_in==0 && input_read<compressed_size){
     size_t n=(size_t)std::min<uint64_t>(input.size(),compressed_size-input_read);
     file.clear(); file.seekg((std::streamoff)(data_offset+input_read));
     file.read((char*)input.data(),(std::streamsize)n);
     if((size_t)file.gcount()!=n){inflateEnd(&z);throw std::runtime_error("truncated ZIP DEFLATE payload");}
     z.next_in=input.data(); z.avail_in=(uInt)n; input_read+=n;
   }
   z.next_out=output.data(); z.avail_out=(uInt)output.size();
   rc=inflate(&z,Z_NO_FLUSH);
   if(rc!=Z_OK && rc!=Z_STREAM_END){inflateEnd(&z);throw std::runtime_error("invalid raw DEFLATE payload");}
   size_t made=output.size()-z.avail_out;
   if(output_pos>e.uncompressed_size || made>e.uncompressed_size-output_pos){inflateEnd(&z);throw std::runtime_error("ZIP output exceeds declared size");}
   if(verify_crc && made){size_t at=0,left=made;while(left){uInt n=(uInt)std::min<size_t>(left,UINT_MAX);crc=crc32(crc,output.data()+at,n);at+=n;left-=n;}}
   uint64_t chunk_end=output_pos+made, wanted_end=offset+length;
   uint64_t begin=std::max(output_pos,offset), end=std::min(chunk_end,wanted_end);
   if(end>begin){size_t at=(size_t)(begin-output_pos), n=(size_t)(end-begin);selected.insert(selected.end(),output.begin()+at,output.begin()+at+n);}
   output_pos=chunk_end;
   if(rc!=Z_STREAM_END && z.avail_in==0 && input_read==compressed_size && made==0){inflateEnd(&z);throw std::runtime_error("truncated DEFLATE payload");}
 }
 bool consumed=(input_read-z.avail_in)==compressed_size;
 inflateEnd(&z);
 if(!consumed) throw std::runtime_error("trailing bytes in DEFLATE payload");
 if(output_pos!=e.uncompressed_size) throw std::runtime_error("ZIP uncompressed size mismatch");
 if(selected.size()!=length) throw std::runtime_error("DEFLATE range extraction produced an incomplete range");
 if(verify_crc && (uint32_t)crc!=e.crc32) throw std::runtime_error("ZIP CRC-32 mismatch");
 return selected;
}

std::vector<uint8_t> bzip2_range_file(std::ifstream& file,uint64_t data_offset,
                                      uint64_t compressed_size,const ZipEntry& e,
                                      uint64_t offset,uint64_t length,bool verify_crc){
 if(length>SIZE_MAX) throw std::runtime_error("requested ZIP range too large");
 bz_stream z{}; if(BZ2_bzDecompressInit(&z,0,0)!=BZ_OK) throw std::runtime_error("BZIP2 init failed");
 std::vector<uint8_t> selected; selected.reserve((size_t)length);
 std::array<char,65536> input{}, output{}; uint64_t input_read=0, output_pos=0;
 int rc=BZ_OK; uLong crc=crc32(0L,Z_NULL,0);
 while(rc!=BZ_STREAM_END){
   if(z.avail_in==0 && input_read<compressed_size){
     size_t n=(size_t)std::min<uint64_t>(input.size(),compressed_size-input_read);
     file.clear(); file.seekg((std::streamoff)(data_offset+input_read));
     file.read(input.data(),(std::streamsize)n);
     if((size_t)file.gcount()!=n){BZ2_bzDecompressEnd(&z);throw std::runtime_error("truncated ZIP BZIP2 payload");}
     z.next_in=input.data(); z.avail_in=(unsigned)n; input_read+=n;
   }
   z.next_out=output.data(); z.avail_out=(unsigned)output.size();
   rc=BZ2_bzDecompress(&z);
   if(rc!=BZ_OK && rc!=BZ_STREAM_END){BZ2_bzDecompressEnd(&z);throw std::runtime_error("invalid ZIP BZIP2 payload");}
   size_t made=output.size()-z.avail_out;
   if(output_pos>e.uncompressed_size || made>e.uncompressed_size-output_pos){BZ2_bzDecompressEnd(&z);throw std::runtime_error("ZIP output exceeds declared size");}
   if(verify_crc && made) crc=crc32(crc,(const Bytef*)output.data(),(uInt)made);
   uint64_t chunk_end=output_pos+made, wanted_end=offset+length;
   uint64_t begin=std::max(output_pos,offset), end=std::min(chunk_end,wanted_end);
   if(end>begin){size_t at=(size_t)(begin-output_pos), count=(size_t)(end-begin);selected.insert(selected.end(),output.begin()+at,output.begin()+at+count);}
   output_pos=chunk_end;
   if(rc!=BZ_STREAM_END && z.avail_in==0 && input_read==compressed_size && made==0){BZ2_bzDecompressEnd(&z);throw std::runtime_error("truncated ZIP BZIP2 payload");}
 }
 bool consumed=(input_read-z.avail_in)==compressed_size; BZ2_bzDecompressEnd(&z);
 if(!consumed) throw std::runtime_error("trailing bytes in ZIP BZIP2 payload");
 if(output_pos!=e.uncompressed_size) throw std::runtime_error("ZIP uncompressed size mismatch");
 if(selected.size()!=length) throw std::runtime_error("BZIP2 range extraction produced an incomplete range");
 if(verify_crc && (uint32_t)crc!=e.crc32) throw std::runtime_error("ZIP CRC-32 mismatch");
 return selected;
}

std::vector<uint8_t> bzip2_decode(const std::vector<uint8_t>& in,uint64_t expected){
 if(expected>SIZE_MAX)throw std::runtime_error("BZIP2 output too large");
 bz_stream s{};if(BZ2_bzDecompressInit(&s,0,0)!=BZ_OK)throw std::runtime_error("BZIP2 init failed");
 std::vector<uint8_t> out;out.reserve((size_t)expected);std::array<char,65536> buf{};size_t pos=0;int rc=BZ_OK;
 while(rc==BZ_OK){if(s.avail_in==0&&pos<in.size()){unsigned n=(unsigned)std::min<size_t>(in.size()-pos,UINT_MAX);s.next_in=(char*)in.data()+pos;s.avail_in=n;pos+=n;}s.next_out=buf.data();s.avail_out=buf.size();rc=BZ2_bzDecompress(&s);size_t made=buf.size()-s.avail_out;if(made>expected-out.size()){BZ2_bzDecompressEnd(&s);throw std::runtime_error("BZIP2 output exceeds declared size");}out.insert(out.end(),buf.data(),buf.data()+made);if(rc==BZ_OK&&s.avail_in==0&&pos==in.size()&&made==0){BZ2_bzDecompressEnd(&s);throw std::runtime_error("truncated BZIP2 payload");}}
 bool consumed=(pos-s.avail_in)==in.size();BZ2_bzDecompressEnd(&s);if(rc!=BZ_STREAM_END)throw std::runtime_error("invalid BZIP2 payload");if(!consumed)throw std::runtime_error("trailing bytes in BZIP2 payload");if(out.size()!=expected)throw std::runtime_error("BZIP2 uncompressed size mismatch");return {out.begin(),out.end()};
}
std::vector<uint8_t> lzma_stream_decode(const std::vector<uint8_t>&in,uint64_t expected,bool xz){
 if(expected>SIZE_MAX)throw std::runtime_error("LZMA output too large");lzma_stream st=LZMA_STREAM_INIT; lzma_ret init=xz?lzma_stream_decoder(&st,UINT64_MAX,LZMA_TELL_UNSUPPORTED_CHECK):LZMA_PROG_ERROR;if(init!=LZMA_OK)throw std::runtime_error("XZ decoder initialization failed");
 st.next_in=in.data();st.avail_in=in.size();std::vector<uint8_t>out;out.reserve((size_t)expected);std::array<uint8_t,65536>buf{};lzma_ret rc=LZMA_OK;
 while(rc==LZMA_OK){st.next_out=buf.data();st.avail_out=buf.size();rc=lzma_code(&st,LZMA_FINISH);size_t made=buf.size()-st.avail_out;if(made>expected-out.size()){lzma_end(&st);throw std::runtime_error("XZ output exceeds declared size");}out.insert(out.end(),buf.begin(),buf.begin()+made);if(rc==LZMA_OK&&st.avail_in==0&&made==0){lzma_end(&st);throw std::runtime_error("truncated XZ payload");}}
 bool consumed=st.avail_in==0;lzma_end(&st);if(rc!=LZMA_STREAM_END)throw std::runtime_error("invalid XZ payload");if(!consumed)throw std::runtime_error("trailing bytes in XZ payload");if(out.size()!=expected)throw std::runtime_error("XZ uncompressed size mismatch");return out;
}
std::vector<uint8_t> zip_lzma_decode(const std::vector<uint8_t>&in,uint64_t expected){
 if(in.size()<9)throw std::runtime_error("truncated ZIP-LZMA header");uint16_t props=u16(in.data()+2);if(props!=5||in.size()<4+props)throw std::runtime_error("unsupported ZIP-LZMA properties size");lzma_filter filters[2]={{LZMA_FILTER_LZMA1,nullptr},{LZMA_VLI_UNKNOWN,nullptr}};if(lzma_properties_decode(&filters[0],nullptr,in.data()+4,props)!=LZMA_OK)throw std::runtime_error("invalid ZIP-LZMA properties");
 lzma_stream st=LZMA_STREAM_INIT;if(lzma_raw_decoder(&st,filters)!=LZMA_OK){lzma_filters_free(filters,nullptr);throw std::runtime_error("ZIP-LZMA decoder initialization failed");}lzma_filters_free(filters,nullptr);st.next_in=in.data()+9;st.avail_in=in.size()-9;std::vector<uint8_t>out;out.reserve((size_t)std::min<uint64_t>(expected,SIZE_MAX));std::array<uint8_t,65536>buf{};lzma_ret rc=LZMA_OK;
 while(rc==LZMA_OK){st.next_out=buf.data();st.avail_out=buf.size();rc=lzma_code(&st,LZMA_FINISH);size_t made=buf.size()-st.avail_out;if(made>expected-out.size()){lzma_end(&st);throw std::runtime_error("ZIP-LZMA output exceeds declared size");}out.insert(out.end(),buf.begin(),buf.begin()+made);if(rc==LZMA_OK&&st.avail_in==0&&made==0){lzma_end(&st);throw std::runtime_error("truncated ZIP-LZMA payload");}}
 bool consumed=st.avail_in==0;lzma_end(&st);if(rc!=LZMA_STREAM_END)throw std::runtime_error("invalid ZIP-LZMA payload");if(!consumed)throw std::runtime_error("trailing bytes in ZIP-LZMA payload");if(out.size()!=expected)throw std::runtime_error("ZIP-LZMA uncompressed size mismatch");return out;
}
// File-backed range extraction for ZIP-LZMA (method 14) and XZ (method 95).
// Compressed input and discarded output are bounded to 64 KiB buffers. This is
// still a sequential decode from the stream start, not a persistent checkpoint.
std::vector<uint8_t> lzma_range_file(std::ifstream& file,uint64_t data_offset,
                                     uint64_t compressed_size,const ZipEntry& e,
                                     uint64_t offset,uint64_t length,bool xz,
                                     bool verify_crc){
 if(length>SIZE_MAX) throw std::runtime_error("requested ZIP range too large");
 uint64_t prefix=xz?0:9;
 if(compressed_size<prefix) throw std::runtime_error("truncated ZIP-LZMA/XZ payload");
 lzma_stream st=LZMA_STREAM_INIT;
 lzma_filter filters[2]={{LZMA_FILTER_LZMA1,nullptr},{LZMA_VLI_UNKNOWN,nullptr}};
 uint64_t input_pos=prefix;
 if(xz){
   if(lzma_stream_decoder(&st,UINT64_MAX,LZMA_TELL_UNSUPPORTED_CHECK)!=LZMA_OK)
     throw std::runtime_error("XZ decoder initialization failed");
 }else{
   auto hdr=read_exact(file,data_offset,9);
   uint16_t version=u16(hdr.data()), props=u16(hdr.data()+2);
   if(version!=0 || props!=5) throw std::runtime_error("unsupported ZIP-LZMA header");
   if(lzma_properties_decode(&filters[0],nullptr,hdr.data()+4,props)!=LZMA_OK)
     throw std::runtime_error("invalid ZIP-LZMA properties");
   lzma_ret init=lzma_raw_decoder(&st,filters);
   lzma_filters_free(filters,nullptr);
   if(init!=LZMA_OK) throw std::runtime_error("ZIP-LZMA decoder initialization failed");
 }
 std::vector<uint8_t> selected; selected.reserve((size_t)length);
 std::array<uint8_t,65536> input{}, output{};
 uint64_t output_pos=0; lzma_ret rc=LZMA_OK; uLong crc=crc32(0L,Z_NULL,0);
 while(rc!=LZMA_STREAM_END){
   if(st.avail_in==0 && input_pos<compressed_size){
     size_t n=(size_t)std::min<uint64_t>(input.size(),compressed_size-input_pos);
     file.clear(); file.seekg((std::streamoff)(data_offset+input_pos));
     file.read((char*)input.data(),(std::streamsize)n);
     if((size_t)file.gcount()!=n){lzma_end(&st);throw std::runtime_error("truncated ZIP-LZMA/XZ input");}
     st.next_in=input.data(); st.avail_in=n; input_pos+=n;
   }
   st.next_out=output.data(); st.avail_out=output.size();
   rc=lzma_code(&st,LZMA_FINISH);
   size_t made=output.size()-st.avail_out;
   if(rc!=LZMA_OK && rc!=LZMA_STREAM_END){lzma_end(&st);throw std::runtime_error(xz?"invalid XZ payload":"invalid ZIP-LZMA payload");}
   if(output_pos>e.uncompressed_size || made>e.uncompressed_size-output_pos){lzma_end(&st);throw std::runtime_error("ZIP output exceeds declared size");}
   if(verify_crc && made) crc=crc32(crc,output.data(),(uInt)made);
   uint64_t chunk_end=output_pos+made, wanted_end=offset+length;
   uint64_t begin=std::max(output_pos,offset), end=std::min(chunk_end,wanted_end);
   if(end>begin){size_t at=(size_t)(begin-output_pos), n=(size_t)(end-begin);selected.insert(selected.end(),output.begin()+at,output.begin()+at+n);}
   output_pos=chunk_end;
   if(rc==LZMA_OK && st.avail_in==0 && input_pos==compressed_size && made==0){lzma_end(&st);throw std::runtime_error("truncated ZIP-LZMA/XZ stream");}
 }
 bool consumed=(input_pos-st.avail_in)==compressed_size;
 lzma_end(&st);
 if(!consumed) throw std::runtime_error("trailing bytes in ZIP-LZMA/XZ payload");
 if(output_pos!=e.uncompressed_size) throw std::runtime_error("ZIP uncompressed size mismatch");
 if(selected.size()!=length) throw std::runtime_error("LZMA/XZ range extraction produced an incomplete range");
 if(verify_crc && (uint32_t)crc!=e.crc32) throw std::runtime_error("ZIP CRC-32 mismatch");
 return selected;
}

std::vector<uint8_t> zstd_decode(const std::vector<uint8_t>&in,uint64_t expected){if(expected>SIZE_MAX)throw std::runtime_error("Zstandard output too large");std::vector<uint8_t>out((size_t)expected);size_t n=ZSTD_decompress(out.data(),out.size(),in.data(),in.size());if(ZSTD_isError(n))throw std::runtime_error(std::string("Zstandard decode failed: ")+ZSTD_getErrorName(n));if(n!=expected)throw std::runtime_error("Zstandard uncompressed size mismatch");return out;}
// libarchive's ZIP reader includes a PPMd8 decoder. Use it as a narrow
// compatibility backend for method 98 instead of embedding a second PPMd
// implementation. The custom central-directory parser remains authoritative
// for the metadata passed to this function.
std::vector<uint8_t> libarchive_zip_decode(const std::filesystem::path& path,const ZipEntry& wanted,const std::string& password){
 struct ArchiveDeleter { void operator()(archive* a) const { if(a) archive_read_free(a); } };
 std::unique_ptr<archive,ArchiveDeleter> a(archive_read_new());
 if(!a) throw std::runtime_error("cannot allocate libarchive reader");
 archive_read_support_filter_all(a.get());
 if(archive_read_support_format_zip(a.get())!=ARCHIVE_OK) throw std::runtime_error("libarchive ZIP support unavailable");
 if(!password.empty() && archive_read_add_passphrase(a.get(),password.c_str())!=ARCHIVE_OK)
   throw std::runtime_error("libarchive rejected ZIP passphrase configuration");
 if(archive_read_open_filename(a.get(),path.string().c_str(),64*1024)!=ARCHIVE_OK)
   throw std::runtime_error(std::string("libarchive cannot open ZIP: ")+archive_error_string(a.get()));
 archive_entry* ent=nullptr; int rc=ARCHIVE_OK; uint64_t ordinal=0;
 while((rc=archive_read_next_header(a.get(),&ent))==ARCHIVE_OK || rc==ARCHIVE_WARN){
   if(ordinal++ != wanted.central_directory_index){
     if(archive_read_data_skip(a.get())<ARCHIVE_WARN)
       throw std::runtime_error(std::string("libarchive cannot skip ZIP entry: ")+archive_error_string(a.get()));
     continue;
   }
   const char* name=archive_entry_pathname_utf8(ent); if(!name) name=archive_entry_pathname(ent);
   if(!name || wanted.name!=name) throw std::runtime_error("libarchive entry order/name differs from ZIP central-directory index");
   if(archive_entry_size_is_set(ent) && archive_entry_size(ent)>=0 &&
      (uint64_t)archive_entry_size(ent)!=wanted.uncompressed_size)
     throw std::runtime_error("libarchive entry size differs from ZIP central directory");
   std::vector<uint8_t> out; if(wanted.uncompressed_size>SIZE_MAX) throw std::runtime_error("legacy ZIP output too large");
   out.reserve((size_t)wanted.uncompressed_size); std::array<uint8_t,65536> buf{};
   for(;;){ la_ssize_t n=archive_read_data(a.get(),buf.data(),buf.size()); if(n==0) break; if(n<0) throw std::runtime_error(std::string("libarchive legacy ZIP extraction failed: ")+archive_error_string(a.get()));
     if((uint64_t)n>wanted.uncompressed_size-out.size()) throw std::runtime_error("legacy ZIP output exceeds declared size");
     out.insert(out.end(),buf.begin(),buf.begin()+n);
   }
   if(out.size()!=wanted.uncompressed_size) throw std::runtime_error("legacy ZIP uncompressed size mismatch");
   crc_check(out,wanted); return out;
 }
 if(rc!=ARCHIVE_EOF) throw std::runtime_error(std::string("libarchive ZIP traversal failed: ")+archive_error_string(a.get()));
 throw std::runtime_error("central-directory entry ordinal not found by libarchive ZIP reader");
}

uint32_t crc_byte(uint32_t c){for(int i=0;i<8;i++)c=(c&1)?(c>>1)^0xedb88320u:c>>1;return c;}
struct Pkware {uint32_t k0=0x12345678,k1=0x23456789,k2=0x34567890;void update(uint8_t p){k0=crc_byte(k0^p);k1=(k1+(k0&255))*134775813u+1;k2=crc_byte(k2^(uint8_t)(k1>>24));}uint8_t decrypt(uint8_t c){uint32_t t=k2|2;uint8_t p=c^(uint8_t)((t*(t^1))>>8);update(p);return p;}};
std::vector<uint8_t> pkware_decrypt(const std::vector<uint8_t>&in,const ZipEntry&e,const std::string&password){if(password.empty())throw std::runtime_error("PKWARE encryption requires a non-empty password");if(in.size()<12)throw std::runtime_error("truncated PKWARE encryption header");Pkware z;for(uint8_t c:password)z.update(c);std::vector<uint8_t>out;out.reserve(in.size()-12);for(size_t i=0;i<in.size();i++){uint8_t p=z.decrypt(in[i]);if(i==11){uint8_t expected=(e.flags&8)?(uint8_t)(e.dos_time>>8):(uint8_t)(e.crc32>>24);if(p!=expected)throw std::runtime_error("incorrect ZIP password (PKWARE check byte)");}else if(i>11)out.push_back(p);}return out;}
const EVP_CIPHER* aes_ecb(int n){return n==16?EVP_aes_128_ecb():n==24?EVP_aes_192_ecb():EVP_aes_256_ecb();}
std::vector<uint8_t> aes_ctr_winzip(const std::vector<uint8_t>&cipher,const uint8_t*key,int keylen){std::unique_ptr<EVP_CIPHER_CTX,decltype(&EVP_CIPHER_CTX_free)>ctx(EVP_CIPHER_CTX_new(),EVP_CIPHER_CTX_free);if(!ctx||EVP_EncryptInit_ex(ctx.get(),aes_ecb(keylen),nullptr,key,nullptr)!=1)throw std::runtime_error("AES initialization failed");EVP_CIPHER_CTX_set_padding(ctx.get(),0);std::vector<uint8_t>out(cipher.size());uint32_t counter=1;for(size_t off=0;off<cipher.size();off+=16){uint8_t ctr[16]{};for(int j=0;j<4;j++)ctr[j]=(uint8_t)(counter>>(8*j));uint8_t stream[32];int n=0;if(EVP_EncryptUpdate(ctx.get(),stream,&n,ctr,16)!=1||n!=16)throw std::runtime_error("AES counter generation failed");size_t take=std::min<size_t>(16,cipher.size()-off);for(size_t j=0;j<take;j++)out[off+j]=cipher[off+j]^stream[j];counter++;}EVP_CIPHER_CTX_free(ctx.release());return out;}
std::vector<uint8_t> aes_decrypt(const std::vector<uint8_t>&in,const ZipEntry&e,const std::string&password){if(password.empty())throw std::runtime_error("WinZip AES requires a non-empty password");int keylen=e.aes_strength==1?16:e.aes_strength==2?24:32;size_t saltlen=(size_t)keylen/2;if(in.size()<saltlen+12)throw std::runtime_error("truncated WinZip AES payload");const uint8_t*salt=in.data();const uint8_t*verifier=in.data()+saltlen;size_t cipherlen=in.size()-saltlen-12;const uint8_t*auth=in.data()+saltlen+2+cipherlen;std::vector<uint8_t>derived(2*keylen+2);if(PKCS5_PBKDF2_HMAC_SHA1(password.data(),(int)password.size(),salt,(int)saltlen,1000,derived.size(),derived.data())!=1)throw std::runtime_error("WinZip AES PBKDF2 failed");if(verifier[0]!=derived[2*keylen]||verifier[1]!=derived[2*keylen+1])throw std::runtime_error("incorrect WinZip AES password");uint8_t mac[EVP_MAX_MD_SIZE];unsigned int maclen=0;if(!HMAC(EVP_sha1(),derived.data()+keylen,keylen,in.data()+saltlen+2,cipherlen,mac,&maclen)||maclen<10||CRYPTO_memcmp(mac,auth,10)!=0)throw std::runtime_error("WinZip AES authentication code mismatch");std::vector<uint8_t>cipher(in.begin()+saltlen+2,in.begin()+saltlen+2+cipherlen);return aes_ctr_winzip(cipher,derived.data(),keylen);}
}
std::vector<uint8_t> read_zip_entry(const std::filesystem::path&p,const ZipEntry&e,ZipReadOptions opt){if((e.method==1||e.method==6||e.method==9||e.method==96||e.method==97||e.method==98) && !e.aes && !e.strong_encryption) return libarchive_zip_decode(p,e,opt.password);if(e.strong_encryption){if(e.strong_flags==2)throw std::runtime_error("PKWARE Strong Encryption entry is certificate-only; certificate support is not enabled");if(opt.password.empty())throw std::runtime_error("PKWARE Strong Encryption requires a password");throw std::runtime_error("PKWARE Strong Encryption password decryption is not implemented: the public APPNOTE leaves DeriveKey() undefined; refusing to guess a non-interoperable key derivation");}if(e.uncompressed_size>SIZE_MAX||e.compressed_size>SIZE_MAX)throw std::runtime_error("ZIP entry too large for address space");std::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error("cannot open ZIP");auto po=payload_offset(f,e);auto in=read_exact(f,po.offset,(size_t)e.compressed_size);uint16_t method=e.method;if(e.aes){if(!e.encrypted)throw std::runtime_error("WinZip AES entry lacks encryption flag");in=aes_decrypt(in,e,opt.password);method=e.aes_method;}else if(e.encrypted)in=pkware_decrypt(in,e,opt.password);std::vector<uint8_t>out;if(method==0){if(in.size()!=e.uncompressed_size)throw std::runtime_error("stored ZIP size mismatch");out=std::move(in);}else if(method==8)out=inflate_raw(in,e.uncompressed_size);else if(method==12)out=bzip2_decode(in,e.uncompressed_size);else if(method==14)out=zip_lzma_decode(in,e.uncompressed_size);else if(method==20||method==93)out=zstd_decode(in,e.uncompressed_size);else if(method==95)out=lzma_stream_decode(in,e.uncompressed_size,true);else if(method==1||method==6||method==9||method==96||method==97||method==98)throw std::runtime_error("legacy ZIP method fallback unavailable for this entry");else throw std::runtime_error("unsupported ZIP compression method: "+std::to_string(method));if(opt.verify_crc&&!(e.aes&&e.aes_version==2&&e.crc32==0))crc_check(out,e);return out;}
std::vector<uint8_t> read_zip_entry_range(const std::filesystem::path&p,const ZipEntry&e,uint64_t off,uint64_t len,ZipReadOptions opt){
 if(off>e.uncompressed_size||len>e.uncompressed_size-off)throw std::out_of_range("ZIP range outside entry");
 if(e.method==0&&!e.encrypted){std::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error("cannot open ZIP");auto po=payload_offset(f,e);if(opt.verify_crc)return stored_range_file(f,po.offset,e,off,len,true);if(len>SIZE_MAX)throw std::runtime_error("requested ZIP range too large");return read_exact(f,po.offset+off,(size_t)len);}
 uint16_t method=e.aes?e.aes_method:e.method;
 if(method==12 && !e.encrypted && !e.aes){std::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error("cannot open ZIP");auto po=payload_offset(f,e);return bzip2_range_file(f,po.offset,e.compressed_size,e,off,len,opt.verify_crc);}
 if((method==93||method==20) && !e.encrypted && !e.aes && !e.strong_encryption){
   std::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error("cannot open ZIP");
   auto po=payload_offset(f,e);auto frames=scan_zstd_frames_file(p,po.offset,e.compressed_size);
   return read_zstd_range_file(p,po.offset,frames,e.uncompressed_size,e.crc32,off,len,opt.verify_crc);
 }
 if((method==14||method==95) && !e.encrypted && !e.aes && !e.strong_encryption){
   std::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error("cannot open ZIP");
   auto po=payload_offset(f,e);
   return lzma_range_file(f,po.offset,e.compressed_size,e,off,len,method==95,opt.verify_crc);
 }
 if(method==8 && !e.strong_encryption){
   if(e.uncompressed_size>SIZE_MAX||e.compressed_size>SIZE_MAX)throw std::runtime_error("ZIP entry too large for address space");
   std::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error("cannot open ZIP");auto po=payload_offset(f,e);
   bool check=opt.verify_crc && !(e.aes&&e.aes_version==2&&e.crc32==0);
   if(!e.encrypted && !e.aes) return inflate_raw_range_file(f,po.offset,e.compressed_size,e,off,len,check);
   auto in=read_exact(f,po.offset,(size_t)e.compressed_size);
   if(e.aes) in=aes_decrypt(in,e,opt.password); else if(e.encrypted) in=pkware_decrypt(in,e,opt.password);
   return inflate_raw_range(in,e,off,len,check);
 }
 auto all=read_zip_entry(p,e,opt);return {all.begin()+off,all.begin()+off+len};
}
}
