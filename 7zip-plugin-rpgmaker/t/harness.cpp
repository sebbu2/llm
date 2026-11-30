#include "RgssContainer.h"
#include "Guid.h"
#include <cstdio>
#include <fstream>
#include <iterator>
using namespace RpgMakerPlugin;
extern "C" HRESULT GetNumberOfFormats(UInt32*);
extern "C" HRESULT GetHandlerProperty2(UInt32, PROPID, PROPVARIANT*);
static std::vector<uint8_t> rd(const char* p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char**argv){
  if(argc>1 && std::string(argv[1])=="formats"){
    UInt32 n=0; GetNumberOfFormats(&n); printf("formats=%u\n",n);
    for(UInt32 i=0;i<n;i++){ PROPVARIANT v{}; GetHandlerProperty2(i,kHandlerPropName,&v);
      std::wstring w(v.bstrVal); std::string s(w.begin(),w.end());
      PROPVARIANT e{}; GetHandlerProperty2(i,kHandlerPropExtension,&e); std::wstring we(e.bstrVal);
      PROPVARIANT g{}; GetHandlerProperty2(i,kHandlerPropSignature,&g); const unsigned char*sg=(const unsigned char*)g.bstrVal;
      if(sg) printf("  %s ext=%s sig=%c%c%c%c%c%c %02x %02x\n",s.c_str(),std::string(we.begin(),we.end()).c_str(),sg[0],sg[1],sg[2],sg[3],sg[4],sg[5],sg[6],sg[7]);
      else printf("  %s ext=%s (no signature)\n",s.c_str(),std::string(we.begin(),we.end()).c_str());}
    return 0;}
  auto in=rd(argv[1]); RgssVersion v=(RgssVersion)atoi(argv[2]);
  RgssContainer c; bool ok=c.ParseFromBytes(in.data(),in.size(),v,0);
  printf("parse=%d ver=%d entries=%zu\n",ok,(int)c.version(),c.pairs().size());
  for(auto&p:c.pairs()){uint32_t h=2166136261u;for(auto b:p.rawBytes){h^=b;h*=16777619u;}printf("  %s size=%zu fnv=%08x\n",p.rawPath.c_str(),p.rawBytes.size(),h);}
  auto out=c.SerializeToBytes(c.version());
  std::ofstream(argv[3],std::ios::binary).write((const char*)out.data(),out.size());
  return ok?0:1;}
