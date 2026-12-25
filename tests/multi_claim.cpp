// SPDX-License-Identifier: MIT
#include "OpenLifeCounterMultiplayer.h"
#define CHECK(x) do{if(!(x))return __LINE__;}while(0)
using namespace OpenLifeCounter;
struct Frame {uint8_t b[52];unsigned n,from;};
Frame frames[512];unsigned head=0,tail=0,count=0;bool enabled[4]={true,true,true,true};
bool tx(const uint8_t* b,size_t n,void* tag){
  unsigned from=unsigned(reinterpret_cast<uintptr_t>(tag));
  if(count==512)return false;auto& f=frames[head];f.n=n;f.from=from;
  for(unsigned i=0;i<n;++i)f.b[i]=b[i];head=(head+1)%512;++count;return true;
}
Session a(101,tx,reinterpret_cast<void*>(0)),b(102,tx,reinterpret_cast<void*>(1)),c(103,tx,reinterpret_cast<void*>(2)),d(104,tx,reinterpret_cast<void*>(3));
Session* nodes[]={&a,&b,&c,&d};uint32_t now=100;
void pump(unsigned duration){for(unsigned i=0;i<duration;i+=20){now+=20;
 for(unsigned s=0;s<4;++s)if(enabled[s])nodes[s]->tick(now);
 unsigned budget=512;while(count&&budget--){Frame f=frames[tail];tail=(tail+1)%512;--count;
  for(unsigned s=0;s<4;++s)if(s!=f.from&&enabled[s])nodes[s]->receive(f.b,f.n,now,true);}
}}
extern "C" int run(){
 enabled[2]=enabled[3]=false;
 a.labels("Alice");b.labels("Dial");
 CHECK(a.host(4,0x5a1f,40,true,77,now));
 auto announcement=a.coordinator.announce(a.state,now);
 CHECK(b.join(announcement,now));pump(2000);
 CHECK(b.claim(3,now));pump(4000);CHECK(a.state.owner[3]==102);
 // A Soul Dial (native caps) quick-adds a local player: it claims another
 // seat and keeps its own (simulated with the raw frames the Dial sends).
 {Packet caps=b.state.base(24,1);caps.sequence=b.state.stamp;caps.body[3]=10;caps.body[4]=1;caps.body[5]=0xbf;caps.body[6]=0x01;
  uint8_t cb[28];SoulDialProtocol::encode(caps,cb);CHECK(a.receive(cb,28,now));}
 Packet claim=b.state.base(12,1);claim.body[0]=2;uint8_t bytes[28];SoulDialProtocol::encode(claim,bytes);
 CHECK(a.receive(bytes,28,now));pump(3000);
 CHECK(a.state.owner[3]==102&&a.state.owner[2]==102&&b.state.owner[2]==102&&b.state.owner[3]==102);
 CHECK(a.start(now));pump(8000);
 // Edits for both of the device's seats are accepted.
 CHECK(b.adjustSeat(2,-2,now));pump(3000);CHECK(a.state.life[2]==38);
 return 0;
}
