// SPDX-License-Identifier: MIT
// Optional native counters (674f32b9 descriptor table): absent until added,
// on/off types clamp to 1, Monarch/Initiative have one holder, Day/Night is
// shared, and a host's state hash/snapshot covers only counters that exist.
#include "OpenLifeCounterMultiplayer.h"
#define CHECK(x) do{if(!(x))return __LINE__;}while(0)
using namespace OpenLifeCounter;
using SoulDialProtocol::Client;
struct Frame {uint8_t b[52];unsigned n,from;};
Frame frames[512];unsigned head=0,tail=0,count=0;
bool tx(const uint8_t* b,size_t n,void* tag){
  unsigned from=unsigned(reinterpret_cast<uintptr_t>(tag));
  if(count==512)return false;auto& f=frames[head];f.n=n;f.from=from;
  for(unsigned i=0;i<n;++i)f.b[i]=b[i];head=(head+1)%512;++count;return true;
}
Session a(101,tx,reinterpret_cast<void*>(0)),b(102,tx,reinterpret_cast<void*>(1)),c(103,tx,reinterpret_cast<void*>(2));
Session* nodes[]={&a,&b,&c};uint32_t now=100;
void pump(unsigned duration){for(unsigned i=0;i<duration;i+=20){now+=20;
 for(auto* s:nodes)s->tick(now);
 unsigned budget=512;while(count&&budget--){Frame f=frames[tail];tail=(tail+1)%512;--count;
  for(unsigned s=0;s<3;++s)if(s!=f.from)nodes[s]->receive(f.b,f.n,now,true);}
}}
extern "C" int run(){
 // Type table round trip; core types keep their slots.
 for(unsigned i=0;i<Client::ExtraCount;++i)CHECK(Client::extraIndex(Client::extraType(i))==int(i));
 CHECK(Client::extraIndex(1)==1&&Client::extraIndex(16)==8&&Client::extraIndex(20)==0);
 CHECK(Client::extraIndex(0)<0&&Client::extraIndex(10)<0&&Client::extraIndex(19)<0);
 CHECK(Client::typeMode(Monarch)==10&&Client::typeMode(DayNight)==12&&Client::typeMode(Ascend)==8&&Client::typeMode(Storm)==5&&Client::typeMode(Treasure)==1);
 CHECK(Client::exclusiveType(Initiative)&&!Client::exclusiveType(DayNight)&&Client::sharedType(DayNight));

 CHECK(a.host(3,0x8428,40,true,77,now));
 auto announcement=a.coordinator.announce(a.state,now);
 CHECK(b.join(announcement,now)&&c.join(announcement,now));pump(2000);
 CHECK(b.claim(1,now)&&c.claim(2,now));pump(6000);
 CHECK(a.start(now));pump(10000);
 // Nothing optional exists yet, and the core state is complete without it.
 for(unsigned s=0;s<3;++s){CHECK(!a.counter(s,Treasure)->known&&!b.counter(s,Monarch)->known);}
 CHECK(b.state.countersReady()&&!b.state.extrasTimedOut(now));
 const uint16_t before=a.coordinator.stateHash(a.state);

 // A peer adds Treasure to another seat: everyone learns it, the hash moves.
 CHECK(b.adjustCounter(2,Treasure,2,now));pump(3000);
 CHECK(a.counter(2,Treasure)->known&&a.counter(2,Treasure)->value==2&&c.counter(2,Treasure)->value==2);
 CHECK(!a.counter(1,Treasure)->known);
 CHECK(a.coordinator.stateHash(a.state)!=before);

 // On/off types never go above 1 (peer and coordinator).
 CHECK(b.adjustCounter(1,Ascend,1,now));pump(3000);CHECK(a.counter(1,Ascend)->value==1);
 CHECK(!b.adjustCounter(1,Ascend,1,now));CHECK(!a.adjustCounter(1,Ascend,1,now));
 CHECK(!c.adjustCounter(2,KnockedOut,2,now));

 // Monarch moves: taking it clears the previous holder.
 CHECK(b.adjustCounter(1,Monarch,1,now));pump(3000);
 CHECK(a.counter(1,Monarch)->value==1&&c.counter(1,Monarch)->value==1);
 CHECK(c.adjustCounter(2,Monarch,1,now));pump(3000);
 CHECK(a.counter(2,Monarch)->value==1&&a.counter(1,Monarch)->value==0&&b.counter(1,Monarch)->value==0&&b.counter(2,Monarch)->value==1);
 CHECK(a.adjustCounter(0,Initiative,1,now));pump(3000);
 CHECK(a.adjustCounter(1,Initiative,1,now));pump(3000);
 CHECK(b.counter(0,Initiative)->value==0&&b.counter(1,Initiative)->value==1&&c.counter(1,Initiative)->value==1);

 // Day/Night is shared: an edit on any seat lands on seat 0.
 CHECK(c.adjustCounter(2,DayNight,1,now));pump(3000);
 CHECK(a.counter(0,DayNight)->value==1&&b.counter(1,DayNight)->value==1&&a.counter(2,DayNight)->value==1);

 // A late joiner's full snapshot carries the counters that exist.
 const uint16_t settled=a.coordinator.stateHash(a.state);
 b.state.counterFor(2,Treasure,255)->known=false;b.state.counterFor(2,Treasure,255)->revision=0;
 b.state.counterFor(0,DayNight,255)->known=false;b.state.counterFor(0,DayNight,255)->revision=0;
 a.coordinator.requestSnapshot();pump(12000);
 CHECK(b.counter(2,Treasure)->known&&b.counter(2,Treasure)->value==2&&b.counter(0,DayNight)->value==1);
 CHECK(a.coordinator.stateHash(a.state)==settled);

 // A native host's repair sweep (19/kind 2) seeds an optional counter.
 Client j;j.phase=Client::Joined;j.id=20;j.host=10;j.key=0x8428;j.stamp=7;j.seats=4;j.context[0]=1;j.context[1]=2;j.context[2]=3;j.selected=0;j.owner[0]=20;
 Packet r{};r.type=19;r.flags=2;r.senderId=10;r.sessionKey=0x8428;r.sequence=7;r.context[0]=1;r.context[1]=2;r.context[2]=3;
 r.body[0]=3;r.body[1]=Radiation;r.body[2]=255;r.body[3]=4;r.body[5]=6;
 CHECK(j.receive(r,100)&&j.counterFor(3,Radiation,255)->known&&j.counterFor(3,Radiation,255)->value==6);
 // Never asked for: table baselines only cover the core set.
 for(unsigned seat=0;seat<4;++seat)for(unsigned slot=0;slot<Client::TableSlots;++slot){unsigned type,ref;
   if(j.tableSlot(seat,slot,type,ref))CHECK(!Client::optionalType(type));}
 return 0;
}
