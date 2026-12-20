#include "arcidx/index.hpp"
#include "arcidx/zstd_frames.hpp"
#include "arcidx/zip_directory.hpp"
#include "arcidx/zip_entry.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
#include <zstd.h>
#include <bzlib.h>
#include <lzma.h>
#include <zlib.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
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
 assert(zd.entries[0].central_directory_index==0);
 std::filesystem::remove(zp);
 // Central-directory ordinals distinguish duplicate pathnames for the
 // libarchive legacy-method fallback.
 auto dup=std::filesystem::temp_directory_path()/"arcidx-duplicate-names.zip";
 {std::ofstream q(dup,std::ios::binary);uint32_t local0=0;
  for(int i=0;i<2;i++){w32(q,0x04034b50);w16(q,20);w16(q,0);w16(q,0);w16(q,0);w16(q,0);w32(q,0);w32(q,0);w32(q,0);w16(q,1);w16(q,0);q.put('x');}
  uint32_t cdpos=(uint32_t)q.tellp();
  for(int i=0;i<2;i++){w32(q,0x02014b50);w16(q,20);w16(q,20);w16(q,0);w16(q,0);w16(q,0);w16(q,0);w32(q,0);w32(q,0);w32(q,0);w16(q,1);w16(q,0);w16(q,0);w16(q,0);w16(q,0);w32(q,0);w32(q,local0);q.put('x');local0+=31;}
  uint32_t cdsize=2*(46+1);w32(q,0x06054b50);w16(q,0);w16(q,0);w16(q,2);w16(q,2);w32(q,cdsize);w32(q,cdpos);w16(q,0);}
 auto dupd=read_zip_directory(dup);assert(dupd.entries.size()==2);assert(dupd.entries[0].name==dupd.entries[1].name);assert(dupd.entries[0].central_directory_index==0&&dupd.entries[1].central_directory_index==1);std::filesystem::remove(dup);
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
 auto tail=read_zip_entry_range(dp,de,plain.size()-7,7);assert(std::string(tail.begin(),tail.end())==plain.substr(plain.size()-7));
 auto empty_range=read_zip_entry_range(dp,de,plain.size(),0);assert(empty_range.empty());
 ZipEntry bad_crc_entry=de;bad_crc_entry.crc32^=1;bool range_crc_rejected=false;try{(void)read_zip_entry_range(dp,bad_crc_entry,4,12);}catch(const std::exception&){range_crc_rejected=true;}assert(range_crc_rejected);
 // Stored partial reads now validate CRC across the complete entry while
 // retaining only the requested range.
 auto storedp=std::filesystem::temp_directory_path()/"arcidx-stored-range.zip";
 std::string stored_text="stored data whose CRC must be checked even for a slice";
 uLong stored_crc=crc32(0L,Z_NULL,0);stored_crc=crc32(stored_crc,(const Bytef*)stored_text.data(),stored_text.size());
 {std::ofstream q(storedp,std::ios::binary);w32(q,0x04034b50);w16(q,20);w16(q,0);w16(q,0);w16(q,0);w16(q,0);w32(q,(uint32_t)stored_crc);w32(q,stored_text.size());w32(q,stored_text.size());w16(q,1);w16(q,0);q.put('s');q.write(stored_text.data(),stored_text.size());}
 ZipEntry se;se.name="s";se.method=0;se.crc32=(uint32_t)stored_crc;se.compressed_size=stored_text.size();se.uncompressed_size=stored_text.size();
 auto stored_slice=read_zip_entry_range(storedp,se,7,9);assert(std::string(stored_slice.begin(),stored_slice.end())==stored_text.substr(7,9));
 ZipEntry bad_stored=se;bad_stored.crc32^=1;bool stored_crc_rejected=false;try{(void)read_zip_entry_range(storedp,bad_stored,7,9);}catch(const std::exception&){stored_crc_rejected=true;}assert(stored_crc_rejected);std::filesystem::remove(storedp);

 std::filesystem::remove(dp);
 // Additional ZIP methods: BZIP2 (12), ZIP-LZMA (14), Zstandard (93), and XZ (95).
 auto make_local_entry=[&](const std::string& tag,uint16_t method,const std::vector<uint8_t>& payload,const std::string& raw){auto path=std::filesystem::temp_directory_path()/("arcidx-"+tag+".zip");uLong c=crc32(0L,Z_NULL,0);c=crc32(c,(const Bytef*)raw.data(),raw.size());{std::ofstream q(path,std::ios::binary);w32(q,0x04034b50);w16(q,20);w16(q,0);w16(q,method);w16(q,0);w16(q,0);w32(q,(uint32_t)c);w32(q,payload.size());w32(q,raw.size());w16(q,1);w16(q,0);q.put('m');q.write((const char*)payload.data(),payload.size());}ZipEntry e;e.name="m";e.method=method;e.crc32=(uint32_t)c;e.compressed_size=payload.size();e.uncompressed_size=raw.size();auto got=read_zip_entry(path,e);assert(std::string(got.begin(),got.end())==raw);if(method==12||method==14||method==93||method==95){auto slice=read_zip_entry_range(path,e,3,11);assert(std::string(slice.begin(),slice.end())==raw.substr(3,11));auto tail=read_zip_entry_range(path,e,raw.size()-5,5);assert(std::string(tail.begin(),tail.end())==raw.substr(raw.size()-5));ZipEntry bad=e;bad.crc32^=1;bool crc_rejected=false;try{(void)read_zip_entry_range(path,bad,3,11);}catch(const std::exception&){crc_rejected=true;}assert(crc_rejected);}std::filesystem::remove(path);};
 std::string method_plain="Additional ZIP compression method fixture data, repeated repeated repeated.";
 {unsigned n=method_plain.size()*2+600;std::vector<char> b(n);unsigned outn=n;int rc=BZ2_bzBuffToBuffCompress(b.data(),&outn,(char*)method_plain.data(),method_plain.size(),9,0,30);assert(rc==BZ_OK);b.resize(outn);make_local_entry("bzip2",12,{b.begin(),b.end()},method_plain);}
 {std::vector<uint8_t>b(ZSTD_compressBound(method_plain.size()));size_t n=ZSTD_compress(b.data(),b.size(),method_plain.data(),method_plain.size(),3);assert(!ZSTD_isError(n));b.resize(n);make_local_entry("zstd",93,b,method_plain);}
 {std::vector<uint8_t>b(ZSTD_compressBound(method_plain.size()));size_t n=ZSTD_compress(b.data(),b.size(),method_plain.data(),method_plain.size(),3);assert(!ZSTD_isError(n));b.resize(n);make_local_entry("zstd-method20",20,b,method_plain);}
 // Unknown-content-size Zstandard frames and concatenated frames are scanned
 // incrementally; range extraction can cross a frame boundary without buffering
 // the complete compressed member or requiring frame content-size metadata.
 {ZSTD_CCtx* cctx=ZSTD_createCCtx();assert(cctx);assert(!ZSTD_isError(ZSTD_CCtx_setParameter(cctx,ZSTD_c_compressionLevel,3)));assert(!ZSTD_isError(ZSTD_CCtx_setParameter(cctx,ZSTD_c_contentSizeFlag,0)));std::vector<uint8_t> first(ZSTD_compressBound(method_plain.size()));size_t n1=ZSTD_compress2(cctx,first.data(),first.size(),method_plain.data(),method_plain.size());assert(!ZSTD_isError(n1));first.resize(n1);std::vector<uint8_t> second(ZSTD_compressBound(method_plain.size()));size_t n2=ZSTD_compress2(cctx,second.data(),second.size(),method_plain.data(),method_plain.size());assert(!ZSTD_isError(n2));second.resize(n2);ZSTD_freeCCtx(cctx);std::vector<uint8_t> joined=first;joined.insert(joined.end(),second.begin(),second.end());auto multi=std::filesystem::temp_directory_path()/"arcidx-zstd-multiframe.zip";std::string both=method_plain+method_plain;uLong mc=crc32(0L,Z_NULL,0);mc=crc32(mc,(const Bytef*)both.data(),both.size());{std::ofstream q(multi,std::ios::binary);w32(q,0x04034b50);w16(q,20);w16(q,0);w16(q,93);w16(q,0);w16(q,0);w32(q,(uint32_t)mc);w32(q,joined.size());w32(q,both.size());w16(q,1);w16(q,0);q.put('m');q.write((const char*)joined.data(),joined.size());}ZipEntry me;me.name="m";me.method=93;me.crc32=(uint32_t)mc;me.compressed_size=joined.size();me.uncompressed_size=both.size();auto cross=read_zip_entry_range(multi,me,method_plain.size()-4,8);assert(std::string(cross.begin(),cross.end())==both.substr(method_plain.size()-4,8));ZipEntry wrong=me;wrong.crc32^=1;bool rejected=false;try{(void)read_zip_entry_range(multi,wrong,method_plain.size()-4,8);}catch(const std::exception&){rejected=true;}assert(rejected);std::filesystem::remove(multi);}
 {std::vector<uint8_t>b(lzma_stream_buffer_bound(method_plain.size()));size_t pos=0;assert(lzma_easy_buffer_encode(6,LZMA_CHECK_CRC64,nullptr,(const uint8_t*)method_plain.data(),method_plain.size(),b.data(),&pos,b.size())==LZMA_OK);b.resize(pos);make_local_entry("xz",95,b,method_plain);}
 {lzma_options_lzma opt;assert(lzma_lzma_preset(&opt,6)==false);lzma_filter filters[2]={{LZMA_FILTER_LZMA1,&opt},{LZMA_VLI_UNKNOWN,nullptr}};uint8_t props[5];assert(lzma_properties_encode(&filters[0],props)==LZMA_OK);std::vector<uint8_t>b(method_plain.size()*2+1024);size_t pos=0;assert(lzma_raw_buffer_encode(filters,nullptr,(const uint8_t*)method_plain.data(),method_plain.size(),b.data(),&pos,b.size())==LZMA_OK);b.resize(pos);std::vector<uint8_t> framed={0,0,5,0};framed.insert(framed.end(),props,props+5);framed.insert(framed.end(),b.begin(),b.end());make_local_entry("zip-lzma",14,framed,method_plain);}
 // Traditional PKWARE encryption fixture (header check byte + encrypted stored bytes).
 auto ep=std::filesystem::temp_directory_path()/"arcidx-pkware.zip";
 std::string secret="encrypted stored payload", password="s3cret";
 auto crc_of=[](const std::string& s){uLong c=crc32(0L,Z_NULL,0);return (uint32_t)crc32(c,(const Bytef*)s.data(),s.size());};
 struct Keys{uint32_t a=0x12345678,b=0x23456789,c=0x34567890;void upd(uint8_t p){auto cr=[](uint32_t x){for(int i=0;i<8;i++)x=(x&1)?(x>>1)^0xedb88320u:x>>1;return x;};a=cr(a^p);b=(b+(a&255))*134775813u+1;c=cr(c^(uint8_t)(b>>24));}uint8_t enc(uint8_t p){uint32_t t=c|2;uint8_t x=p^(uint8_t)((t*(t^1))>>8);upd(p);return x;}};
 uint32_t ec=crc_of(secret);uint16_t dost=0x4a21;Keys keys;for(uint8_t ch:password)keys.upd(ch);std::vector<uint8_t> enc;for(int i=0;i<11;i++){uint8_t r=(uint8_t)(i*19+7);enc.push_back(keys.enc(r));}enc.push_back(keys.enc((uint8_t)(ec>>24)));for(uint8_t ch:secret)enc.push_back(keys.enc(ch));
 {std::ofstream q(ep,std::ios::binary);uint32_t lsize=30+1+enc.size();w32(q,0x04034b50);w16(q,20);w16(q,1);w16(q,0);w16(q,dost);w16(q,0);w32(q,ec);w32(q,enc.size());w32(q,secret.size());w16(q,1);w16(q,0);q.put('e');q.write((char*)enc.data(),enc.size());uint32_t cdpos=lsize;w32(q,0x02014b50);w16(q,20);w16(q,20);w16(q,1);w16(q,0);w16(q,dost);w16(q,0);w32(q,ec);w32(q,enc.size());w32(q,secret.size());w16(q,1);w16(q,0);w16(q,0);w16(q,0);w16(q,0);w32(q,0);w32(q,0);q.put('e');uint32_t cdsize=47;w32(q,0x06054b50);w16(q,0);w16(q,0);w16(q,1);w16(q,1);w32(q,cdsize);w32(q,cdpos);w16(q,0);}
 auto ed=read_zip_directory(ep);assert(ed.entries.size()==1&&ed.entries[0].encrypted);auto clear=read_zip_entry(ep,ed.entries[0],ZipReadOptions{true,password});assert(std::string(clear.begin(),clear.end())==secret);bool badpw=false;try{(void)read_zip_entry(ep,ed.entries[0],ZipReadOptions{true,"wrong"});}catch(const std::exception&){badpw=true;}assert(badpw);std::filesystem::remove(ep);
 // WinZip AES-128 AE-2 fixture, including PBKDF2 verifier and 10-byte HMAC.
 auto ap=std::filesystem::temp_directory_path()/"arcidx-winzip-aes.zip";std::string aesplain="WinZip AES authenticated payload", aespass="aes-password";uint8_t salt[8]={1,2,3,4,5,6,7,8};std::vector<uint8_t> derived(34);assert(PKCS5_PBKDF2_HMAC_SHA1(aespass.data(),aespass.size(),salt,8,1000,34,derived.data())==1);
 std::vector<uint8_t> aes_cipher(aesplain.size());EVP_CIPHER_CTX* ac=EVP_CIPHER_CTX_new();assert(EVP_EncryptInit_ex(ac,EVP_aes_128_ecb(),nullptr,derived.data(),nullptr)==1);EVP_CIPHER_CTX_set_padding(ac,0);for(size_t off=0,ctr=1;off<aesplain.size();off+=16,ctr++){uint8_t counter[16]{};for(int j=0;j<4;j++)counter[j]=(uint8_t)(ctr>>(8*j));uint8_t stream[32];int n=0;assert(EVP_EncryptUpdate(ac,stream,&n,counter,16)==1&&n==16);for(size_t j=0;j<std::min<size_t>(16,aesplain.size()-off);j++)aes_cipher[off+j]=(uint8_t)aesplain[off+j]^stream[j];}EVP_CIPHER_CTX_free(ac);uint8_t tag[EVP_MAX_MD_SIZE];unsigned int taglen=0;assert(HMAC(EVP_sha1(),derived.data()+16,16,aes_cipher.data(),aes_cipher.size(),tag,&taglen));std::vector<uint8_t> aes_payload(salt,salt+8);aes_payload.push_back(derived[32]);aes_payload.push_back(derived[33]);aes_payload.insert(aes_payload.end(),aes_cipher.begin(),aes_cipher.end());aes_payload.insert(aes_payload.end(),tag,tag+10);
 auto write_aes_extra=[&](std::ofstream&f){w16(f,0x9901);w16(f,7);w16(f,2);f.put('A');f.put('E');f.put(1);w16(f,0);};
 {std::ofstream q(ap,std::ios::binary);uint32_t localoff=0;w32(q,0x04034b50);w16(q,51);w16(q,1);w16(q,99);w16(q,0);w16(q,0);w32(q,0);w32(q,aes_payload.size());w32(q,aesplain.size());w16(q,1);w16(q,11);q.put('a');write_aes_extra(q);q.write((char*)aes_payload.data(),aes_payload.size());uint32_t cdpos=(uint32_t)q.tellp();w32(q,0x02014b50);w16(q,51);w16(q,51);w16(q,1);w16(q,99);w16(q,0);w16(q,0);w32(q,0);w32(q,aes_payload.size());w32(q,aesplain.size());w16(q,1);w16(q,11);w16(q,0);w16(q,0);w16(q,0);w32(q,0);w32(q,localoff);q.put('a');write_aes_extra(q);uint32_t cdsize=46+1+11;w32(q,0x06054b50);w16(q,0);w16(q,0);w16(q,1);w16(q,1);w32(q,cdsize);w32(q,cdpos);w16(q,0);}
 auto ad=read_zip_directory(ap);assert(ad.entries.size()==1&&ad.entries[0].aes&&ad.entries[0].aes_strength==1&&ad.entries[0].aes_method==0);auto adec=read_zip_entry(ap,ad.entries[0],ZipReadOptions{true,aespass});assert(std::string(adec.begin(),adec.end())==aesplain);bool aesbad=false;try{(void)read_zip_entry(ap,ad.entries[0],ZipReadOptions{true,"bad"});}catch(const std::exception&){aesbad=true;}assert(aesbad);std::filesystem::remove(ap);
 // Legacy ZIP methods are delegated to libarchive. These deliberately invalid
 // payloads exercise the fallback/error path; they are not positive codec fixtures.
 auto write_legacy_fixture=[&](const std::filesystem::path& path,uint16_t method,const std::string& name){
   const std::string bad="bad!";std::ofstream q(path,std::ios::binary);uint32_t local=30+(uint32_t)name.size()+bad.size();
   w32(q,0x04034b50);w16(q,20);w16(q,0);w16(q,method);w16(q,0);w16(q,0);w32(q,0);w32(q,bad.size());w32(q,4);w16(q,name.size());w16(q,0);q.write(name.data(),name.size());q.write(bad.data(),bad.size());
   uint32_t cdpos=local;w32(q,0x02014b50);w16(q,20);w16(q,20);w16(q,0);w16(q,method);w16(q,0);w16(q,0);w32(q,0);w32(q,bad.size());w32(q,4);w16(q,name.size());w16(q,0);w16(q,0);w16(q,0);w16(q,0);w32(q,0);w32(q,0);q.write(name.data(),name.size());
   uint32_t cdsize=46+(uint32_t)name.size();w32(q,0x06054b50);w16(q,0);w16(q,0);w16(q,1);w16(q,1);w32(q,cdsize);w32(q,cdpos);w16(q,0);
 };
 for(uint16_t method : {uint16_t(1),uint16_t(6),uint16_t(9),uint16_t(96),uint16_t(97),uint16_t(98)}){
   auto legacy=std::filesystem::temp_directory_path()/("arcidx-legacy-"+std::to_string(method)+".zip");write_legacy_fixture(legacy,method,"legacy");
   auto parsed=read_zip_directory(legacy);assert(parsed.entries.size()==1&&parsed.entries[0].method==method);
   bool rejected=false;try{(void)read_zip_entry(legacy,parsed.entries[0]);}catch(const std::exception&){rejected=true;}assert(rejected);std::filesystem::remove(legacy);
 }
 // PKWARE Strong Encryption metadata is parsed and classified explicitly.
 // Decryption is deliberately rejected rather than guessing the undocumented DeriveKey().
 auto sp=std::filesystem::temp_directory_path()/"arcidx-pkware-strong-metadata.zip";
 {std::ofstream q(sp,std::ios::binary);uint32_t cdpos=31;w32(q,0x04034b50);w16(q,51);w16(q,0x41);w16(q,0);w16(q,0);w16(q,0);w32(q,0);w32(q,0);w32(q,0);w16(q,1);w16(q,0);q.put('s');w32(q,0x02014b50);w16(q,51);w16(q,51);w16(q,0x41);w16(q,0);w16(q,0);w16(q,0);w32(q,0);w32(q,0);w32(q,0);w16(q,1);w16(q,12);w16(q,0);w16(q,0);w16(q,0);w32(q,0);w32(q,0);q.put('s');w16(q,0x0017);w16(q,8);w16(q,2);w16(q,0x6610);w16(q,256);w16(q,1);uint32_t cdsize=46+1+12;w32(q,0x06054b50);w16(q,0);w16(q,0);w16(q,1);w16(q,1);w32(q,cdsize);w32(q,cdpos);w16(q,0);}
 auto sd=read_zip_directory(sp);assert(sd.entries.size()==1&&sd.entries[0].strong_encryption&&sd.entries[0].strong_algorithm==0x6610&&sd.entries[0].strong_bit_length==256&&sd.entries[0].strong_flags==1);bool strong_refused=false;try{(void)read_zip_entry(sp,sd.entries[0],ZipReadOptions{true,"password"});}catch(const std::exception&ex){strong_refused=std::string(ex.what()).find("DeriveKey")!=std::string::npos;}assert(strong_refused);std::filesystem::remove(sp);
 auto p=std::filesystem::temp_directory_path()/"arcidx-test.zst";
 std::string a="first frame payload",b="second frame payload";
 std::ofstream o(p,std::ios::binary);std::vector<char>c(ZSTD_compressBound(a.size()));auto n=ZSTD_compress(c.data(),c.size(),a.data(),a.size(),1);o.write(c.data(),n);c.resize(ZSTD_compressBound(b.size()));n=ZSTD_compress(c.data(),c.size(),b.data(),b.size(),1);o.write(c.data(),n);o.close();
 auto f=scan_zstd_frames(p);assert(f.size()==2);auto r=read_zstd_range(p,f,a.size()+2,5);assert(std::string(r.begin(),r.end())=="cond ");
 auto fp=fingerprint(p);Index ix;ix.fingerprint=fp;ix.points.push_back({0,0,{1,2,3}});auto ip=p.string()+".idx";save(ip,ix);auto loaded=load(ip,fp);assert(loaded.points.size()==1&&loaded.points[0].state.size()==3);
 std::filesystem::remove(p);std::filesystem::remove(ip);std::cout<<"ok\n";
}
