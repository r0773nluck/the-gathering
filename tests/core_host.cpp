// SPDX-License-Identifier: MIT
#include "compat/SoulDialHost.h"
#include "compat/SoulDialResume.h"

using namespace SoulDialProtocol;
#define CHECK(x) do{if(!(x))return __LINE__;}while(0)
Packet request(unsigned type,unsigned flags,uint32_t sender,Client& room){Packet p{};p.type=type;p.flags=flags;p.senderId=sender;p.sessionKey=room.key;p.sequence=room.stamp;for(unsigned i=0;i<5;++i)p.context[i]=room.context[i];return p;}
void drain(Client& c){Packet p;while(c.pop(p)){} }
unsigned emitted[36]{};
void pump(Host& h,Client& room,Client* guests,unsigned count,uint32_t from,uint32_t to){
 for(uint32_t now=from;now<to;now+=20){h.tick(room,now);Packet p;while(room.pop(p)){++emitted[p.type];for(unsigned i=0;i<count;++i)guests[i].receive(p,now);}for(unsigned i=0;i<count;++i){guests[i].tick(now);while(guests[i].pop(p))h.receive(room,p,now);}}
}
extern "C" int run(){
 for(unsigned seats=2;seats<=4;++seats){
  Host h;Client room,guests[3];CHECK(h.begin(room,0xd100,seats,0x12345678,1000));CHECK(room.key==1&&room.owner[0]==room.id&&room.selected==0&&!room.started);
  CHECK(!h.start(room,1001));Packet lobby=h.announce(room,1000);CHECK(lobby.type==2&&lobby.body[0]==seats&&lobby.body[3]==seats-1&&lobby.body[5]==130);
  for(unsigned i=0;i<seats-1;++i){CHECK(guests[i].join(lobby,0x400+i,1100+i));Packet p;CHECK(guests[i].pop(p));CHECK(h.receive(room,p,1100+i));}
  pump(h,room,guests,seats-1,1120,5000);
  for(unsigned i=0;i<seats-1;++i){CHECK(guests[i].phase==Client::Joined&&!guests[i].started);CHECK(guests[i].claim(i+1,5010+i));Packet p;CHECK(guests[i].pop(p)&&h.receive(room,p,5010+i));}
  pump(h,room,guests,seats-1,5040,9000);
  for(unsigned i=0;i<seats-1;++i)CHECK(guests[i].selected==int(i+1)&&room.owner[i+1]==guests[i].id);
  CHECK(h.canStart(room,9000)&&h.start(room,9000));
  pump(h,room,guests,seats-1,9020,14000);
  for(unsigned i=0;i<seats-1;++i){CHECK(guests[i].started&&guests[i].turnKnown&&guests[i].activePlayer==0&&guests[i].lifeReady[i+1]);CHECK(guests[i].life[i+1]==40&&guests[i].countersReady());}
  CHECK(h.pass(room,14000));pump(h,room,guests,seats-1,14020,16000);CHECK(guests[0].canPass()&&guests[0].passTurn(16000));
  Packet p;CHECK(guests[0].pop(p)&&h.receive(room,p,16000));CHECK(room.activePlayer==(2%seats));CHECK(!h.receive(room,p,16001));
  pump(h,room,guests,seats-1,16020,18000);
  CHECK(guests[0].change(-3,18000));while(guests[0].pop(p))h.receive(room,p,18000);
  CHECK(room.life[1]==37);pump(h,room,guests,seats-1,18020,20000);CHECK(guests[0].life[1]==37);
  CHECK(guests[0].changeCounter(true,2,20000));while(guests[0].pop(p))h.receive(room,p,20000);
  CHECK(room.commander[1].value==2&&room.life[1]==35);pump(h,room,guests,seats-1,20020,22500);CHECK(guests[0].life[1]==35);
  guests[0].wantExtras(22500);pump(h,room,guests,seats-1,22520,25000);
  for(unsigned i=0;i<3;++i){CHECK(guests[0].extraFor(1,i).known);CHECK(guests[0].changeTrackedCounter(Client::extraType(i),i+1,25000+i));while(guests[0].pop(p))h.receive(room,p,25000+i);}
  CHECK(room.life[1]==35&&room.extraFor(1,0).value==1&&room.extraFor(1,1).value==2&&room.extraFor(1,2).value==3);
  // Resuming a guest reclaims its existing seat; no saved totals overwrite host.
  uint8_t term[3];for(unsigned i=0;i<3;++i)term[i]=room.context[i];const uint32_t guestId=guests[0].id;
  CHECK(guests[0].resume(guestId,room.id,room.key,room.stamp,term,1,25100,seats));CHECK(guests[0].pop(p)&&h.receive(room,p,25100));
  pump(h,room,guests,seats-1,25120,29000);CHECK(!guests[0].recovering&&guests[0].selected==1&&guests[0].life[1]==35&&guests[0].commander[1].value==2);
  CHECK(h.pass(room,29000));CHECK(room.extraFor(1,0).value==0&&room.extraFor(1,1).value==2&&room.extraFor(1,2).value==3);
  // New identities cannot replace a disconnected owned seat mid-game.
  p=request(3,128,0x9999,room);p.context[0]=p.context[1]=p.context[2]=0;p.body[0]=4;CHECK(!h.receive(room,p,29100)&&!h.admitted(0x9999));
 }
 CHECK(emitted[4]&&emitted[5]&&emitted[10]&&emitted[12]&&emitted[15]&&emitted[20]&&emitted[27]);
 Host h;Client c;CHECK(h.begin(c,10,4,55,100));drain(c);
 Packet p=request(3,128,20,c);p.context[0]=p.context[1]=p.context[2]=0;p.body[0]=2;CHECK(h.receive(c,p,200));drain(c);
 p=request(12,1,20,c);p.body[0]=1;CHECK(h.receive(c,p,201));CHECK(c.owner[1]==20);p.body[0]=0;CHECK(!h.receive(c,p,202));
 p.body[0]=2;CHECK(h.receive(c,p,203)&&c.owner[1]==0&&c.owner[2]==20);p=request(8,0,20,c);CHECK(h.receive(c,p,204)&&!c.owner[2]&&!h.admitted(20));
 // Wrong group/epoch, special recovery and spectator requests are not admitted.
 p=request(3,128,21,c);p.body[0]=2;p.sessionKey=2;CHECK(!h.receive(c,p,205));p.sessionKey=c.key;p.context[0]^=1;CHECK(!h.receive(c,p,206));p.context[0]^=1;p.flags=144;CHECK(!h.receive(c,p,207));p.flags=132;CHECK(!h.receive(c,p,208));
 CHECK(!h.begin(c,0,4,55,100)&&!h.begin(c,10,5,55,100));
 // Unknown peers and unknown/named counter types cannot mutate totals.
 CHECK(h.begin(c,10,2,55,100));drain(c);p=request(3,128,20,c);p.body[0]=2;p.context[0]=p.context[1]=p.context[2]=0;CHECK(h.receive(c,p,200));drain(c);p=request(12,1,20,c);p.body[0]=1;CHECK(h.receive(c,p,201));CHECK(h.start(c,202));drain(c);
 p=request(16,1,99,c);p.body[0]=1;put16(p.body+3,30);put16(p.body+5,2);CHECK(!h.receive(c,p,203)&&c.life[1]==40);
 p.senderId=20;p.body[0]=0;CHECK(h.receive(c,p,204)&&c.life[0]==2);CHECK(!h.receive(c,p,204));drain(c);c.life[0]=40;c.revision[0]=0;p.flags=2;p.body[1]=19;p.body[2]=255;CHECK(!h.receive(c,p,205));
 // Basic commander from another source stays independent and adjusts life once.
 p=request(16,130,20,c);p.body[0]=0;p.body[1]=10;p.body[2]=1;put16(p.body+3,30);put16(p.body+5,3);CHECK(h.receive(c,p,206)&&c.life[0]==37&&h.incoming[0][1].value==3);CHECK(!h.receive(c,p,207)&&c.life[0]==37);
 // Reordered authoritative life snapshot followed by older coupled counter must
 // not deduct life twice on a Didget client.
 Client client;client.phase=Client::Joined;client.host=10;client.id=20;client.key=c.key;client.stamp=c.stamp;for(unsigned i=0;i<3;++i)client.context[i]=c.context[i];
 Packet life=request(20,1,10,c);life.body[0]=0;put16(life.body+3,32);put16(life.body+5,37);CHECK(client.receive(life,210));
 Packet counter=request(17,130,10,c);counter.body[0]=0;counter.body[1]=10;counter.body[2]=0;put16(counter.body+3,31);put16(counter.body+5,3);CHECK(client.receive(counter,211)&&client.life[0]==37);
 // Snapshot cursor and queues remain bounded under repeated requests/edits.
 for(unsigned n=0;n<20000;++n){h.requestSnapshot();h.tick(c,n*20+1000);CHECK(c.count<=8);Packet out;c.pop(out);CHECK(h.cursor<7+c.seats*(35+4*c.seats+2*(Client::ExtraCount-Client::CoreExtras))+5);}
 return 0;
}
