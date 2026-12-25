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
 enabled[3]=false;
 a.labels("Host","Deck H");b.labels("Bob");c.labels("Cat");
 CHECK(a.host(4,0x5a1f,40,true,77,now));
 auto announcement=a.coordinator.announce(a.state,now);
 CHECK(b.join(announcement,now)&&c.join(announcement,now));pump(2000);
 CHECK(b.claim(1,now)&&c.claim(2,now));pump(5000);
 CHECK(a.start(now));pump(8000);
 CHECK(b.adjustSeat(2,-3,now));pump(3000);CHECK(a.pass(now));pump(2000);
 // A joiner ticket is never issued for a hosting session.
 SoulDialProtocol::ResumeTicket t;CHECK(!a.ticket(t)&&b.ticket(t));
 // Snapshot the host, then the host "reboots": its node goes silent.
 Session::HostImage img;CHECK(a.hostImage(img,now));const uint32_t key=a.hostChangeKey();CHECK(key);
 enabled[0]=false;pump(3000); // ~3 s offline
 // A fresh Session with the same device id restores the image and continues
 // the same timeline (now >= savedAt).
 Session r(101,tx,reinterpret_cast<void*>(0));r.labels("Host","Deck H");
 CHECK(!r.restoreHost(img,img.savedAt-1));
 CHECK(r.restoreHost(img,now)&&r.isCoordinator()&&r.state.started&&r.state.life[2]==37);
 nodes[0]=&r;enabled[0]=true;pump(6000);
 // Peers stayed in the room and keep playing with the restored host.
 CHECK(b.active()&&c.active()&&b.state.selected==1&&c.state.selected==2);
 CHECK(b.state.activePlayer==1&&b.state.canPass());
 CHECK(b.pass(now));pump(2000);CHECK(r.state.activePlayer==2&&c.state.canPass());
 CHECK(c.adjustCounter(1,Poison,2,now));pump(3000);CHECK(r.counter(1,Poison)->value==2&&b.counter(1,Poison)->value==2);
 CHECK(r.adjustSeat(3,-1,now));pump(3000);CHECK(b.state.life[3]==39);
 CHECK(r.hostChangeKey()!=key);
 // A wrong device id or a non-host image is refused.
 Session other(999,tx,reinterpret_cast<void*>(0));CHECK(!other.restoreHost(img,now));
 Session::HostImage none;CHECK(!b.hostImage(none,now));
 return 0;
}
