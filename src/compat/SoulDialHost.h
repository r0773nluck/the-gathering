// SPDX-License-Identifier: MIT
#pragma once
#include "SoulDialClient.h"

// Independent bounded coordinator for the verified v5 subset.
// Host succession is composed by Session using the separate Lease extension.
namespace SoulDialProtocol {
// Peers' DOMAIN_DIGEST reports (type 18) and turn views, for anti-entropy after
// a host restore. Kept outside Host so a saved HostImage keeps its layout.
// until: end of the window in which a peer majority may move a restored turn on.
struct Reconcile {
  struct Report {uint32_t peer=0,at=0;uint8_t seat=0,type=0,ref=0;uint16_t revision=0;int16_t value=0;};
  struct TurnView {uint32_t peer=0,at=0;uint8_t seat=0;};
  Report reports[24]{};TurnView turnViews[3]{};uint32_t until=0;
  // After a restore: when to repeat one unchanged commit (see Host::retryLife).
  uint32_t restoredAt=0,probeAt=0;uint8_t probes=0;
};
struct Host {
  // caps: last PEER_CAPS word. Native Soul Dial peers advertise bits beyond
  // LibraryCaps (e.g. 0x01bf); they may own several seats ("quick add").
  struct Peer {uint32_t id=0,seen=0,lastSync=0,lastPass=0;bool passed=false;uint16_t lastPassRevision=0,caps=0;uint8_t recoveryCursor=255;};
  uint32_t coordinatorId=0;
  uint32_t wireId(const Client& c)const{return coordinatorId?coordinatorId:c.id;}
  Peer peers[3]{};
  Client::Counter incoming[4][4]{}; // basic commander source -> target keys
  uint8_t lastCommanderRef[4]{};
  char names[4][29]{};uint8_t nameLength[4]{};
  char decks[4][28]{};uint8_t deckLength[4]{};
  uint32_t turnNumber=1;uint16_t turnRevision=0;int16_t startingLife=40;
  uint8_t uuid[16]{};
  bool running=false,snapshot=false,snapshotAgain=false,turnNotifyPending=false;
  uint16_t cursor=0,serial=1;
  uint32_t lastAnnounce=0,lastTimer=0,lastEmit=0,startedAt=0,lastTurnRepair=0;
  static constexpr uint16_t TestRoom=1; // Soul Dial's four-digit room code: 0001.
  unsigned mode(const Client& c)const{return c.started?4:2;}
  unsigned ownedMask(const Client& c,uint32_t id)const{unsigned mask=0;if(!id)return 0;for(unsigned i=0;i<c.seats;++i)if(c.owner[i]==id)mask|=1u<<i;return mask;}
  unsigned freeSeats(const Client& c)const{unsigned n=0;for(unsigned i=0;i<c.seats;++i)n+=!c.owner[i];return n;}
  Peer* peer(uint32_t id){for(auto& p:peers)if(p.id==id&&id)return &p;return nullptr;}
  bool admitted(uint32_t id)const{for(const auto& p:peers)if(p.id==id&&id)return true;return false;}
  Packet base(Client& c,unsigned type,unsigned flags=0){
    Packet p=c.base(type,flags);p.senderId=wireId(c);
    p.sequence=type==4||(type<=30&&((0x7f1fbd60u>>type)&1))?c.stamp:++serial;
    return p;
  }
  void revision(Client& c){uint16_t r=le16(c.context+3);if(!++r)r=1;put16(c.context+3,r);}
  void requestSnapshot(bool changed=true){if(snapshot){if(changed)snapshotAgain=true;}else {snapshot=true;cursor=0;}}
  Client::Counter* counter(Client& c,unsigned seat,unsigned type,unsigned ref){
    if(seat>=c.seats)return nullptr;
    if(type==10){if(!c.validReference(seat,10,ref))return nullptr;if(ref>=6&&ref<6+c.seats)return &c.partnerFrom[seat][ref-6];return ref==seat?&c.commander[seat]:&incoming[seat][ref];}
    return ref==255?c.trackedCounter(seat,type):nullptr;
  }
  bool begin(Client& c,uint32_t id,unsigned seats,uint32_t entropy,uint32_t now,uint16_t room=TestRoom,int life=40,bool passing=true,uint32_t roomHost=0){
    if(!id||!Client::validSeats(seats)||!room||(life!=20&&life!=30&&life!=40))return false;
    *this=Host{};c=Client{};c.id=id;c.host=coordinatorId=roomHost?roomHost:id;c.managedRoom=roomHost!=0;startingLife=c.startingLife=life;c.key=room;c.seats=seats;c.phase=Client::Joined;
    c.turnEnabled=passing;c.selected=0;c.owner[0]=id;c.stamp=uint16_t(entropy>>16);if(!c.stamp)c.stamp=1;
    put16(c.context,uint16_t(entropy)?uint16_t(entropy):1);c.context[2]=1;put16(c.context+3,1);serial=uint16_t(entropy^id);
    for(unsigned i=0;i<seats;++i){c.life[i]=life;c.known[i]=c.lifeReady[i]=true;lastCommanderRef[i]=i;
      c.seedCounter(i,0,255,0);c.seedCounter(i,10,i,0);
      for(unsigned n=0;n<Client::CoreExtras;++n)c.seedCounter(i,Client::extraType(n),255,0);
      for(unsigned source=0;source<seats;++source){incoming[i][source].known=true;incoming[i][source].reference=source;c.seedCounter(i,10,source+6,0);}
      names[i][0]='S';names[i][1]='e';names[i][2]='a';names[i][3]='t';names[i][4]=' ';names[i][5]='1'+i;nameLength[i]=6;
    }
    const char own[]="Didget";for(unsigned i=0;i<6;++i)names[0][i]=own[i];
    uint32_t random=entropy^id^now^0x9e3779b9u;for(auto& b:uuid){random^=random<<13;random^=random>>17;random^=random<<5;b=random;}
    for(unsigned i=0;i<16;++i)c.roomUuid[i]=uuid[i];c.uuidKnown=true;c.uuidParts=15;
    running=true;lastAnnounce=now-1000;lastTimer=now-500;lastEmit=now-20;requestSnapshot();return true;
  }
  void exportState(Client& c)const{for(unsigned t=0;t<c.seats;++t)for(unsigned source=0;source<c.seats;++source)if(source!=t)c.commanderFrom[t][source]=incoming[t][source];for(unsigned t=0;t<c.seats;++t){for(unsigned i=0;i<16;++i)c.seatNames[t][i]=names[t][i];for(unsigned i=0;i<28;++i)c.seatDecks[t][i]=decks[t][i];}c.turnNumber=turnNumber;c.turnRevision=turnRevision;}
  bool promote(Client& c,uint32_t now){
    if(!c.backupReady())return false;
    *this=Host{};coordinatorId=c.host;startingLife=c.startingLife;turnNumber=c.turnNumber;turnRevision=c.turnRevision;
    startedAt=now-(c.elapsedMs+uint32_t(now-c.elapsedAt));
    for(unsigned i=0;i<16;++i)uuid[i]=c.roomUuid[i];
    unsigned peerAt=0;for(unsigned t=0;t<c.seats;++t){
      for(unsigned source=0;source<c.seats;++source)incoming[t][source]=source==t?c.commander[t]:c.commanderFrom[t][source];
      for(unsigned i=0;i<16;++i){names[t][i]=c.seatNames[t][i];if(names[t][i])nameLength[t]=i+1;}names[t][15]=0;if(nameLength[t]>15)nameLength[t]=15;
      for(unsigned i=0;i<28;++i){decks[t][i]=c.seatDecks[t][i];if(decks[t][i])deckLength[t]=i+1;}decks[t][27]=0;if(deckLength[t]>27)deckLength[t]=27;
      if(c.owner[t]!=c.id&&peerAt<3){peers[peerAt].id=c.owner[t];peers[peerAt].seen=c.peerSeen[t];++peerAt;}
    }
    c.count=c.head=c.tail=0;c.turnPending=false;c.turnSettingPending=false;c.recovering=false;c.continuityReady=false;for(unsigned i=0;i<c.seats;++i)c.lifeReady[i]=c.known[i];c.hostMissing=false;c.lastHost=now;
    c.observeRevision(turnRevision);
    // Fresh absolute revisions fence queued pre-failover writes; promotion does not apply damage again.
    for(unsigned t=0;t<c.seats;++t){c.revision[t]=c.nextRevision();c.poison[t].revision=c.nextRevision();c.commander[t].revision=c.nextRevision();for(unsigned source=0;source<c.seats;++source){if(source!=t)incoming[t][source].revision=c.nextRevision();c.partnerFrom[t][source].revision=c.nextRevision();}for(unsigned i=0;i<Client::ExtraCount;++i)c.extraFor(t,i).revision=c.nextRevision();}
    turnRevision=c.nextRevision();c.turnRevision=turnRevision;
    running=true;lastAnnounce=now-1000;lastTimer=now-500;lastEmit=now-20;turnNotifyPending=c.turnEnabled;requestSnapshot();return true;
  }
  bool canStart(const Client& c,uint32_t now)const{
    if(!running||c.started)return false;
    // Unclaimed seats are allowed (tracked without a device, as on Soul Dial);
    // every claimed peer seat must be live and at least one peer must be seated.
    unsigned seated=0;
    for(unsigned i=1;i<c.seats;++i){if(!c.owner[i])continue;bool live=false;for(const auto& p:peers)if(p.id==c.owner[i]&&uint32_t(now-p.seen)<12000)live=true;if(!live)return false;++seated;}
    return seated>0;
  }
  Packet roomEvent(Client& c,unsigned flags){Packet p=base(c,12,flags);p.body[0]=c.seats;
    if(flags==4){p.body[1]=c.activePlayer;p.body[2]=freeSeats(c);}
    else {p.body[1]=mode(c);p.body[2]=freeSeats(c);p.body[3]=c.activePlayer;}return p;}
  bool start(Client& c,uint32_t now){
    if(!canStart(c,now)||c.count>=8)return false;c.started=true;c.turnKnown=true;c.activePlayer=0;startedAt=now;
    turnRevision=c.nextRevision();c.turnSettingRevision=c.turnConfigRevision=turnRevision;revision(c);c.queue(roomEvent(c,7));requestSnapshot();return true;
  }
  // 674f32b9 beacons carry the room state hash (same fold as the snapshot
  // completion): HEARTBEAT body3-4 = hash, HOST_ANNOUNCE body6 = hash lo^hi.
  // Native joiners compare it with their own copy to decide on a resync.
  Packet announce(Client& c,uint32_t now){Packet p=base(c,c.started?7:2,128);
    p.body[0]=c.seats;p.body[1]=c.activePlayer;p.body[2]=ownedMask(c,wireId(c));
    const uint16_t hash=stateHash(c);
    if(!c.started){p.body[3]=freeSeats(c);unsigned n=0;for(const auto& q:peers)n+=q.id&&uint32_t(now-q.seen)<12000;p.body[4]=n;p.body[6]=uint8_t(hash^(hash>>8));}
    else put16(p.body+3,hash);
    p.body[5]=mode(c)|(freeSeats(c)?128:0);return p;
  }
  Packet timer(Client& c,uint32_t now){Packet p=base(c,15);p.body[0]=c.seats;p.body[1]=c.activePlayer;
    p.body[2]=2;put32(p.body+3,uint32_t(now-startedAt));return p;}
  Packet turnCommit(Client& c){Packet p=base(c,17,20);p.body[0]=c.activePlayer;p.body[1]=1;
    put16(p.body+3,turnRevision);put16(p.body+5,c.activePlayer);put16(p.body+7,uint16_t(turnNumber));put16(p.context+3,uint16_t(turnNumber>>16));return p;}
  bool queueTurn(Client& c){
    // Keep at most one pending authoritative turn; replace an obsolete queued
    // tuple in place rather than letting snapshots starve a lost confirmation.
    const Packet latest=turnCommit(c);
    for(unsigned n=0;n<c.count;++n){auto& queued=c.outgoing[(c.tail+n)%8];
      if(queued.senderId==wireId(c)&&queued.type==17&&(queued.flags&7)==4){queued=latest;return true;}
    }return c.queue(latest);
  }
  void notifyTurn(Client& c,uint32_t now){
    if(!turnNotifyPending||!queueTurn(c))return;
    if(c.count<=5){c.queue(roomEvent(c,4));c.queue(timer(c,now));}
    turnNotifyPending=false;
  }
  void repairTurn(Client& c,uint16_t observed,uint32_t now){
    // An admitted peer can reassert the SAME turn with a newer domain clock.
    // Learn that clock even when its tuple is stale; otherwise our next pass
    // can be older than the peer's current record and never take effect.
    c.observeRevision(observed);
    const bool newer=!turnRevision||int16_t(observed-turnRevision)>=0;
    if(newer)turnRevision=c.nextRevision();
    if(newer||!lastTurnRepair||uint32_t(now-lastTurnRepair)>=500){
      lastTurnRepair=now;turnNotifyPending=true;notifyTurn(c,now);
    }
  }
  bool pass(Client& c,uint32_t now){
    if(!running||!c.started||!c.turnEnabled)return false;
    c.activePlayer=(c.activePlayer+1)%c.seats;
    // Native 42027fe0/42262c98 increments only across the first-player
    // boundary. A middle-seat handoff keeps the same native round count.
    if(!c.activePlayer&&turnNumber<4095)++turnNumber;c.turnKnown=true;c.turnPending=false;revision(c);
    if(c.extraFor(0,0).value){c.extraFor(0,0).value=0;c.extraFor(0,0).revision=c.nextRevision();}
    turnRevision=c.nextRevision();turnNotifyPending=true;notifyTurn(c,now);requestSnapshot();return true;
  }
  Packet turnSetting(Client& c){Packet p=base(c,17,22);p.body[0]=c.activePlayer;p.body[1]=c.turnEnabled?1:65;put16(p.body+3,c.turnSettingRevision);return p;}
  bool queueSetting(Client& c){const Packet latest=turnSetting(c);for(unsigned n=0;n<c.count;++n){auto& p=c.outgoing[(c.tail+n)%8];if(p.senderId==c.id&&p.type==17&&(p.flags&7)==6){p=latest;return true;}}return c.queue(latest);}
  bool setTurnPassing(Client& c,bool enabled,unsigned actor,uint32_t now,uint16_t observed=0){
    if(!running||!c.started||actor>=c.seats||!c.owner[actor])return false;
    c.observeRevision(observed);
    if(enabled==c.turnEnabled){if(observed)c.turnSettingRevision=observed;return false;}
    c.turnEnabled=enabled;c.turnPending=false;c.turnSettingPending=false;
    c.turnSettingRevision=c.nextRevision();c.turnConfigRevision=c.turnSettingRevision;
    put16(c.context+3,c.turnConfigRevision); // keep native room versions >= config floor
    if(enabled){c.activePlayer=actor;c.turnOriginSeat=actor;turnNumber=1;c.turnKnown=true;
      if(c.extraFor(0,0).value){c.extraFor(0,0).value=0;c.extraFor(0,0).revision=c.nextRevision();}}
    turnRevision=c.nextRevision();queueSetting(c);c.queue(timerConfig(c));turnNotifyPending=true;notifyTurn(c,now);requestSnapshot();return true;
  }
  bool acknowledge(Client& c,uint32_t recipient){
    Packet p=base(c,4,128);p.body[0]=c.seats;p.body[1]=c.activePlayer;p.body[2]=ownedMask(c,recipient);
    put32(p.body+3,recipient);p.body[7]=mode(c);return c.queue(p);
  }
  bool reject(Client& c,uint32_t recipient){Packet p=base(c,14);p.body[0]=c.seats;p.body[1]=c.activePlayer;put32(p.body+3,recipient);p.body[7]=1;return c.queue(p);}
  // A 674f32b9 joiner keeps its room revision (context 3-4) across rejoins and
  // drops every FULL_STATE (type 5, incl. the 'F' completion) whose revision is
  // older than its own: it then spins on "Connected to lobby". Keep the room
  // revision strictly above any revision a joiner or admitted peer reports.
  bool followRevision(Client& c,const Packet& p){
    const uint16_t theirs=le16(p.context+3),ours=le16(c.context+3);
    if(!theirs||int16_t(theirs-ours)<=0)return false;
    uint16_t next=theirs+1;if(!next)next=1;put16(c.context+3,next);return true;
  }
  bool sameEpoch(const Client& c,const Packet& p)const{return p.context[0]==c.context[0]&&p.context[1]==c.context[1]&&p.context[2]==c.context[2];}
  bool ackQueued(const Client& c,const Packet& p)const{
    for(unsigned n=0;n<c.count;++n){const auto& q=c.outgoing[(c.tail+n)%8];
      if(q.type!=17||q.flags!=p.flags)continue;
      bool same=true;for(unsigned i=0;i<7;++i)if(q.body[i]!=p.body[i])same=false;
      if(same)return true;
    }return false;
  }
  bool setPartner(Client& c,unsigned source,bool enabled){
    if(!running||source>=c.seats||c.count>5)return false;
    c.commanderCount[source]=enabled?2:1;Packet p=base(c,12,8);p.body[0]=source;p.body[1]=c.commanderCount[source];
    revision(c);for(unsigned i=0;i<5;++i)p.context[i]=c.context[i];c.queue(p);c.queue(p);requestSnapshot();return true;
  }
  // Local host controls can edit any assigned seat; never change its owner.
  bool edit(Client& c,unsigned seat,unsigned type,unsigned ref,int delta,bool coupled=true){
    if(!running||!c.started||seat>=c.seats||!delta||c.count>=8)return false;
    auto* tracked=type==254?nullptr:counter(c,seat,type,ref);
    if(type!=254&&!tracked)return false;
    const int previous=type==254?c.life[seat]:tracked->value,next=previous+delta;
    const int life=type==10&&coupled?c.life[seat]-delta:type==254?next:c.life[seat];
    if(next<(type==254?-999:0)||next>999||life<-999||life>999)return false;
    if(type!=254&&Client::toggleType(type)&&next>1)return false;
    const uint16_t rev=c.nextRevision();Packet p=base(c,17,type==254?1:type==10&&coupled?130:Client::sharedType(type)?3:2);
    p.body[0]=seat;p.body[1]=type==254?0:type;p.body[2]=type==254?0:ref;
    put16(p.body+3,rev);put16(p.body+5,uint16_t(next));put16(p.body+7,uint16_t(previous));
    if(!c.queue(p))return false;
    if(type==254){c.life[seat]=next;c.revision[seat]=rev;}
    else {tracked->value=next;tracked->revision=rev;tracked->known=true;if(type==10){lastCommanderRef[seat]=ref;c.life[seat]=life;c.revision[seat]=rev;}}
    revision(c);requestSnapshot();return true;
  }
  bool receive(Client& c,const Packet& p,uint32_t now,Reconcile* r=nullptr){
    if(!running||!p.senderId||p.senderId==c.id||p.senderId==wireId(c)||p.sessionKey!=c.key||p.type==33)return false;
    Peer* who=peer(p.senderId);
    if(p.type==3){
      // Zero context is a normal fresh code-based join. A nonzero context must
      // match this room; another room with the same code cannot silently rejoin.
      const bool empty=!p.context[0]&&!p.context[1]&&!p.context[2];
      if((p.flags&20)||(!empty&&!sameEpoch(c,p))||p.body[0]<1||p.body[0]>6)return false;
      if(!who){if(c.started||!freeSeats(c)){reject(c,p.senderId);return false;}for(auto& candidate:peers)if(!candidate.id){who=&candidate;break;}}
      if(!who){reject(c,p.senderId);return false;}
      if(c.count==8)return false;
      who->id=p.senderId;who->seen=now;followRevision(c,p);acknowledge(c,p.senderId);if(c.started&&ownedMask(c,p.senderId))who->recoveryCursor=0;requestSnapshot(false);return true;
    }
    if(!who||!sameEpoch(c,p))return false;
    if(followRevision(c,p))requestSnapshot();
    // Fixed-stamp message families must match this game before renewing a peer.
    if(p.type<=30&&((0x7f1fbd60u>>p.type)&1)&&p.sequence!=c.stamp)return false;
    who->seen=now;
    if(p.type==24&&p.flags==1){who->caps=le16(p.body+5);return true;}
    if(p.type==1||p.type==24)return true;
    if(p.type==12&&p.flags==8){if(p.body[0]>=c.seats||(p.body[1]!=1&&p.body[1]!=2)||!ownedMask(c,p.senderId))return false;for(unsigned i=2;i<9;++i)if(p.body[i])return false;return setPartner(c,p.body[0],p.body[1]==2);}
    if(p.type==8){ // An explicit client departure frees a lobby seat only.
      if(!c.started){for(unsigned i=1;i<c.seats;++i)if(c.owner[i]==p.senderId)c.owner[i]=0;*who=Peer{};revision(c);requestSnapshot();}
      return true;
    }
    if(p.type==12&&p.flags==1){
      const unsigned seat=p.body[0];if(c.started||seat>=c.seats||seat==0||(c.owner[seat]&&c.owner[seat]!=p.senderId))return false;
      // A native Soul Dial "quick add" claims another seat for a local player
      // and keeps its own (one device, several seats); a Didget/library peer's
      // second claim in the lobby is a seat move. Leaving frees all its seats.
      if(!(who->caps&~LibraryCaps))for(unsigned i=1;i<c.seats;++i)if(c.owner[i]==p.senderId)c.owner[i]=0;
      c.owner[seat]=p.senderId;revision(c);requestSnapshot();return true;
    }
    if(p.type==13&&((p.flags&15)==1||(p.flags&15)==2)){
      const unsigned seat=p.body[0],len=p.body[1],part=p.flags>>4;const bool deck=(p.flags&15)==2;
      if(seat>=c.seats||c.owner[seat]!=p.senderId||len>(deck?27u:15u)||part>(deck?5u:2u))return false;
      char* text=deck?decks[seat]:names[seat];uint8_t& length=deck?deckLength[seat]:nameLength[seat];bool changed=false;
      if(!part&&length!=len){for(unsigned i=0;i<(deck?28u:29u);++i)text[i]=0;length=len;changed=true;}
      if(length!=len)return false;
      for(unsigned i=0;i<5&&part*5+i<len;++i)if(text[part*5+i]!=char(p.body[2+i])){text[part*5+i]=char(p.body[2+i]);changed=true;}
      if(changed){revision(c);requestSnapshot();}return true;
    }
    if(p.type==9||p.type==19){if(!who->lastSync||uint32_t(now-who->lastSync)>=1000){who->lastSync=now;requestSnapshot(false);}return true;}
    if(!c.started)return false;
    if(p.type==11&&p.flags==32){
      if(!c.turnEnabled)return false;
      // A seated peer passes its own turn, or the turn of a seat nobody holds.
      if(!ownedMask(c,p.senderId)||((ownedMask(c,p.senderId)&(1u<<c.activePlayer))==0&&c.owner[c.activePlayer])||le16(p.body+3)!=1||
         p.body[0]!=c.seats||p.body[1]!=c.activePlayer||(who->passed&&int16_t(le16(p.context+3)-who->lastPassRevision)<=0))return false;
      // The legacy suffix is the request clock. Confirm ABOVE it so native
      // peers do not discard a valid Didget pass as an older global record.
      c.observeRevision(le16(p.context+3));
      if(!pass(c,now))return false;who->passed=true;who->lastPass=now;who->lastPassRevision=le16(p.context+3);return true;
    }
    if(p.type==11&&p.flags==16){
      const unsigned seat=p.body[4],type=p.body[3],ref=p.body[2];
      if(seat>=c.seats||!counter(c,seat,type,ref)||le16(p.body+5)||le16(p.body+7))return false;
      requestSnapshot();return true; // Existing known zero/nonzero baselines; never write zero.
    }
    // 674f32b9 joiners broadcast a DOMAIN_DIGEST about every 12 s: one frame per
    // value they have touched, flags 0x10|kind (1 life, 2 counter, 3 shared),
    // body seat, type, ref, revision, value, then the room term.
    if(p.type==18)return r&&(p.flags&0xf8)==0x10&&digest(c,*r,*who,p,now);
    if(p.type!=16&&p.type!=17)return false;
    const unsigned kind=p.flags&7,seat=p.body[0];const uint16_t rev=le16(p.body+3);
    if(seat>=c.seats||!rev||(p.flags&8))return false;
    if(kind==6){
      if((p.body[1]!=1&&p.body[1]!=65)||p.body[2]||le16(p.body+5)||le16(p.body+7)||!ownedMask(c,p.senderId)||
         (c.turnSettingRevision&&int16_t(rev-c.turnSettingRevision)<=0))return false;
      unsigned actor=0;for(unsigned i=0;i<c.seats;++i)if(c.owner[i]==p.senderId)actor=i;
      // A native peer repeats this setting about every 5 s with its active seat at body 0.
      if(r&&(p.body[1]==1)==c.turnEnabled&&c.turnEnabled)turnView(c,*r,*who,p.body[0],now);
      return setTurnPassing(c,p.body[1]==1,actor,now,rev);
    }
    if(kind==4){
      if(!c.turnEnabled){repairTurn(c,rev,now);return false;}
      // Native sender 0x4207eb04: turn count is body7 LOW + context3 HIGH.
      // This suffix is not a room revision; direction is body1, running flag4.
      const unsigned active=le16(p.body+5);const uint32_t turn=le16(p.body+7)|(uint32_t(le16(p.context+3))<<16);
      // The next seat may have no device: a Soul Dial table keeps deviceless
      // players in turn order, and a Dial passes to them like to any seat.
      if(p.body[1]>1||p.body[2]||active!=seat||!turn||turn>4095||
         !ownedMask(c,p.senderId))return false;
      const uint32_t current=Client::tableTurnCount(turnNumber,c.activePlayer,c.seats);
      const uint32_t proposed=Client::tableTurnCount(turn,active,c.seats);
      // Soul Dial turn control belongs to the table: any assigned peer can
      // pass, not just the device owning the active seat. The forward tuple
      // is the idempotency key even when peer clocks trail our confirmation.
      // Permit forward seat skips, but never a replay/backstep/full-cycle leap.
      if(proposed<=current||proposed-current>=c.seats){
        repairTurn(c,rev,now);return false;
      }
      // The host confirms above the sender's clock, rather than tying the
      // revision and allowing native sender-id arbitration to discard it.
      c.observeRevision(rev);turnRevision=c.nextRevision();c.activePlayer=active;c.turnKnown=true;turnNumber=turn;if(r)r->until=0;
      if(c.extraFor(0,0).value){c.extraFor(0,0).value=0;c.extraFor(0,0).revision=c.nextRevision();}
      turnNotifyPending=true;notifyTurn(c,now);revision(c);requestSnapshot();return true;
    }
    if(c.count>=8)return false;
    if(kind==3&&(!Client::sharedType(p.body[1])||p.body[2]!=255))return false;
    int value=int16_t(le16(p.body+5));if(value<-999||value>999)return false;
    Client::Counter* tracked=nullptr;
    if(kind==1){if(p.body[1]||p.body[2]||!ownedMask(c,p.senderId))return false;
    }else if(kind==2||kind==3){tracked=counter(c,seat,p.body[1],p.body[2]);if(!tracked||value<0||(Client::toggleType(p.body[1])&&value>1)||
      !ownedMask(c,p.senderId))return false;
    }else return false;
    const uint16_t storedRevision=kind==1?c.revision[seat]:tracked->revision;
    const int storedValue=kind==1?c.life[seat]:tracked->value;
    if(storedRevision&&int16_t(rev-storedRevision)<=0){
      // An exact absolute retry is not another edit. Repeat its ACK so a
      // joining Didget can recover a dropped confirmation without reapplying
      // commander/life damage or waiting for a long four-seat snapshot.
      if(rev==storedRevision&&value==storedValue&&!ackQueued(c,p)){Packet ack=base(c,17,p.flags);for(unsigned i=0;i<9;++i)ack.body[i]=p.body[i];c.queue(ack);}
      return false;
    }
    const int previous=kind==1?c.life[seat]:tracked->value;
    const int adjusted=c.life[seat]+previous-value;
    if((kind==2||kind==3)&&p.body[1]==10&&(p.flags&128)&&(adjusted<-999||adjusted>999))return false;
    // Echo the accepted domain revision. Allocating rev+1 here collides with
    // the next rotary/touch proposal sent before the first ACK reaches it.
    c.observeRevision(rev);const uint16_t committed=rev;
    if(kind==1){c.life[seat]=value;c.revision[seat]=committed;}
    else {tracked->value=value;tracked->revision=committed;tracked->known=true;tracked->reference=p.body[2];if(p.body[1]==10){lastCommanderRef[seat]=p.body[2];if(p.flags&128){c.life[seat]=adjusted;c.revision[seat]=committed;}}}
    Packet ack=base(c,17,p.flags);for(unsigned i=0;i<9;++i)ack.body[i]=p.body[i];
    put16(ack.body+3,committed);put16(ack.body+7,uint16_t(previous));c.queue(ack);revision(c);requestSnapshot();return true;
  }
  // Anti-entropy. A host that restored an older image (it restarted before saving
  // its last edits) is behind its peers, which ignore its older revisions. Each
  // value takes the peer majority (ties: newest revision), unless ours is newer
  // than every report. If peers disagree, it is re-sent under a fresh revision so
  // the minority converges too. Never a full snapshot (a Dial restarts its game
  // screen on that burst mid-game).
  static bool newer(uint16_t a,uint16_t b){return !b||int16_t(a-b)>0;}
  bool digest(Client& c,Reconcile& r,const Peer& from,const Packet& p,uint32_t now){
    const unsigned kind=p.flags&7;if(kind<1||kind>3)return false;
    const unsigned seat=p.body[0],type=kind==1?254:p.body[1],ref=kind==1?255:p.body[2];
    const uint16_t rev=le16(p.body+3);const int value=int16_t(le16(p.body+5));
    if(!rev||seat>=c.seats||value<-999||value>999||(kind==1&&(p.body[1]||p.body[2])))return false;
    Client::Counter* tracked=nullptr;
    if(kind!=1){if(kind==3&&(!Client::sharedType(type)||ref!=255))return false;
      tracked=counter(c,seat,type,ref);if(!tracked||value<0||(Client::toggleType(type)&&value>1))return false;}
    Reconcile::Report* slot=nullptr;Reconcile::Report* spare=&r.reports[0];
    for(auto& x:r.reports){
      if(x.peer==from.id&&x.seat==seat&&x.type==type&&x.ref==ref){slot=&x;break;}
      if(!x.peer||uint32_t(now-x.at)>uint32_t(now-spare->at))spare=&x;
    }
    if(!slot){slot=spare;slot->peer=from.id;slot->seat=seat;slot->type=type;slot->ref=ref;}
    slot->at=now;slot->revision=rev;slot->value=int16_t(value);
    // Votes: each peer's latest report on this value within 30 s.
    int bestValue=value;uint16_t bestRevision=rev,newest=rev;unsigned bestVotes=0,reporting=0;bool agree=true;
    for(const auto& a:r.reports){
      if(!a.peer||a.seat!=seat||a.type!=type||a.ref!=ref||uint32_t(now-a.at)>30000||!admitted(a.peer))continue;
      ++reporting;if(a.value!=value)agree=false;if(newer(a.revision,newest))newest=a.revision;
      unsigned votes=0;uint16_t top=a.revision;
      for(const auto& b:r.reports)if(b.peer&&b.seat==seat&&b.type==type&&b.ref==ref&&uint32_t(now-b.at)<=30000&&admitted(b.peer)&&b.value==a.value){++votes;if(newer(b.revision,top))top=b.revision;}
      if(votes>bestVotes||(votes==bestVotes&&newer(top,bestRevision))){bestVotes=votes;bestValue=a.value;bestRevision=top;}
    }
    if(!reporting)return false;
    const uint16_t ours=kind==1?c.revision[seat]:tracked->revision;const int held=kind==1?c.life[seat]:tracked->value;
    // Our own value stands only while it is newer than every report.
    if(bestValue==held||(ours&&int16_t(ours-newest)>0))return false;
    c.observeRevision(newest);const uint16_t adopted=agree?bestRevision:c.nextRevision();
    if(kind==1){c.life[seat]=int16_t(bestValue);c.revision[seat]=adopted;c.known[seat]=c.lifeReady[seat]=true;}
    else {tracked->value=bestValue;tracked->revision=adopted;tracked->known=true;tracked->reference=uint8_t(ref);}
    if(!agree&&c.count<8){Packet q=base(c,20,kind);q.body[0]=kind==3?0:seat;q.body[1]=kind==1?0:type;q.body[2]=kind==1?0:ref;
      put16(q.body+3,adopted);put16(q.body+5,uint16_t(bestValue));c.queue(q);}
    revision(c);return true;
  }
  // An exact repeat of a seat's committed life (same revision and value) is not
  // an edit. A Soul Dial that receives a host commit while its copy of the room
  // differs starts sending DOMAIN_DIGESTs; after a restore that is how the host
  // asks its peers for what it missed. Peers with a newer revision ignore it.
  bool retryLife(Client& c,unsigned seat){
    if(!running||!c.started||seat>=c.seats||!c.revision[seat]||c.count>=8)return false;
    Packet p=base(c,17,1);p.body[0]=seat;put16(p.body+3,c.revision[seat]);
    put16(p.body+5,uint16_t(c.life[seat]));put16(p.body+7,uint16_t(c.life[seat]));return c.queue(p);
  }
  // After a restore, a turn the peers saw but this host lost: move forward to
  // the seat a majority of peers report, once, inside the reconcile window and
  // before any new pass. Never backwards; crossing seat 0 starts a new round.
  bool turnView(Client& c,Reconcile& r,const Peer& from,unsigned seat,uint32_t now){
    if(seat>=c.seats)return false;
    Reconcile::TurnView* slot=nullptr;for(auto& v:r.turnViews)if(v.peer==from.id){slot=&v;break;}
    if(!slot)for(auto& v:r.turnViews)if(!v.peer||!admitted(v.peer)){slot=&v;break;}
    if(!slot)return false;slot->peer=from.id;slot->seat=uint8_t(seat);slot->at=now;
    if(!r.until||int32_t(now-r.until)>0||!c.started||!c.turnKnown||seat==c.activePlayer)return false;
    unsigned fresh=0,votes=0;for(const auto& v:r.turnViews)if(v.peer&&admitted(v.peer)&&uint32_t(now-v.at)<=8000){++fresh;votes+=v.seat==seat;}
    if(votes*2<=fresh)return false;
    if(seat<c.activePlayer&&turnNumber<4095)++turnNumber;
    c.activePlayer=seat;c.turnKnown=true;c.turnPending=false;r.until=0;
    if(c.extraFor(0,0).value){c.extraFor(0,0).value=0;c.extraFor(0,0).revision=c.nextRevision();}
    turnRevision=c.nextRevision();turnNotifyPending=true;notifyTurn(c,now);revision(c);return true;
  }
  // v5 snapshots finish with F + the folded FNV room checksum. Without this
  // transaction terminator the native guest stays on "Connected to lobby".
  static void hashByte(uint32_t& hash,unsigned value){hash=(hash^uint8_t(value))*0x01000193u;}
  static void hashNumber(uint32_t& hash,uint32_t value,unsigned bytes){for(unsigned i=0;i<bytes;++i)hashByte(hash,value>>(8*i));}
  static void hashText(uint32_t& hash,const char* text,unsigned limit){unsigned n=0;while(n<limit&&text[n])++n;hashNumber(hash,n,2);for(unsigned i=0;i<n;++i)hashByte(hash,uint8_t(text[i]));}
  uint16_t stateHash(Client& c){
    uint32_t hash=0x811c9dc5u;hashByte(hash,c.seats);hashByte(hash,c.activePlayer);hashNumber(hash,turnNumber,4);
    hashByte(hash,mode(c));hashByte(hash,0);hashNumber(hash,startingLife,2);hashByte(hash,0);hashByte(hash,0);
    // Turn Tracking is game15f3 (native setting callback4212f8bc),
    // inverted packed bit10. Timer mode alone does not enable it.
    if(c.started){hashNumber(hash,10,2);hashByte(hash,1);hashByte(hash,0);hashByte(hash,0);hashByte(hash,c.turnEnabled?1:0);}
    for(unsigned seat=0;seat<c.seats;++seat){
      hashNumber(hash,uint16_t(c.life[seat]),2);hashNumber(hash,0,4);hashByte(hash,c.commanderCount[seat]);hashNumber(hash,c.owner[seat],4);
      if(c.owner[seat]){hashText(hash,names[seat],15);hashText(hash,decks[seat],27);}
      // The native seat list: the core set once started, then every optional
      // counter someone added. Entries are summed, so order does not matter.
      const unsigned core=c.started?10+2*c.seats:0;unsigned total=core;
      if(c.started)for(unsigned n=Client::CoreExtras;n<Client::ExtraCount;++n)total+=c.extraFor(seat,n).known;
      hashByte(hash,total);uint32_t sum=0;
      for(unsigned i=0;i<core+Client::ExtraCount-Client::CoreExtras;++i){
        const unsigned type=i>=core?Client::extraType(Client::CoreExtras+i-core):i==0?0:i==1?1:i==2?2:i==3?20:i<10?i+7:10,ref=type==10?(i-10<c.seats?i-10:i-10-c.seats+6):255;
        const auto* found=counter(c,seat,type,ref);if(i>=core&&(!c.started||!found->known))continue;uint32_t counterHash=0x811c9dc5u;
        hashByte(counterHash,type);hashByte(counterHash,ref);hashNumber(counterHash,uint16_t(found->value),2);
        hashByte(counterHash,found->value?1:0);hashByte(counterHash,Client::typeMode(type));sum+=counterHash;
      }hashNumber(hash,sum,4);
    }const uint16_t folded=uint16_t(hash)^uint16_t(hash>>16);return folded?folded:1;
  }
  Packet timerConfig(Client& c){Packet p=base(c,15);p.body[0]=c.seats;p.body[1]=c.activePlayer;put16(p.body+3,10);put16(p.body+5,c.turnEnabled?0x001:0x401);put16(p.body+7,0xd100|c.turnOriginSeat);put16(p.context+3,c.turnConfigRevision?c.turnConfigRevision:1);return p;}
  Packet finished(Client& c){Packet p=base(c,5,72);p.body[0]=c.seats;p.body[1]=c.activePlayer;p.body[2]='F';put16(p.body+3,le16(c.context+3));put16(p.body+5,uint16_t(turnNumber));put16(p.body+7,stateHash(c));return p;}
  // Cursor emits a complete transaction; changed state restarts before F, while
  // duplicate read-only resync requests cannot endlessly postpone completion.
  bool emitSnapshot(Client& c,uint32_t now){
    if(!snapshot||c.count>=4)return false;
    constexpr unsigned optional=Client::ExtraCount-Client::CoreExtras;
    const unsigned perSeat=c.started?35+4*c.seats+2*optional:15;
    const unsigned tail=7+c.seats*perSeat,end=tail+5;Packet p{};const unsigned at=cursor;
    if(at==0)p=roomEvent(c,4);
    else if(at==1)p=roomEvent(c,5);
    else if(at==2){p=base(c,5,8);p.body[0]=c.seats;p.body[1]=c.activePlayer;p.body[2]='S';put16(p.body+3,startingLife);put16(p.body+5,uint16_t(turnNumber));}
    else if(at==3){p=base(c,23);p.body[0]=c.seats;p.body[1]=6;const char text[]="Didget";for(unsigned i=0;i<6;++i)p.body[2+i]=text[i];}
    else if(at==4){p=base(c,12,11);p.body[0]=c.seats;p.body[3]=1;p.body[4]=128;}
    else if(at==5){if(!c.started){++cursor;return true;}p=timerConfig(c);}
    else if(at==6){if(!c.started){++cursor;return true;}p=timer(c,now);}
    else if(at==end-1){
      if(snapshotAgain){snapshotAgain=false;cursor=0;return true;}p=finished(c);
    }else if(at>=tail){p=base(c,27,at-tail);for(unsigned i=0;i<4;++i)p.body[3+i]=uuid[(at-tail)*4+i];}
    else {
      const unsigned seat=(at-7)/perSeat,item=(at-7)%perSeat;
      if(item==0){p=base(c,12,6);p.body[0]=seat;p.body[1]='D';p.body[2]='i';put32(p.body+3,c.owner[seat]);}
      else if(item==1){p=base(c,5,16);p.body[0]=c.seats;p.body[1]=seat;p.body[2]=ownedMask(c,c.owner[seat]);put32(p.body+3,c.owner[seat]);}
      else if(item==2){p=base(c,12,9);p.body[0]=seat;} // Explicit legacy per-player auxiliary total 0.
      else if(item==3){p=base(c,12,8);p.body[0]=seat;p.body[1]=c.commanderCount[seat];} // Native commander count (Has Partner).
      else if(item==4){p=base(c,5);p.body[0]=c.seats;p.body[1]=c.activePlayer;p.body[3]=seat;put16(p.body+5,uint16_t(c.life[seat]));}
      else if(item==5){p=base(c,20,1);p.body[0]=seat;put16(p.body+3,c.revision[seat]);put16(p.body+5,uint16_t(c.life[seat]));}
      else if(item<15){const bool deck=item>=9;const unsigned part=deck?item-9:item-6;
        p=base(c,13,uint8_t((deck?2:1)|(part<<4)));p.body[0]=seat;p.body[1]=deck?deckLength[seat]:nameLength[seat];
        for(unsigned i=0;i<5&&part*5+i<p.body[1];++i)p.body[2+i]=deck?decks[seat][part*5+i]:names[seat][part*5+i];
      }else {
        const unsigned which=(item-15)/2,core=10+2*c.seats;const bool legacy=((item-15)%2)==0;
        const unsigned type=which>=core?Client::extraType(Client::CoreExtras+which-core):which==0?0:which==1?1:which==2?2:which==3?20:which<10?which+7:10,ref=type==10?(which-10<c.seats?which-10:which-10-c.seats+6):255;
        const auto* found=counter(c,seat,type,ref);
        // Optional counters nobody added are absent, not zero; shared ones go once.
        if(which>=core&&(!found->known||(Client::sharedType(type)&&seat))){++cursor;return emitSnapshot(c,now);}
        if(legacy){p=base(c,10,found->value?32:0);p.body[2]=ref;p.body[3]=type;p.body[4]=seat;put16(p.body+5,uint16_t(found->value));}
        else {p=base(c,20,Client::sharedType(type)?3:2);p.body[0]=Client::sharedType(type)?0:seat;p.body[1]=type;p.body[2]=ref;put16(p.body+3,found->revision);put16(p.body+5,uint16_t(found->value));}
      }
    }
    if(!c.queue(p))return false;if(++cursor>=end){snapshot=false;cursor=0;}return true;
  }
  // Bounded rejoin seed: prioritize every seat's owner/life, the reconnecting
  // player's counters, and the versioned turn before the long art/name snapshot.
  bool emitRecovery(Client& c,uint32_t now=0){
    if(!c.started||c.count>=4)return false;
    for(auto& peer:peers){if(peer.recoveryCursor==255)continue;
      unsigned own=c.seats;for(unsigned i=0;i<c.seats;++i)if(c.owner[i]==peer.id)own=i;
      if(own==c.seats){peer.recoveryCursor=255;continue;}
      unsigned step=peer.recoveryCursor,at=step?step-1:0;Packet p{};
      if(!step)p=timer(c,now?now:startedAt);
      else if(at<3*c.seats){unsigned seat=at/3;
        if(!(at%3)){p=base(c,12,6);p.body[0]=seat;put32(p.body+3,c.owner[seat]);}
        else if(at%3==1){p=base(c,12,8);p.body[0]=seat;p.body[1]=c.commanderCount[seat];}
        else {p=base(c,20,1);p.body[0]=seat;put16(p.body+3,c.revision[seat]);put16(p.body+5,uint16_t(c.life[seat]));}
      }else if(at<5*c.seats+10){unsigned item=at-3*c.seats;
        unsigned type=item==0?0:item<=2*c.seats?10:Client::extraType(item-2*c.seats-1);
        unsigned ref=type==10?(item-1<c.seats?item-1:item-1-c.seats+6):255;const auto* value=counter(c,own,type,ref);
        p=base(c,20,type==20?3:2);p.body[0]=type==20?0:own;p.body[1]=type;p.body[2]=ref;
        put16(p.body+3,value->revision);put16(p.body+5,uint16_t(value->value));
      }else if(at==5*c.seats+10){p=base(c,5,8);p.body[0]=c.seats;p.body[1]=c.activePlayer;p.body[2]='S';put16(p.body+3,startingLife);put16(p.body+5,uint16_t(turnNumber));}
      else if(at==5*c.seats+11)p=timerConfig(c);else p=turnCommit(c);
      if(!c.queue(p))return false;
      peer.recoveryCursor=step>=5*c.seats+13?255:step+1;return true;
    }return false;
  }
  void tick(Client& c,uint32_t now){
    if(!running)return;
    notifyTurn(c,now);
    if(emitRecovery(c,now))return;
    if(c.count<4&&uint32_t(now-lastAnnounce)>=1000){if(c.queue(announce(c,now)))lastAnnounce=now;}
    // Repeat the identical authoritative tuple/revision. A lost change packet
    // can then recover without inventing another turn or resetting Storm.
    if(c.started&&uint32_t(now-lastTimer)>=500&&(!turnRevision||queueTurn(c))){if(c.count<8)c.queue(timerConfig(c));if(c.count<8)c.queue(timer(c,now));lastTimer=now;}
    if(uint32_t(now-lastEmit)>=20&&emitSnapshot(c,now))lastEmit=now;
  }
};
}
