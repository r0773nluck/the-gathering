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
 a.labels("Alice");b.labels("Bob");c.labels("Cat");
 CHECK(a.host(3,0x8428,40,true,77,now));
 auto announcement=a.coordinator.announce(a.state,now);
 CHECK(b.join(announcement,now)&&c.join(announcement,now));pump(2000);
 CHECK(b.claim(1,now)&&c.claim(2,now));pump(6000);
 CHECK(!b.adjustSeat(2,-1,now)); // not before the start
 CHECK(a.start(now));pump(8000);
 CHECK(b.state.started&&c.state.started&&b.state.lifeReady[2]);
 // A seated non-coordinator edits another player's seat, like a Soul Dial.
 CHECK(b.adjustSeat(2,-4,now));pump(3000);
 CHECK(a.state.life[2]==36&&c.state.life[2]==36&&b.state.life[2]==36);
 // The coordinator edits any seat too.
 CHECK(a.adjustSeat(1,5,now));pump(3000);
 CHECK(b.state.life[1]==45&&c.state.life[1]==45);
 CHECK(!b.adjustSeat(3,1,now)&&!b.adjustSeat(9,1,now));
 return 0;
}
