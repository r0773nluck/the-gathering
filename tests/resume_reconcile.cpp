// SPDX-License-Identifier: MIT
// A host restored from an image saved before its last edits is behind its
// peers. Native peers' DOMAIN_DIGEST (type 18) reports bring the newer values
// back (peer majority, ties to the newest revision), and for a short window a
// peer majority can move a lost turn forward. Monarch/Initiative transfers are
// all or nothing.
#include "OpenLifeCounterMultiplayer.h"
#define CHECK(x) do{if(!(x))return __LINE__;}while(0)
using namespace OpenLifeCounter;
using SoulDialProtocol::Packet;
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
// A native peer's digest entry: kind 1 life (type/ref 0), 2 counter, 3 shared.
bool digest(Session& host,Session& from,unsigned kind,unsigned seat,unsigned type,unsigned ref,uint16_t rev,int value){
  Packet p=from.state.base(18,uint8_t(0x10|kind));p.body[0]=seat;p.body[1]=type;p.body[2]=ref;
  p.body[3]=rev;p.body[4]=rev>>8;p.body[5]=uint16_t(value);p.body[6]=uint16_t(value)>>8;p.body[7]=p.context[0];p.body[8]=p.context[1];
  uint8_t bytes[SoulDialProtocol::PacketSize];SoulDialProtocol::encode(p,bytes);return host.receive(bytes,sizeof bytes,now,true);
}
// The periodic turn setting a native peer repeats: kind 6, its active seat at body 0.
// (receive() reports whether the setting itself changed, so callers check state.)
bool turnView(Session& host,Session& from,unsigned seat,uint16_t rev){
  Packet p=from.state.base(17,0x16);p.body[0]=seat;p.body[1]=1;p.body[3]=rev;p.body[4]=rev>>8;
  uint8_t bytes[SoulDialProtocol::PacketSize];SoulDialProtocol::encode(p,bytes);return host.receive(bytes,sizeof bytes,now,true);
}
unsigned holders(Session& s,unsigned type){unsigned n=0;for(unsigned i=0;i<s.state.seats;++i){const auto* x=s.counter(i,type);n+=x&&x->known&&x->value>0;}return n;}
extern "C" int run(){
 CHECK(a.host(4,0x5a1f,40,true,77,now));
 auto announcement=a.coordinator.announce(a.state,now);
 CHECK(b.join(announcement,now)&&c.join(announcement,now)&&d.join(announcement,now));pump(2000);
 CHECK(b.claim(1,now)&&c.claim(2,now)&&d.claim(3,now));pump(5000);
 CHECK(a.start(now));pump(8000);
 Session::HostImage img;CHECK(a.hostImage(img,now));
 // Edits after the last save: the peers have them, the image does not.
 CHECK(a.adjustSeat(0,-4,now));pump(2000);CHECK(b.state.life[0]==36);
 CHECK(a.adjustCounter(2,Poison,3,now));pump(2000);CHECK(c.counter(2,Poison)->value==3);
 CHECK(a.pass(now));pump(2000);CHECK(b.state.activePlayer==1);
 const uint16_t lifeRev=b.state.revision[0],poisonRev=b.counter(2,Poison)->revision;
 enabled[0]=false;pump(2000);
 Session r(101,tx,reinterpret_cast<void*>(0));
 CHECK(r.restoreHost(img,now,false)&&r.state.life[0]==40&&r.counter(2,Poison)->value==0&&r.state.activePlayer==0);
 nodes[0]=&r;enabled[0]=true;
 // One peer reports newer values: adopted. An older or equal report is not.
 CHECK(digest(r,b,1,0,0,0,lifeRev,36)&&r.state.life[0]==36&&r.state.revision[0]==lifeRev);
 CHECK(!digest(r,b,1,0,0,0,lifeRev,36));
 CHECK(!digest(r,c,1,0,0,0,uint16_t(lifeRev-1),12)&&r.state.life[0]==36); // older than what the host holds
 CHECK(digest(r,c,2,2,Poison,255,poisonRev,3)&&r.counter(2,Poison)->value==3);
 // A digest from a device that is not in the room is ignored.
 Session stranger(999,tx,reinterpret_cast<void*>(3));stranger.state=b.state;stranger.state.id=999;
 CHECK(!digest(r,stranger,1,3,0,0,uint16_t(lifeRev+50),5)&&r.state.life[3]==40);
 // Peers disagree on seat 3: two say 31, one (newer) says 30. The majority wins
 // under a fresh revision, and the host re-sends it so the minority converges.
 const uint16_t base=uint16_t(lifeRev+10);
 CHECK(digest(r,d,1,3,0,0,uint16_t(base+5),30)&&r.state.life[3]==30);
 CHECK(!digest(r,b,1,3,0,0,base,31)&&r.state.life[3]==30); // one each: the newer revision stands
 const unsigned queued=r.state.count;CHECK(digest(r,c,1,3,0,0,base,31)&&r.state.life[3]==31&&r.state.count==queued+1);
 CHECK(int16_t(r.state.revision[3]-uint16_t(base+5))>0);
 pump(3000);CHECK(d.state.life[3]==31&&b.state.life[3]==31);
 // Once peers were back, the restored host repeated its own commit twice (not an edit).
 pump(3000);CHECK(r.reconcile.probes==0&&b.state.life[0]==36&&c.state.life[0]==36);
 // Two peers, two values: the newest revision breaks the tie.
 CHECK(digest(r,b,2,1,Poison,255,uint16_t(base+20),1)&&r.counter(1,Poison)->value==1);
 CHECK(digest(r,c,2,1,Poison,255,uint16_t(base+30),2)&&r.counter(1,Poison)->value==2);
 // The turn the image missed: the peers' majority view moves it forward, once.
 CHECK(r.state.activePlayer==0);
 turnView(r,b,1,uint16_t(base+40));CHECK(r.state.activePlayer==1&&r.coordinator.turnNumber==1);
 // The window is closed after that move and after any pass.
 turnView(r,b,3,uint16_t(base+42));CHECK(r.state.activePlayer==1);
 pump(2000);CHECK(b.state.activePlayer==1);
 // A fresh restore that wraps past seat 0 starts a new round.
 Session::HostImage img2;CHECK(r.hostImage(img2,now));
 img2.state.activePlayer=3;img2.coordinator.turnNumber=1;
 enabled[0]=false;Session r2(101,tx,reinterpret_cast<void*>(0));CHECK(r2.restoreHost(img2,now,false));nodes[0]=&r2;enabled[0]=true;
 turnView(r2,b,0,uint16_t(base+50));CHECK(r2.state.activePlayer==0&&r2.coordinator.turnNumber==2);
 // After the window, views no longer move the turn.
 Session r3(101,tx,reinterpret_cast<void*>(0));enabled[0]=false;CHECK(r3.restoreHost(img2,now,false));nodes[0]=&r3;enabled[0]=true;
 now+=31000;turnView(r3,b,0,uint16_t(base+60));CHECK(r3.state.activePlayer==3);
 pump(4000);
 // Monarch: exactly one holder, and a transfer that cannot fit is refused whole.
 CHECK(r3.adjustCounter(1,Monarch,1,now));pump(2000);CHECK(holders(r3,Monarch)==1&&r3.counter(1,Monarch)->value==1);
 while(r3.state.count<7)CHECK(r3.state.queue(r3.coordinator.announce(r3.state,now)));
 CHECK(!r3.adjustCounter(2,Monarch,1,now)&&holders(r3,Monarch)==1&&r3.counter(1,Monarch)->value==1);
 pump(2000);
 CHECK(r3.adjustCounter(2,Monarch,1,now));pump(2000);
 CHECK(holders(r3,Monarch)==1&&r3.counter(2,Monarch)->value==1&&holders(b,Monarch)==1&&b.counter(2,Monarch)->value==1);
 // Already held: no-op refusal, still one holder.
 CHECK(!r3.adjustCounter(2,Monarch,1,now)&&holders(r3,Monarch)==1);
 return 0;
}
