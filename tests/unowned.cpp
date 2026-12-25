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
 enabled[3]=false; // seat 3 stays unclaimed: a deviceless player, as on Soul Dial
 a.labels("Alice");b.labels("Bob");c.labels("Cat");
 CHECK(a.host(4,0x5a1f,40,true,77,now));
 auto announcement=a.coordinator.announce(a.state,now);
 CHECK(!a.start(now)); // nobody seated yet
 CHECK(b.join(announcement,now)&&c.join(announcement,now));pump(2000);
 CHECK(b.claim(1,now)&&c.claim(2,now));pump(6000);
 CHECK(!a.state.owner[3]&&a.start(now));pump(10000);
 CHECK(b.state.started&&c.state.started&&b.state.lifeReady[3]&&c.state.lifeReady[3]);
 // Table baselines for every seat, unowned included, arrive without edits.
 pump(12000);
 CHECK(b.counter(3,Poison)->known&&b.counter(3,Energy)->known&&b.counter(3,BlackMana)->known&&b.counter(0,Experience)->known);
 CHECK(c.counter(3,Commander,1)->known&&c.counter(1,Poison)->known);
 // Peers and the coordinator edit the unowned seat.
 CHECK(b.adjustSeat(3,-2,now));pump(3000);CHECK(a.state.life[3]==38&&c.state.life[3]==38);
 CHECK(c.adjustCounter(3,Poison,4,now));pump(3000);CHECK(a.counter(3,Poison)->value==4&&b.counter(3,Poison)->value==4);
 CHECK(b.adjustCounter(3,Commander,5,now,2));pump(3000);CHECK(a.state.life[3]==33&&c.counter(3,Commander,2)->value==5);
 CHECK(a.adjustSeat(3,7,now));pump(3000);CHECK(b.state.life[3]==40&&c.state.life[3]==40);
 CHECK(a.setPartnerFor(3,true));pump(3000);CHECK(b.state.commanderCount[3]==2);
 // Turns cycle through the unowned seat; any seated player passes for it.
 CHECK(a.pass(now));pump(2000);CHECK(b.state.canPass()&&!c.state.canPass());
 CHECK(b.pass(now));pump(2000);CHECK(c.state.canPass());
 CHECK(c.pass(now));pump(2000);CHECK(a.state.activePlayer==3&&b.state.canPass()&&c.state.canPass());
 CHECK(b.pass(now));pump(2000);CHECK(a.state.activePlayer==0&&b.state.activePlayer==0&&a.state.canPass());
 // Override: a peer passes for another device's seat; the coordinator for anyone.
 CHECK(a.pass(now));pump(2000);CHECK(b.state.activePlayer==1);
 CHECK(!c.state.canPass()&&c.passAny(now));pump(3000);CHECK(a.state.activePlayer==2&&b.state.activePlayer==2&&c.state.activePlayer==2);
 CHECK(c.pass(now));pump(2000);CHECK(a.state.activePlayer==3);
 CHECK(a.passAny(now));pump(2000);CHECK(b.state.activePlayer==0&&c.state.activePlayer==0);
 CHECK(a.passAny(now));pump(2000);CHECK(b.state.activePlayer==1&&!a.state.canPass());
 CHECK(a.passAny(now));pump(2000);CHECK(c.state.activePlayer==2);
 // A Soul Dial passes with a native turn proposal (16/kind 4), also into the
 // deviceless seat and on from it into the next round.
 CHECK(c.state.passOverride(now));pump(2000);CHECK(a.state.activePlayer==3&&b.state.activePlayer==3&&c.state.activePlayer==3);
 const uint32_t round=a.coordinator.turnNumber;
 CHECK(b.state.passOverride(now));pump(2000);CHECK(a.state.activePlayer==0&&b.state.activePlayer==0&&c.state.activePlayer==0&&a.coordinator.turnNumber==round+1);
 return 0;
}
