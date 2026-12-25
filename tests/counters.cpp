// SPDX-License-Identifier: MIT
#include "OpenLifeCounterMultiplayer.h"
static bool same(const char* x,const char* y){while(*x&&*x==*y){++x;++y;}return *x==*y;}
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
 a.labels("Alice","Mono White Lifegain");b.labels("Bob","Five Color Dragons Ramp");c.labels("Cat");
 CHECK(a.host(3,0x8428,40,true,77,now));
 auto announcement=a.coordinator.announce(a.state,now);
 CHECK(b.join(announcement,now)&&c.join(announcement,now));pump(2000);
 CHECK(b.claim(1,now)&&c.claim(2,now));pump(6000);
 CHECK(!b.adjustCounter(2,Poison,1,now)); // not before the start
 CHECK(a.start(now));pump(10000);
 // Long deck labels (over 15 bytes) arrive whole.
 CHECK(same(a.coordinator.decks[1],"Five Color Dragons Ramp"));
 CHECK(same(b.state.seatDecks[0],"Mono White Lifegain"));
 CHECK(b.counter(2,Poison)&&b.counter(2,Poison)->known);
 // A non-coordinator edits another seat's counters.
 CHECK(b.adjustCounter(2,Poison,3,now));pump(3000);
 CHECK(a.counter(2,Poison)->value==3&&c.counter(2,Poison)->value==3);
 CHECK(b.adjustCounter(2,Energy,2,now));pump(3000);CHECK(a.counter(2,Energy)->value==2&&c.counter(2,Energy)->value==2);
 CHECK(b.adjustCounter(2,RedMana,4,now));pump(3000);CHECK(c.counter(2,RedMana)->value==4);
 // Commander damage to seat 2 from seat 0, coupled: life drops too.
 CHECK(b.adjustCounter(2,Commander,5,now,0));pump(3000);
 CHECK(a.counter(2,Commander,0)->value==5&&c.counter(2,Commander,0)->value==5);
 CHECK(a.state.life[2]==35&&c.state.life[2]==35&&b.state.life[2]==35);
 // Uncoupled commander damage leaves life alone.
 CHECK(c.adjustCounter(1,Commander,2,now,0,false));pump(3000);
 CHECK(a.counter(1,Commander,0)->value==2&&a.state.life[1]==40&&b.state.life[1]==40);
 // Shared storm from any seat; the coordinator edits any seat.
 CHECK(c.adjustCounter(2,Storm,2,now));pump(3000);CHECK(a.counter(0,Storm)->value==2&&b.counter(0,Storm)->value==2);
 CHECK(a.adjustCounter(1,Experience,1,now));pump(3000);CHECK(b.counter(1,Experience)->value==1);
 CHECK(!b.adjustCounter(2,Poison,-9,now)); // never below zero
 // Partner: own seat as a peer, any seat as the coordinator.
 CHECK(!b.setPartnerFor(2,true));CHECK(b.setPartnerFor(1,true));pump(3000);CHECK(a.state.commanderCount[1]==2);
 CHECK(a.setPartnerFor(2,true));pump(3000);CHECK(b.state.commanderCount[2]==2&&c.state.commanderCount[2]==2);
 pump(3000);
 CHECK(b.adjustCounter(0,Commander,3,now,8));pump(3000); // seat 0 hit by seat 2's partner commander
 CHECK(a.counter(0,Commander,8)->value==3&&a.state.life[0]==37);
 CHECK(a.elapsed(now)>20000&&b.elapsed(now)>0);
 return 0;
}
