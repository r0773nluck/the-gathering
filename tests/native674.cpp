// SPDX-License-Identifier: MIT
// Synthetic fixtures for the native 674f32b9 room shapes (no device captures).
#include "compat/SoulDialHost.h"

using namespace SoulDialProtocol;
#define CHECK(x) do{if(!(x))return __LINE__;}while(0)
static Packet nativePacket(uint8_t type,uint8_t flags,uint32_t sender,uint16_t key,uint16_t seq,const uint8_t* term){
  Packet p{};p.type=type;p.flags=flags;p.senderId=sender;p.sessionKey=key;p.sequence=seq;
  if(term)for(unsigned i=0;i<3;++i)p.context[i]=term[i];p.context[3]=4;return p;
}
extern "C" int run(){
  const uint8_t term[3]={0x31,0x42,0x01};const uint32_t nativeHost=0x5a5a0001,self=0x44470101;
  // An in-game native host beacons with HEARTBEAT 7/flags 0x80, never type 2.
  Packet beat=nativePacket(7,0x80,nativeHost,0x5a1f,0x0907,term);
  beat.body[0]=4;beat.body[1]=3;beat.body[2]=0;put16(beat.body+3,0x1234);beat.body[5]=0x84;
  CHECK(roomBeacon(beat));
  Packet quiet=beat;quiet.flags=0;CHECK(!roomBeacon(quiet));
  Packet timing=nativePacket(25,0,nativeHost,0x5a1f,0x85a9,term);CHECK(!roomBeacon(timing)&&stampedType(25)&&stampedType(24)&&!stampedType(3));
  LobbyTable<4> table;CHECK(table.observe(beat,1,100)&&table.entries[0].seats==4&&table.entries[0].hostId==nativeHost);
  CHECK(!table.observe(quiet,1,100));

  // Joiner: PEER_CAPS with the host's stamp/term goes out before JOIN_REQUEST.
  Client c;CHECK(c.join(beat,self,1000,term,0x85a9));
  Packet out;CHECK(c.pop(out));
  CHECK(out.type==24&&out.flags==1&&out.sequence==0x85a9&&out.context[0]==0x31&&out.context[1]==0x42&&out.context[2]==1);
  CHECK(out.body[3]==10&&out.body[4]==1&&le16(out.body+5)==LibraryCaps&&(LibraryCaps&CapExtendedCounters));
  CHECK(c.pop(out)&&out.type==3&&out.flags==0x80&&!out.context[0]&&!out.context[1]&&!out.context[2]&&out.body[0]==4);
  CHECK(!c.pop(out));
  // Retries repeat the caps first.
  c.tick(3100);CHECK(c.pop(out)&&out.type==24&&c.pop(out)&&out.type==3);
  // Native admission reply: seats, active, owned mask, target id, phase 4.
  Packet accept=nativePacket(4,0x80,nativeHost,0x5a1f,0x85a9,term);
  accept.body[0]=4;accept.body[1]=3;put32(accept.body+3,self);accept.body[7]=4;
  CHECK(c.receive(accept,3200)&&c.phase==Client::Joined&&c.stamp==0x85a9&&c.context[0]==0x31);
  while(c.pop(out)){}
  // Joined peers repeat PEER_CAPS with the room stamp about every 15 s.
  bool caps=false;for(uint32_t now=3220;now<19000;now+=20){Packet keep=nativePacket(7,0x80,nativeHost,0x5a1f,1,term);keep.body[0]=4;keep.body[5]=0x84;c.receive(keep,now);c.tick(now);
    while(c.pop(out))if(out.type==24){caps=true;CHECK(out.sequence==0x85a9&&out.context[0]==0x31);}}
  CHECK(caps);

  // Without a heard stamp (library/older host), no PEER_CAPS precedes the join.
  Client plain;CHECK(plain.join(beat,self,1000));CHECK(plain.pop(out)&&out.type==3);

  // A capability rejection (type 14, reason 0xf0) ends the attempt.
  Client refused;CHECK(refused.join(beat,self,1000,term,0x85a9));while(refused.pop(out)){}
  Packet reject=nativePacket(14,0,nativeHost,0x5a1f,0x85a9,term);reject.body[0]=4;put32(reject.body+3,self);reject.body[7]=RejectCapabilities;
  Packet other=reject;put32(other.body+3,self+1);CHECK(!refused.receive(other,1100)&&refused.phase==Client::Joining);
  CHECK(refused.receive(reject,1100)&&refused.phase==Client::Lost&&refused.rejectReason==RejectCapabilities);

  // Library host admits a native-style fresh join (flags 0x80, zero context,
  // body3 1, two name bytes at body5-6) and keeps it alive on PEER_CAPS.
  Host h;Client room;CHECK(h.begin(room,0x1000,2,0x12345678,1000,0x8428));while(room.pop(out)){}
  Packet join=nativePacket(3,0x80,0x5a5a0002,0x8428,0x118f,nullptr);join.context[3]=0;
  join.body[0]=4;join.body[3]=1;join.body[5]='N';join.body[6]='o';
  CHECK(h.receive(room,join,1100));bool acked=false;while(room.pop(out))if(out.type==4&&le32(out.body+3)==0x5a5a0002)acked=out.flags==0x80&&out.sequence==room.stamp;
  CHECK(acked&&h.admitted(0x5a5a0002));
  Packet peerCaps=nativePacket(24,1,0x5a5a0002,0x8428,room.stamp,room.context);peerCaps.body[3]=10;peerCaps.body[4]=1;put16(peerCaps.body+5,0x07bf);
  CHECK(h.receive(room,peerCaps,5000)&&h.peer(0x5a5a0002)->seen==5000);
  // Beacons carry the state hash the way native hosts do.
  Packet lobby=h.announce(room,5000);const uint16_t hash=h.stateHash(room);
  CHECK(lobby.type==2&&lobby.body[6]==uint8_t(hash^(hash>>8)));
  Packet claim=nativePacket(12,1,0x5a5a0002,0x8428,room.stamp,room.context);claim.body[0]=1;CHECK(h.receive(room,claim,5100));
  h.peer(0x5a5a0002)->seen=5200;CHECK(h.start(room,5200));
  Packet live=h.announce(room,5300);CHECK(live.type==7&&live.flags==0x80&&le16(live.body+3)==h.stateHash(room)&&(live.body[5]&15)==4);
  CHECK(roomBeacon(live));
  // A rejoining native peer that kept a higher room revision (context 3-4)
  // drops older FULL_STATE frames: the host must move its revision above it.
  Host h2;Client room2;CHECK(h2.begin(room2,0x1000,2,0x12345678,1000,0x8428));while(room2.pop(out)){}
  CHECK(le16(room2.context+3)<7);
  Packet rejoin=nativePacket(3,0x80,0x5a5a0003,0x8428,0x14b7,nullptr);rejoin.context[3]=7;rejoin.body[0]=2;rejoin.body[3]=1;
  CHECK(h2.receive(room2,rejoin,1100));
  bool sawAck=false,sawState=false,stale=false;
  for(uint32_t now=1100;now<4000;now+=20){h2.tick(room2,now);while(room2.pop(out)){
    if(out.type==4)sawAck=true;if(out.type==5)sawState=true;if(int16_t(le16(out.context+3)-7)<=0)stale=true;}}
  CHECK(sawAck&&sawState&&!stale);
  // An admitted peer echoing the current revision does not bump it.
  const uint16_t settled=le16(room2.context+3);
  Packet hello=nativePacket(1,0x80,0x5a5a0003,0x8428,0x14b8,room2.context);put16(hello.context+3,settled);hello.body[0]=2;
  CHECK(h2.receive(room2,hello,4000)&&le16(room2.context+3)==settled);
  put16(hello.context+3,settled+5);CHECK(h2.receive(room2,hello,4020)&&le16(room2.context+3)==uint16_t(settled+6));
  // The native host's DOMAIN_REPAIR sweep (19/kind 2) seeds unknown counters
  // for every seat, unowned ones included; peers' copies are ignored.
  {Packet r=nativePacket(19,2,nativeHost,0x5a1f,0x85a9,term);r.body[0]=1;r.body[1]=0;r.body[2]=255;
   CHECK(!c.counterFor(1,0,255)->known&&c.receive(r,19100)&&c.counterFor(1,0,255)->known&&c.counterFor(1,0,255)->value==0);
   Packet cmd=nativePacket(19,2,nativeHost,0x5a1f,0x85a9,term);cmd.body[0]=3;cmd.body[1]=10;cmd.body[2]=0;put16(cmd.body+3,0x11);put16(cmd.body+5,3);
   const int life=c.life[3];CHECK(c.receive(cmd,19120)&&c.counterFor(3,10,0)->value==3&&c.life[3]==life);
   CHECK(!c.receive(r,19140)); // same baseline again is not news
   Packet storm=nativePacket(19,3,nativeHost,0x5a1f,0x85a9,term);storm.body[0]=0;storm.body[1]=20;storm.body[2]=255;put16(storm.body+5,2);
   CHECK(c.receive(storm,19160)&&c.counterFor(0,20,255)->value==2);
   Packet peer=r;peer.senderId=0x5a5a0002;peer.body[0]=2;CHECK(!c.receive(peer,19180)&&!c.counterFor(2,0,255)->known);
   // Life in the sweep (19/kind 1) is a baseline too.
   Packet lr=nativePacket(19,1,nativeHost,0x5a1f,0x85a9,term);lr.body[0]=1;put16(lr.body+3,0x46);put16(lr.body+5,37);
   CHECK(c.receive(lr,19200)&&c.life[1]==37&&c.lifeReady[1]&&c.revision[1]==0x46);
   // A host that stays silent to our repair of a known value confirms it.
   c.started=true;c.known[2]=true;c.life[2]=37;c.lifeReady[2]=false;c.repairAttempts[2]=0;bool asked=false;
   for(uint32_t now=19300;now<26000;now+=100){Packet keep=nativePacket(7,0x80,nativeHost,0x5a1f,1,term);keep.body[0]=4;keep.body[5]=0x84;c.receive(keep,now);c.tick(now);
     while(c.pop(out))if(out.type==19&&out.flags==1&&out.body[0]==2){asked=true;CHECK(le16(out.body+5)==37);}}
   CHECK(asked&&c.lifeReady[2]&&c.life[2]==37);
   // One Soul Dial may own several seats (quick add); labels stay per seat,
   // and an empty broadcast label is still "heard".
   Packet own=nativePacket(5,16,nativeHost,0x5a1f,0x85a9,term);own.body[0]=4;put32(own.body+3,nativeHost);
   for(unsigned s=1;s<3;++s){own.body[1]=uint8_t(s);c.receive(own,26000+s);}
   CHECK(c.owner[1]==nativeHost&&c.owner[2]==nativeHost);
   Packet nm=nativePacket(13,1,nativeHost,0x5a1f,0x85a9,term);nm.body[0]=2;nm.body[1]=4;nm.body[2]='Z';nm.body[3]='a';nm.body[4]='c';nm.body[5]='h';
   CHECK(c.receive(nm,26010)&&c.nameHeard[2]&&c.seatNames[2][0]=='Z');
   Packet blank=nm;blank.body[0]=1;blank.body[1]=0;for(unsigned i=2;i<7;++i)blank.body[i]=0;
   CHECK(c.receive(blank,26020)&&c.nameHeard[1]&&!c.seatNames[1][0]&&c.seatNames[2][0]=='Z');}
  // Resume after the native host's game start moved the room stamp: same
  // term, admission targets us with our seat mask -> rejoin, adopt the stamp.
  {Client r;CHECK(r.resume(self,nativeHost,0x5a1f,0x1595,term,0,30000,4));Packet o;while(r.pop(o)){}
   Packet adm=nativePacket(4,0x80,nativeHost,0x5a1f,0x6024,term);adm.body[0]=4;adm.body[1]=2;adm.body[2]=1;put32(adm.body+3,self);adm.body[7]=4;
   CHECK(r.receive(adm,30100)&&r.phase==Client::Joined&&r.stamp==0x6024&&!r.resumeConflict&&r.owner[0]==self);
   // A different term is still a conflict.
   Client q;CHECK(q.resume(self,nativeHost,0x5a1f,0x1595,term,0,30000,4));while(q.pop(o)){}
   Packet other=adm;other.context[0]^=0x55;CHECK(!q.receive(other,30100)&&q.phase!=Client::Joined);}
  return 0;
}
