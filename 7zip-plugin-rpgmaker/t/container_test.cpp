// Container-level checks: JSON view listing + edit-the-JSON round trip.
#include "RgssContainer.h"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
using namespace RpgMakerPlugin;
static std::vector<uint8_t> rd(const char* p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
static std::string narrow(const std::wstring& w){return std::string(w.begin(),w.end());}
int main(int argc,char**argv){
  auto in=rd(argv[1]);
  RgssContainer c; if(!c.ParseFromBytes(in.data(),in.size(),RgssVersion::Rgss3,0)) return 1;
  for(auto& it: c.BuildVirtualListing())
    std::printf("LIST %s size=%llu\n", narrow(it.displayPath).c_str(), (unsigned long long)it.size);
  // dump the JSON view of Actors for inspection
  for(auto& p: c.pairs()) if(p.canonicalPath=="Data/Actors.rvdata2"){
    std::string j(p.decryptedBytes.begin(),p.decryptedBytes.end());
    std::printf("---JSON---\n%s---END---\n", j.c_str());
    // edit the JSON: Ralph -> Rudolf
    size_t at=j.find("Ralph"); j.replace(at,5,"Rudolf");
    std::string err;
    bool ok=c.UpsertFromDecrypted("decrypted/Data/Actors.rvdata2.json",std::vector<uint8_t>(j.begin(),j.end()),0,&err);
    std::printf("EDIT ok=%d pairs=%zu\n",ok,c.pairs().size());
    break;
  }
  for(auto& p: c.pairs()) if(p.canonicalPath=="Data/Actors.rvdata2"){
    std::string raw(p.rawBytes.begin(),p.rawBytes.end());
    std::printf("RAW has Rudolf=%d Ralph=%d  decrypted name=%s\n", raw.find("Rudolf")!=std::string::npos, raw.find("Ralph")!=std::string::npos, p.decryptedName.c_str());
  }
  // bad JSON must be rejected and leave the archive untouched
  std::string bad="{ not json"; std::string err;
  bool ok=c.UpsertFromDecrypted("decrypted/Data/Actors.rvdata2.json",std::vector<uint8_t>(bad.begin(),bad.end()),0,&err);
  std::printf("BADJSON accepted=%d err=%s\n",ok,err.c_str());
  auto out=c.SerializeToBytes(RgssVersion::Rgss3);
  std::ofstream(argv[2],std::ios::binary).write((const char*)out.data(),out.size());
  return 0;}
