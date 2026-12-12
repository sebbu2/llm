#include "arcidx/index.hpp"
#include "arcidx/zstd_frames.hpp"
#include "arcidx/zip_directory.hpp"
#include "arcidx/zip_entry.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
#include <zstd.h>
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
