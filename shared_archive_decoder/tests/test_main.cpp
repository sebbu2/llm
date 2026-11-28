#include "arcidx/archive_fingerprint.hpp"
#include "arcidx/archive_reader.hpp"
#include <archive.h>
#include <archive_entry.h>
#include "arcidx/archive_reader.hpp"
#include <archive.h>
#include <archive_entry.h>
#include "arcidx/checkpoint_manager.hpp"
#include "arcidx/checkpoint_store.hpp"
#include "arcidx/seekable_decoder.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace arcidx;

struct FakePipeline final : DecoderPipeline {
 Bytes data; std::uint64_t pos{};
 explicit FakePipeline(Bytes d):data(std::move(d)){}
 Bytes decode(std::size_t n) override {auto e=std::min<std::uint64_t>(data.size(),pos+n);Bytes r(data.begin()+pos,data.begin()+e);pos=e;return r;}
 Bytes save_pipeline_state()const override {Bytes b(8);for(int i=0;i<8;++i)b[i]=(pos>>(i*8))&255;return b;}
 void load_pipeline_state(const Bytes& b)override{if(b.size()!=8)throw Error("bad fake state");pos=0;for(int i=0;i<8;++i)pos|=std::uint64_t(b[i])<<(i*8);}
 std::uint64_t output_position()const override{return pos;}
 bool finished()const override{return pos>=data.size();}
};
int main(){
 auto dir=std::filesystem::temp_directory_path()/"arcidx-tests";std::filesystem::create_directories(dir);
 auto archive=dir/"sample.bin";{std::ofstream o(archive,std::ios::binary);o<<"fingerprint payload";}
 auto fp=fingerprint_file(archive);
 Bytes data(10000);for(std::size_t i=0;i<data.size();++i)data[i]=(std::uint8_t)(i%251);
 FakePipeline p(data);CheckpointManager cm(1000);
 while(!p.finished()){p.decode(333);cm.maybe_capture("a","test","solid0",p);}
 assert(cm.nearest("a","test","solid0",5500).has_value());
 CheckpointStore store(dir/"index.arcidx");store.save(fp,cm.checkpoints());
 auto loaded=store.load_if_valid(fp);assert(loaded&&loaded->size()==cm.checkpoints().size());
 auto changed=fp;changed.sha256="invalid";assert(!store.load_if_valid(changed));
 CheckpointManager cm2(1000);cm2.replace(*loaded);
 FakePipeline reader(data);
 SeekableDecoder seek(cm2,"a","test","solid0",
   [&](const Bytes& s){reader.load_pipeline_state(s);},
   [&](std::size_t n){return reader.decode(n);},
   [&](){return reader.output_position();});
 auto got=seek.read_at(4321,512,Bytes(8,0));
 assert(got.size()==512);
 for(std::size_t i=0;i<got.size();++i)assert(got[i]==data[4321+i]);

 // Exercise libarchive-backed listing, extraction and range-read fallback.
 auto tarpath=dir/"reader-test.tar";
 struct archive* wa=archive_write_new(); assert(wa);
 assert(archive_write_set_format_pax_restricted(wa)==ARCHIVE_OK);
 assert(archive_write_open_filename(wa,tarpath.string().c_str())==ARCHIVE_OK);
 struct archive_entry* we=archive_entry_new(); assert(we);
 archive_entry_set_pathname(we,"payload.txt");
 archive_entry_set_filetype(we,AE_IFREG); archive_entry_set_perm(we,0644);
 archive_entry_set_size(we,11);
 assert(archive_write_header(wa,we)==ARCHIVE_OK);
 assert(archive_write_data(wa,"hello world",11)==11);
 archive_entry_free(we);
 assert(archive_write_close(wa)==ARCHIVE_OK); archive_write_free(wa);
 ArchiveReader ar(tarpath);
 auto listed=ar.list(); assert(listed.size()==1 && listed[0].pathname=="payload.txt");
 auto all=ar.read_entry(0); assert(std::string(all.begin(),all.end())=="hello world");
 auto range=ar.read_at(0,6,5);
 assert(std::string(range.data.begin(),range.data.end())=="world");
 std::cout<<"arcidx infrastructure tests passed\n";
}
