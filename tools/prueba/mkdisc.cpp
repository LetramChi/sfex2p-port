// synthetic disc with the real US files at their LBAs, XA with one tone per channel and one damaged sector
#include "sfex_folder.h"
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>
extern "C" void ecc_generate(uint8_t*); extern "C" int ecc_verify(const uint8_t*);
using namespace PS1; namespace cd=PS1::cd;
struct E{std::string n;uint32_t lba,size;bool xa;};
static void w32(std::vector<uint8_t>&v,size_t o,uint32_t x){for(int i=0;i<4;i++){v[o+i]=x>>(8*i);v[o+7-i]=x>>(8*i);}}
static void rec(std::vector<uint8_t>&d,std::string n,uint32_t lba,uint32_t size,bool dir){
  size_t len=33+n.size();len+=len&1; size_t at=d.size(); if(at%2048+len>2048){d.resize((at/2048+1)*2048);at=d.size();}
  d.resize(at+len);d[at]=len;std::vector<uint8_t>t(8);w32(t,0,lba);memcpy(&d[at+2],t.data(),8);w32(t,0,size);memcpy(&d[at+10],t.data(),8);
  d[at+25]=dir?2:0;d[at+32]=n.size();memcpy(&d[at+33],n.data(),n.size());}
int main(int c,char**a){ // base files.txt out
 std::ifstream l(a[2]);std::string line;std::getline(l,line);std::vector<E>v;std::set<std::string>dirs;
 while(std::getline(l,line)){std::stringstream s(line);std::string n,lb,sz,m;std::getline(s,n,'\t');std::getline(s,lb,'\t');std::getline(s,sz,'\t');std::getline(s,m,'\t');
  v.push_back({n,(uint32_t)atoll(lb.c_str()),(uint32_t)atoll(sz.c_str()),m=="xa"});auto p=n.find('/');if(p!=n.npos)dirs.insert(n.substr(0,p));}
 // directories at the end (no matter their real place): from 189954
 uint32_t total=190104,dl=189960;std::map<std::string,std::pair<uint32_t,std::vector<uint8_t>>>D;
 for(auto&d:dirs){std::vector<uint8_t>b;rec(b,std::string(1,0),dl,2048,1);rec(b,std::string(1,1),dl,2048,1);for(auto&e:v)if(e.n.rfind(d+"/",0)==0)rec(b,e.n.substr(d.size()+1)+";1",e.lba,e.size,0);
  uint32_t n=(b.size()+2047)/2048;b.resize(n*2048);D[d]={dl,b};dl+=n;}
 std::vector<uint8_t>root;rec(root,std::string(1,0),dl,2048,1);rec(root,std::string(1,1),dl,2048,1);for(auto&d:dirs)rec(root,d,D[d].first,D[d].second.size(),1);for(auto&e:v)if(e.n.find('/')==e.n.npos)rec(root,e.n+";1",e.lba,e.size,0);
 root.resize(2048*((root.size()+2047)/2048));uint32_t rl=dl;dl+=root.size()/2048;
 uint32_t pl=dl++;std::vector<uint8_t>pt;auto pr=[&](std::string n,uint32_t l){size_t at=pt.size();pt.resize(at+8+n.size()+(n.size()&1));pt[at]=n.size();for(int i=0;i<4;i++)pt[at+2+i]=l>>(8*i);pt[at+6]=1;memcpy(&pt[at+8],n.data(),n.size());};pr(std::string(1,0),rl);for(auto&d:dirs)pr(d,D[d].first);uint32_t ptn=pt.size();pt.resize(2048);
 std::vector<uint8_t>pvd(2048);w32(pvd,132,ptn);for(int i=0;i<4;i++)pvd[140+i]=pvd[144+i]=pl>>(8*i);w32(pvd,80,total);pvd[128]=0;pvd[129]=8;pvd[130]=8;pvd[120]=1;pvd[123]=1;pvd[124]=1;pvd[127]=1;pvd[0]=1;memcpy(&pvd[1],"CD001",5);pvd[6]=1;memcpy(&pvd[40],"SFEX2PLUS   ",12);{std::vector<uint8_t>r;rec(r,std::string(1,0),rl,root.size(),1);memcpy(&pvd[156],r.data(),34);}
 std::ofstream o(a[3],std::ios::binary);uint8_t s[2352];size_t k=0;std::ifstream f;const E*cur=0;uint32_t eccbad=0;
 for(uint32_t i=0;i<total;i++){memset(s,0,2352);
  while(k<v.size()&&i>=v[k].lba+(v[k].size+2047)/2048)k++;
  uint32_t sub=0x000800;bool f2=false;
  auto blk=[&](uint32_t b,const std::vector<uint8_t>&d){if(i>=b&&i<b+d.size()/2048)memcpy(s+24,&d[(i-b)*2048],2048);};
  if(i==16)memcpy(s+24,pvd.data(),2048);blk(rl,root);blk(pl,pt);for(auto&d:D)blk(d.second.first,d.second.second);
  if(k<v.size()&&i>=v[k].lba){const E&e=v[k];uint32_t n=i-e.lba,ns=(e.size+2047)/2048;
   if(e.xa){f2=true;srand(i);s[16]=s[20]=1;s[17]=s[21]=i%8;s[18]=s[22]=0x64;s[19]=s[23]=1;{double f=200+60*(i%8);uint32_t base=(n/8)*2016;for(int g=0;g<18;g++)for(int u=0;u<8;u++){s[24+g*128+4+u]=0;for(int m=0;m<28;m++){double t=(base+(g*4+u/2)*28+m)/37800.0;int v=(int)lround(5*sin(6.283185307*f*t))&15;s[24+g*128+16+u/2+m*4]|=v<<(u&1?4:0);}}}cd::header(i,s);uint32_t x=cd::edc(s+16,2332);memcpy(s+2348,&x,4);}
   else{if(cur!=&e){f.close();f.clear();f.open(std::string(a[1])+"/"+e.n,std::ios::binary);cur=&e;}f.read((char*)s+24,2048);if(n+1==ns)sub=0x008900;}}
  if(i>=total-120){f2=true;cd::header(i,s);s[18]=s[22]=0x20;}
  if(!f2){cd::finish_form1(i,sub,s);if(i%977==0){uint8_t t[2352];memcpy(t,s,2352);memset(t+12,0,4);memset(t+2076,0,276);ecc_generate(t);if(memcmp(t+2076,s+2076,276))eccbad++;}}
  if(i==700||i==12860)s[2100]^=0x55; // odd ecc inside two files
  o.write((char*)s,2352);}
 printf("ecc different from libchdr: %u\n",eccbad);}
