// Container-level checks (JSON sibling listing, edit round-trips, errors, deletions, Scripts).
#include "RgssContainer.h"
#include "MarshalJson.h"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
using namespace RpgMakerPlugin;
static std::vector<uint8_t> rd(const char* p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
static std::string narrow(const std::wstring& w){return std::string(w.begin(),w.end());}
static const DualArchivePair* find(const RgssContainer& c, const char* raw){ for(auto& p: c.pairs()) if(p.rawPath==raw) return &p; return nullptr; }
int main(int argc,char**argv){
  auto in=rd(argv[1]);
  RgssContainer c; if(!c.ParseFromBytes(in.data(),in.size(),RgssVersion::Rgss3,0)) return 1;
  for(auto& it: c.BuildVirtualListing())
    std::printf("LIST %s size=%llu\n", narrow(it.displayPath).c_str(), (unsigned long long)it.size);

  // ---- Actors: edit the JSON sibling ----
  auto* a=find(c,"Data/Actors.rvdata2");
  std::string j(a->altBytes.begin(),a->altBytes.end());
  std::printf("---JSON---\n%s---END---\n", j.c_str());
  j.replace(j.find("Ralph"),5,"Rudolf");
  std::string err;
  bool ok=c.UpsertFromDecrypted("Data/Actors.json",std::vector<uint8_t>(j.begin(),j.end()),0,&err);
  a=find(c,"Data/Actors.rvdata2");
  std::string raw(a->rawBytes.begin(),a->rawBytes.end());
  std::string alt(a->altBytes.begin(),a->altBytes.end());
  std::printf("EDIT ok=%d pairs=%zu rawHasRudolf=%d rawHasRalph=%d altHasRudolf=%d\n",ok,c.pairs().size(),raw.find("Rudolf")!=std::string::npos,raw.find("Ralph")!=std::string::npos,alt.find("Rudolf")!=std::string::npos);

  // ---- invalid JSON must fail and leave the archive untouched ----
  std::string bad="{ not json";
  auto before=a->rawBytes;
  ok=c.UpsertFromDecrypted("Data/Actors.json",std::vector<uint8_t>(bad.begin(),bad.end()),0,&err);
  std::printf("BADJSON accepted=%d unchanged=%d err=%s\n",ok,find(c,"Data/Actors.rvdata2")->rawBytes==before,err.c_str());

  // ---- a plain .json file (not ours) is just a file, not Marshal data ----
  std::string pj="{\"name\": \"x\"}";
  ok=c.UpsertFromDecrypted("Data/package.json",std::vector<uint8_t>(pj.begin(),pj.end()),0,&err);
  std::printf("PLAINJSON ok=%d asPlain=%d noMarshalTwin=%d\n",ok,find(c,"Data/package.json")!=nullptr,find(c,"Data/package.rvdata2")==nullptr);

  // ---- Scripts: readable code, edit and write back ----
  auto* s=find(c,"Data/Scripts.rvdata2");
  if(s){
    std::string sj(s->altBytes.begin(),s->altBytes.end());
    std::printf("SCRIPTS json has code text=%d zlibKey=%d\n",sj.find("puts 'hi'")!=std::string::npos,sj.find("$zlib")!=std::string::npos);
    sj.replace(sj.find("puts 'hi'"),9,"puts 'bye'");
    ok=c.UpsertFromDecrypted("Data/Scripts.json",std::vector<uint8_t>(sj.begin(),sj.end()),0,&err);
    std::string again; MarshalJson::MarshalToJson(find(c,"Data/Scripts.rvdata2")->rawBytes,again);
    std::printf("SCRIPTS edit ok=%d nowBye=%d noHi=%d\n",ok,again.find("puts 'bye'")!=std::string::npos,again.find("puts 'hi'")==std::string::npos);
  }

  // ---- deletion: keep only Actors ----
  std::set<std::string> keep{c.OwningRawPath("Data/Actors.json")};
  std::printf("OWNING %s\n",c.OwningRawPath("Data/Actors.json").c_str());
  c.RetainOnly(keep);
  std::printf("RETAIN pairs=%zu\n",c.pairs().size());
  auto out=c.SerializeToBytes(RgssVersion::Rgss3);
  std::ofstream(argv[2],std::ios::binary).write((const char*)out.data(),out.size());
  return 0;}
