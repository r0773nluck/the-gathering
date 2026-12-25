// SPDX-License-Identifier: MIT
#pragma once
#include "SoulDialProtocol.h"

// Experimental two-to-four-seat client. Independent implementation; no radio or UI here.
namespace SoulDialProtocol {
struct Client {
  static constexpr unsigned MaxSeats=4,CoreExtras=9,ExtraCount=19;
  static bool validSeats(unsigned n){return n>=2&&n<=MaxSeats;}
  // Native rounds increment when the sequence crosses seat zero. Convert the
  // default mixed-room order into the table-wide turn ordinal for Didget UI.
  static uint32_t tableTurnCount(uint32_t round,unsigned seat,unsigned n){
    if(!round||!validSeats(n)||seat>=n)return 0;
    const uint32_t offset=seat+1;
    return round-1>(0xffffffffu-offset)/n?0xffffffffu:(round-1)*n+offset;
  }
  // Normal numeric types independently mapped from the owner's counter descriptors.
  // Core (every seat has them once a game starts): Storm20, Energy1,
  // Experience2; W/U/B/R/G/C mana11..16. Optional (674f32b9 descriptor table;
  // a seat only has one after someone adds it): Treasure3, Radiation4,
  // Monarch5, Initiative6, Ascend7, Day/Night8, Commander tax9, Shield17,
  // K.O18, Food21. Storm and Day/Night are shared (held on seat 0).
  static constexpr uint8_t OptionalTypes[ExtraCount-CoreExtras]={3,4,5,6,7,8,9,17,18,21};
  static uint8_t extraType(unsigned index){return index==0?20:index==1?1:index==2?2:index<CoreExtras?11+index-3:OptionalTypes[index-CoreExtras];}
  static int extraIndex(unsigned type){
    if(type==20)return 0;if(type==1||type==2)return int(type);if(type>=11&&type<=16)return int(type-11+3);
    for(unsigned i=0;i<ExtraCount-CoreExtras;++i)if(OptionalTypes[i]==type)return int(CoreExtras+i);
    return -1;
  }
  static bool optionalType(unsigned type){const int i=extraIndex(type);return i>=int(CoreExtras);}
  static bool sharedType(unsigned type){return type==20||type==8;}
  // Native per-type mode (4226307c): 1 count, +4 shared, 8 on/off, +2 one
  // holder at a time. Part of each counter's state-hash entry.
  static uint8_t typeMode(unsigned type){return type==20?5:type==8?12:type==5||type==6?10:type==7||type==18?8:1;}
  static bool toggleType(unsigned type){return typeMode(type)&8;}
  static bool exclusiveType(unsigned type){return (typeMode(type)&10)==10;}
  enum Phase { Discover, Joining, Joined, Lost } phase=Discover;
  uint32_t id=0,host=0,lastHost=0,lastHello=0,joinAt=0,lastWrite=0,claimAt=0,lastRepair=0,counterSetupAt=0;
  uint16_t key=0,stamp=0,serial=1,domainClock=0,revision[MaxSeats]{};
  uint8_t context[5]{},seats=2,activePlayer=0,claimAttempts=0;
  bool managedRoom=false,uuidKnown=false,continuityReady=false;uint8_t roomUuid[16]{},uuidParts=0;
  uint32_t peerSeen[MaxSeats]{},elapsedMs=0,elapsedAt=0;
  bool hostMissing=false;
  // Native 674f32b9 admission: the room stamp/term heard from the host before
  // joining, used to send PEER_CAPS that the host will record (stamped type).
  uint16_t capsStamp=0;uint8_t capsTerm[3]{};bool capsKnown=false;uint32_t capsAt=0;
  uint8_t rejectReason=0; // Type 14 body7 when a host refused our join.
  uint32_t owner[MaxSeats]{};
  int16_t life[MaxSeats]{};
  struct Counter {int16_t value=0;uint16_t revision=0;uint8_t reference=0;bool known=false;};
  Counter poison[MaxSeats]{},commander[MaxSeats]{},commanderFrom[MaxSeats][MaxSeats]{},extra[MaxSeats][ExtraCount]{};
  uint16_t turnRevision=0,turnSettingRevision=0,turnConfigRevision=0;uint32_t turnNumber=0;
  bool turnRestartPending=false;uint16_t turnRestartRevision=0;uint32_t turnRestartAt=0;uint8_t turnRestartAttempts=0;
  uint8_t turnOriginSeat=0;bool turnEnabled=true,turnSettingPending=false;uint16_t settingIntentRevision=0;bool settingDesired=true;uint32_t settingSentAt=0,settingRetryAt=0;
  char seatNames[MaxSeats][16]{},seatDecks[MaxSeats][28]{};
  // A label chunk for the seat was received (an empty label counts): one Soul
  // Dial may own several seats ("quick add"), each with its own label.
  bool nameHeard[MaxSeats]{};
  uint8_t commanderCount[MaxSeats]={1,1,1,1};
  Counter partnerFrom[MaxSeats][MaxSeats]{};
  int16_t startingLife=40;
  bool known[MaxSeats]{},lifeReady[MaxSeats]{},started=false,claimTimedOut=false;
  uint8_t repairAttempts[MaxSeats]{};
  // Baselines for other seats (owned or not): poison, extras, commander refs.
  // Optional counters are never asked for: a find-or-create would add them to
  // every seat on a native host. They are learned from sweeps and edits.
  static constexpr unsigned TableSlots=1+CoreExtras+12;
  uint8_t tableAttempts[MaxSeats][TableSlots]{};uint32_t tableAskAt=0;uint16_t tableCursor=0;
  bool tableSlot(unsigned seat,unsigned slot,unsigned& type,unsigned& ref)const{
    if(slot==0){type=0;ref=255;}else if(slot<=CoreExtras){type=extraType(slot-1);ref=255;if(type==20&&seat)return false;}
    else{type=10;ref=slot-1-CoreExtras;if(!validReference(seat,10,ref)||(ref>=6&&commanderCount[ref-6]!=2))return false;}
    return true;
  }
  // One read-only find-or-create request (delta 0) per unknown table baseline,
  // at most 3 tries each, spaced so the host's replies are never starved.
  bool askTableBaseline(uint32_t now){
    if(uint32_t(now-tableAskAt)<1000||count>3)return false; // one request; the host's reply sweep covers many
    const unsigned total=seats*TableSlots;
    for(unsigned n=0;n<total;++n){
      const unsigned at=(tableCursor+n)%total,seat=at/TableSlots,slot=at%TableSlots;unsigned type,ref;
      if(int(seat)==selected||!tableSlot(seat,slot,type,ref))continue;
      Counter* c=counterFor(seat,type,ref);if(!c||c->known||tableAttempts[seat][slot]>=3)continue;
      Packet p=base(11,16);p.body[0]=seats;p.body[1]=activePlayer<seats?activePlayer:0;p.body[2]=uint8_t(ref);p.body[3]=uint8_t(type);p.body[4]=uint8_t(seat);
      if(!queue(p))return false;++tableAttempts[seat][slot];tableAskAt=now;tableCursor=uint16_t((at+1)%total);return true;
    }
    return false;
  }
  uint32_t extraWanted=0;uint8_t extraAttempts[ExtraCount]{};
  uint32_t extraAt[ExtraCount]{},extraResyncAt=0;bool extraResyncPending=false;
  uint16_t commanderWanted=0;uint8_t commanderAttempts[12]{};
  uint32_t commanderAt[12]{};
  void wantCommanders(){commanderWanted=uint16_t((1u<<seats)-1);for(unsigned s=0;s<seats;++s)if(commanderCount[s]==2)commanderWanted|=1u<<(s+6);}
  uint8_t counterAttempts=0;
  bool counterResyncPending=false;
  bool turnKnown=false,turnPending=false,turnFailed=false,recovering=false,resumeConflict=false,refreshPending=false;
  uint32_t turnSentAt=0,turnRetryAt=0;uint16_t passIntentRevision=0;bool turnSentOnce=false;
  int8_t desiredSeat=-1;
  int8_t selected=-1,claiming=-1;
  uint8_t retries=0,head=0,tail=0,count=0;
  Packet outgoing[8]{};
  // Own turn, or an unowned (deviceless) seat's turn: Soul Dial tables let any
  // seated player advance past a seat nobody holds.
  bool canPass()const{return phase==Joined&&started&&!recovering&&selected>=0&&owner[selected]==id&&turnEnabled&&turnKnown&&activePlayer<seats&&
    (activePlayer==selected||!owner[activePlayer])&&!turnPending;}
  // One stable intent per observed turn; no elapsed-time cooldown between turns.
  bool passCooling(uint32_t)const{return false;}
  Packet passIntent(){Packet p=base(11,32);p.body[0]=seats;p.body[1]=activePlayer;put16(p.body+3,1);put16(p.context+3,passIntentRevision);return p;}
  bool passTurn(uint32_t now){
    if(!canPass()||count==8)return false;
    if(hostMissing&&!managedRoom){
      if(count>5||turnNumber>=4095)return false;unsigned next=(activePlayer+1)%seats;uint32_t round=turnNumber+(next==0);
      Packet p=base(17,4);p.body[0]=next;p.body[1]=1;uint16_t rev=nextRevision();put16(p.body+3,rev);put16(p.body+5,next);put16(p.body+7,uint16_t(round));put16(p.context+3,uint16_t(round>>16));
      queue(p);queue(p);queue(p);turnNumber=round;turnRevision=rev;confirmTurn(next);return true;
    }
    passIntentRevision=nextRevision();
    if(!queue(passIntent()))return false;turnPending=true;turnFailed=false;turnSentAt=turnRetryAt=now;turnSentOnce=true;return true;
  }
  // Override: advance the turn whoever holds it (any seated player may, as
  // on a Soul Dial table). Proposes the next turn in the native turn domain
  // (16/kind 4: next seat, direction 1, round); the host commits it.
  bool passOverride(uint32_t now){
    if(phase!=Joined||!started||recovering||selected<0||owner[selected]!=id||!turnEnabled||!turnKnown||turnPending||count>5||turnNumber>=4095)return false;
    const unsigned next=(activePlayer+1)%seats;const uint32_t round=turnNumber+(next==0);
    Packet p=base(16,4);p.body[0]=uint8_t(next);p.body[1]=1;const uint16_t rev=nextRevision();put16(p.body+3,rev);put16(p.body+5,uint16_t(next));
    put16(p.body+7,uint16_t(round));put16(p.context+3,uint16_t(round>>16));
    if(!queue(p))return false;queue(p);turnSentAt=turnRetryAt=now;return true;
  }
  Packet restartIntent(){Packet p=base(17,4);p.body[0]=turnOriginSeat;p.body[1]=1;put16(p.body+3,turnRestartRevision);put16(p.body+5,turnOriginSeat);put16(p.body+7,1);put16(p.context+3,0);return p;}
  void requestNativeRestart(uint32_t now){turnRestartRevision=nextRevision();turnRestartPending=true;turnRestartAttempts=0;turnRestartAt=now-500;}
  Packet settingIntent(){Packet p=base(17,6);p.body[0]=activePlayer;p.body[1]=settingDesired?1:65;put16(p.body+3,settingIntentRevision);return p;}
  bool setTurnPassing(bool enabled,uint32_t now){
    if(phase!=Joined||!started||recovering||selected<0||owner[selected]!=id||turnSettingPending||count>5)return false;
    settingDesired=enabled;settingIntentRevision=nextRevision();if(!queue(settingIntent()))return false;
    turnSettingPending=true;settingSentAt=settingRetryAt=now;return true;
  }
  bool requestState(){
    Packet p=base(9);p.body[0]=seats;p.body[1]=activePlayer<seats?activePlayer:0;p.body[2]=0xa5;put16(p.body+3,le16(context+3));return queue(p);
  }
  void confirmTurn(uint8_t seat){if(seat>=seats)return;activePlayer=seat;turnKnown=true;if(selected>=0&&seat!=selected){turnPending=false;turnFailed=false;}}
  bool resume(uint32_t self,uint32_t previousHost,uint16_t previousKey,uint16_t previousStamp,const uint8_t* term,unsigned seat,uint32_t now,unsigned previousSeats=2){
    if(!self||!previousHost||self==previousHost||!term||!validSeats(previousSeats)||seat>=previousSeats)return false;
    *this=Client{};seats=previousSeats;id=self;host=previousHost;key=previousKey;stamp=previousStamp;
    for(unsigned i=0;i<3;++i)context[i]=term[i];desiredSeat=seat;recovering=true;phase=Joining;
    serial=uint16_t(self^(self>>16));if(!serial)serial=1;
    lastHost=joinAt=now;hello(3);retries=1;return true;
  }
  bool countersReady()const{if(selected<0||!poison[selected].known||!commander[selected].known)return false;for(unsigned source=0;source<seats;++source)if(commanderCount[source]==2&&!partnerFrom[selected][source].known)return false;return true;}
  bool isPeer(uint32_t peer)const{for(unsigned i=0;i<seats;++i)if(owner[i]&&owner[i]==peer)return true;return false;}
  Counter& extraFor(unsigned seat,unsigned i){return extra[sharedType(extraType(i))?0:seat][i];}
  const Counter& extraFor(unsigned seat,unsigned i)const{return extra[sharedType(extraType(i))?0:seat][i];}
  Counter* trackedCounter(unsigned seat,unsigned type){
    if(seat>=seats)return nullptr;
    if(type==0)return &poison[seat];if(type==10)return &commander[seat];
    const int i=extraIndex(type);return i>=0?&extraFor(seat,i):nullptr;
  }
  bool validReference(unsigned seat,unsigned type,unsigned reference)const{return seat<seats&&(type==10?(reference<seats||(reference>=6&&reference<6+seats)):reference==255);}
  Counter* counterFor(unsigned seat,unsigned type,unsigned reference){
    if(!validReference(seat,type,reference))return nullptr;
    if(type==10&&reference>=6)return &partnerFrom[seat][reference-6];
    return type==10&&reference!=seat?&commanderFrom[seat][reference]:trackedCounter(seat,type);
  }
  void wantExtras(uint32_t now,bool retry=false){
    extraWanted=(1u<<CoreExtras)-1;if(retry)for(unsigned i=0;i<CoreExtras;++i){extraAttempts[i]=0;extraAt[i]=now;}
  }
  bool extrasTimedOut(uint32_t now)const{
    if(selected<0)return false;
    for(unsigned i=0;i<CoreExtras;++i)if(!extraFor(selected,i).known&&extraAttempts[i]>=3&&uint32_t(now-extraAt[i])>=3300)return true;
    return false;
  }
  bool counterTimedOut(uint32_t now)const{return phase==Joined&&started&&selected>=0&&!countersReady()&&counterAttempts>=3&&!counterResyncPending&&uint32_t(now-counterSetupAt)>=3000;}
  void retryCounters(uint32_t now){counterAttempts=0;counterResyncPending=false;counterSetupAt=now;}
  // Retry only absent baselines; never clear known values/revisions or write zeros.
  // Full-state request and existing zero-delta/repair paths preserve host totals.
  bool retryMissingBaselines(uint32_t now){
    if(phase!=Joined||!started||selected<0||selected>=seats||owner[selected]!=id)return false;
    for(unsigned seat=0;seat<seats;++seat)if(!lifeReady[seat])repairAttempts[seat]=0;
    lastRepair=now-1000;
    if(!countersReady()){counterAttempts=0;counterResyncPending=false;counterSetupAt=now;}
    wantCommanders();wantExtras(now);
    for(unsigned ref=0;ref<12;++ref)if(validReference(selected,10,ref)&&!counterFor(selected,10,ref)->known){commanderAttempts[ref]=0;commanderAt[ref]=0;}
    for(unsigned i=0;i<CoreExtras;++i)if(!extraFor(selected,i).known){extraAttempts[i]=0;extraAt[i]=0;}
    refreshPending=true;
    if(requestState())refreshPending=false;
    return true;
  }
  bool seedCounter(unsigned seat,unsigned type,unsigned reference,int value){
    Counter* found=counterFor(seat,type,reference);
    if(!found||!validReference(seat,type,reference)||value<0||value>999)return false;
    Counter& counter=*found;
    // Legacy snapshot/topology has no domain revision. It can establish a
    // baseline but cannot roll back a newer versioned update or local edit.
    if(counter.revision||(type==20&&counter.known))return false;
    counter.value=value;counter.reference=reference;counter.known=true;return true;
  }
  void observeRevision(uint16_t value){if(value&&(!domainClock||int16_t(value-domainClock)>0))domainClock=value;}
  uint16_t nextRevision(){if(!++domainClock)domainClock=1;return domainClock;}
  bool queue(const Packet& p){if(count==8)return false;outgoing[head]=p;head=(head+1)%8;++count;return true;}
  bool pop(Packet& p){if(!count)return false;p=outgoing[tail];tail=(tail+1)%8;--count;return true;}
  Packet base(uint8_t type,uint8_t flags=0){
    Packet p{};p.type=type;p.flags=flags;p.sessionKey=key;p.senderId=id;
    p.sequence=phase==Joining?serial++:stamp;
    for(unsigned i=0;i<5;++i)p.context[i]=context[i];
    return p;
  }
  void hello(uint8_t type=1){
    Packet p=base(type,0x80);p.body[0]=seats;
    const int seat=selected>=0?selected:recovering?desiredSeat:-1;
    p.body[1]=seat>=0?seat:0;p.body[2]=seat>=0?1u<<seat:0;
    p.body[3]=1;p.body[5]='D';p.body[6]='i';queue(p);
  }
  Packet peerCaps(){
    Packet p=base(24,1);p.body[3]=10;p.body[4]=1;put16(p.body+5,LibraryCaps);
    if(phase==Joining){p.sequence=capsStamp;for(unsigned i=0;i<3;++i)p.context[i]=capsTerm[i];p.context[3]=p.context[4]=0;}
    return p;
  }
  void sendCaps(uint32_t now){if((phase==Joined||capsKnown)&&queue(peerCaps()))capsAt=now;}
  // lobby: HOST_ANNOUNCE or in-game HEARTBEAT beacon. term/hostStamp: optional
  // room term and session stamp heard from that host's stamped messages.
  bool join(const Packet& lobby,uint32_t self,uint32_t now,const uint8_t* term=nullptr,uint16_t hostStamp=0){
    if(!roomBeacon(lobby)||!validSeats(lobby.body[0])||!self||self==lobby.senderId)return false;
    *this=Client{};seats=lobby.body[0];phase=Joining;id=self;host=lobby.senderId;key=lobby.sessionKey;
    serial=uint16_t(self^(self>>16));if(!serial)serial=1;
    if(term&&hostStamp&&(term[0]||term[1]||term[2])){capsKnown=true;capsStamp=hostStamp;for(unsigned i=0;i<3;++i)capsTerm[i]=term[i];}
    lastHost=joinAt=now;sendCaps(now);hello(3);retries=1;return true;
  }
  bool claim(uint8_t seat,uint32_t now=0){
    // Lobby event 4's second byte is the active player, not a game-start flag.
    // The host decides whether an unused seat can be claimed.
    if(phase!=Joined||seat>=seats||selected>=0||claiming>=0||owner[seat]||(recovering&&seat!=unsigned(desiredSeat)))return false;
    Packet p=base(12,1);p.body[0]=seat;
    if(!queue(p))return false;claiming=seat;claimAt=now;claimAttempts=1;claimTimedOut=false;return true;
  }
  void acceptOwner(unsigned seat,uint32_t value,uint32_t now=0){
    if(seat>=seats)return;owner[seat]=value;
    if(recovering&&seat==unsigned(desiredSeat)&&value&&value!=id){resumeConflict=true;phase=Lost;count=head=tail=0;return;}
    if(recovering&&seat!=unsigned(desiredSeat)){if(value==id){resumeConflict=true;phase=Lost;count=head=tail=0;}return;}
    if(value==id){
      const bool fresh=selected!=int(seat);selected=seat;claiming=-1;claimAttempts=0;claimTimedOut=false;
      if(fresh){const char name[]="Didget";for(unsigned part=0;part<2;++part){
        Packet p=base(13,uint8_t(1|(part<<4)));p.body[0]=seat;p.body[1]=6;
        for(unsigned j=0;j<5&&part*5+j<6;++j)p.body[2+j]=name[part*5+j];queue(p);
      }if(recovering)refreshPending=true;}
    }
    else if(selected==int(seat)){selected=-1;claiming=-1;}
    else if(claiming==int(seat)&&value){claiming=-1;claimAttempts=0;claimTimedOut=true;}
    if(recovering&&seat==unsigned(desiredSeat)&&!value&&claiming<0)claim(seat,now);
  }
  bool livePeers(uint32_t now)const{for(unsigned i=0;i<seats;++i)if(owner[i]&&owner[i]!=id&&owner[i]!=host&&peerSeen[i]&&uint32_t(now-peerSeen[i])<12000)return true;return false;}
  bool receive(const Packet& p,uint32_t now){
    bool peer=false;for(unsigned i=0;i<seats;++i)if(owner[i]&&owner[i]==p.senderId&&p.senderId!=id&&p.senderId!=host)peer=true;
    const bool room=phase==Joined&&p.sessionKey==key&&p.context[0]==context[0]&&p.context[1]==context[1]&&p.context[2]==context[2];
    if(peer&&phase==Joined&&(!room||((p.type>=16&&p.type<=20)&&p.sequence!=stamp)))return false;
    const bool hello=room&&peer&&p.type==1&&p.body[0]==seats&&p.body[1]<seats;
    const bool accepted=receiveCore(p,now);
    if(room&&peer&&(accepted||hello))for(unsigned i=0;i<seats;++i)if(owner[i]==p.senderId)peerSeen[i]=now;
    return accepted||hello;
  }
  bool receiveCore(const Packet& p,uint32_t now){
    // Captured type 33 does not use the session context layout. It remains
    // unmapped: ignore it before interpreting term bytes or renewing liveness.
    if(p.type==33)return false;
    if(phase==Discover||phase==Lost||p.sessionKey!=key||p.senderId==id)return false;
    const bool fromHost=p.senderId==host;
    if(phase==Joining){
      if(fromHost&&p.type==14&&le32(p.body+3)==id&&!recovering){rejectReason=p.body[7]?p.body[7]:1;phase=Lost;count=head=tail=0;return true;}
      if(!fromHost||p.type!=4||le32(p.body+3)!=id||p.body[0]!=seats)return false;
      // A native 674f32b9 host moves the room stamp at game start; the term is
      // the room identity. Same term + an admission for us: adopt the stamp.
      if(recovering&&(p.context[0]!=context[0]||p.context[1]!=context[1]||p.context[2]!=context[2])){resumeConflict=true;phase=Lost;count=head=tail=0;return false;}
      if(recovering&&p.body[2]&&p.body[2]!=(1u<<desiredSeat)){resumeConflict=true;phase=Lost;count=head=tail=0;return false;}
      phase=Joined;stamp=p.sequence;for(unsigned i=0;i<5;++i)context[i]=p.context[i];
      lastHost=lastHello=now;hello();
      if(recovering){refreshPending=true;if(p.body[2]&(1u<<desiredSeat))acceptOwner(desiredSeat,id,now);}
      return true;
    }
    if(p.type==13&&((p.flags&15)==1||(p.flags&15)==2)){
      for(unsigned i=0;i<3;++i)if(p.context[i]!=context[i])return false;
      const unsigned seat=p.body[0],len=p.body[1],part=p.flags>>4;const bool deck=(p.flags&15)==2;
      if(seat>=seats||(!fromHost&&owner[seat]!=p.senderId)||len>(deck?27u:15u)||part>(deck?5u:2u))return false;
      char* text=deck?seatDecks[seat]:seatNames[seat];
      if(!part)for(unsigned i=0;i<(deck?28u:16u);++i)text[i]=0;
      if(!deck)nameHeard[seat]=true;
      for(unsigned i=0;i<5&&part*5+i<len;++i)text[part*5+i]=char(p.body[2+i]);text[len]=0;return true;
    }
    if(fromHost){
      // A departed native host starting another room must not displace active old-room peers.
      if(started&&livePeers(now)&&(p.context[0]!=context[0]||p.context[1]!=context[1]||p.context[2]!=context[2]))return false;
      lastHost=now;hostMissing=false;
      // A different host term invalidates the test link; never silently attach
      // an old claimed seat to another round/session incarnation.
      if(p.context[0]!=context[0]||p.context[1]!=context[1]||p.context[2]!=context[2]){
        phase=Lost;count=head=tail=0;return true;
      }
      // Domain summaries and timer/counter metadata overload the suffix.
      // Adopt room revisions only from the verified room/state message paths.
      const bool roomRevision=p.type==2||p.type==5||p.type==7||p.type==12||p.type==15||p.type==26;
      if(roomRevision&&int16_t(le16(p.context+3)-le16(context+3))>=0){
        context[3]=p.context[3];context[4]=p.context[4];
      }
      if(p.type==27&&p.flags<4){for(unsigned i=0;i<4;++i)roomUuid[4*p.flags+i]=p.body[3+i];uuidParts|=1u<<p.flags;uuidKnown=uuidParts==15;return true;}
      if(p.type==12&&p.flags==4){if(!turnKnown)activePlayer=p.body[1];return true;}
      if(p.type==15){
        if(p.body[0]!=seats||p.body[1]>=seats)return false;
        if(p.body[2]==0){
          const bool enabled=!(le16(p.body+5)&1024);const uint16_t tag=le16(p.body+7),floor=le16(p.context+3);
          // Didget extension in the two unused config payload bytes. Native
          // parses period/flags only; preserve its normal room revision layout.
          if((tag&0xfffc)==0xd100){
            if((tag&3)>=seats||!floor||(turnConfigRevision&&int16_t(floor-turnConfigRevision)<0))return false;
            observeRevision(floor);if(!turnSettingRevision||int16_t(floor-turnSettingRevision)>0)turnSettingRevision=floor;
            if(floor!=turnConfigRevision){turnOriginSeat=tag&3;turnConfigRevision=floor;
              if(enabled&&(!turnRevision||int16_t(turnRevision-floor)<0)){turnNumber=0;turnKnown=false;turnRevision=floor-1;}}
          }else if(turnConfigRevision||turnSettingRevision)return true;
          turnEnabled=enabled;if(!enabled)turnPending=false;
          if(turnSettingPending&&enabled==settingDesired)turnSettingPending=false;
          return true;
        }
        // Timers have no turn-domain revision. Late timers cannot undo a commit.
        if(!turnRevision)confirmTurn(p.body[1]);
        if(!started){for(unsigned seat=0;seat<seats;++seat){lifeReady[seat]=false;repairAttempts[seat]=0;}lastRepair=now-1000;}
        elapsedMs=le32(p.body+3);elapsedAt=now;
        if(!turnNumber)turnNumber=1;started=true;return true;
      }
      // A legacy full-state seed supplies the table count before a versioned
      // turn record arrives. Never overwrite a newer domain record with it.
      if(p.type==5&&p.flags==8&&p.body[2]=='S'){
        const unsigned life=le16(p.body+3);if(life>=1&&life<=999)startingLife=life;
        if(turnRevision)return true;
        const unsigned value=le16(p.body+5)&4095;if(value)turnNumber=value;return true;
      }
      if(p.type==12&&(p.flags==6||p.flags==10)){acceptOwner(p.body[0],le32(p.body+3),now);return true;}
      if(p.type==5&&p.flags==16){acceptOwner(p.body[1],le32(p.body+3),now);return true;}
      if(p.type==5&&(p.flags&0xfc)==0){
        const unsigned seat=p.body[3];
        if(seat<seats&&!revision[seat]){life[seat]=int16_t(le16(p.body+5));known[seat]=true;return true;}
      }
      // FULL_STATE_COUNTERS: normal counters encode reference/type/seat/value
      // at wire 20/21/22/23..24. Named commander layout (flag8) is separate.
      if(p.type==10&&(p.flags&~32)==0)return seedCounter(p.body[4],p.body[3],p.body[2],int16_t(le16(p.body+5)));
      // Only the normal create/update topology variant is a baseline. A late
      // topology update must not replace an already received counter value.
      if(p.type==26&&(p.flags&127)==1){
        const unsigned seat=p.body[0],type=p.body[1];
        const Counter* counter=counterFor(seat,type,p.body[2]);
        if(counter){
          if(!counter->known)return seedCounter(seat,type,p.body[2],int16_t(le16(p.body+3)));
        }
        return false;
      }
    }
    // Captured per-source Has Partner: player metadata12/8, count1 or2.
    if(p.type==12&&p.flags==8&&(fromHost||isPeer(p.senderId))){
      for(unsigned i=0;i<3;++i)if(p.context[i]!=context[i])return false;
      unsigned source=p.body[0],n=p.body[1];if(source>=seats||(n!=1&&n!=2)||p.sequence!=stamp)return false;
      for(unsigned i=2;i<9;++i)if(p.body[i])return false;
      commanderCount[source]=n;wantCommanders();return true;
    }
    // Soul Dial's allocator is shared across domains (0x4207e2f8), not
    // The same sweep carries life (kind 1): seat, revision, value.
    if(p.type==19&&fromHost&&(p.flags&7)==1&&!(p.flags&8)&&p.sequence==stamp&&
       p.context[0]==context[0]&&p.context[1]==context[1]&&p.context[2]==context[2]){
      const unsigned seat=p.body[0];const uint16_t rev=le16(p.body+3);const int value=int16_t(le16(p.body+5));
      if(seat>=seats||p.body[1]||p.body[2]||value<-999||value>999)return false;
      if(revision[seat]&&int16_t(rev-revision[seat])<0)return false;
      if(lifeReady[seat]&&rev==revision[seat]&&value==life[seat])return false;
      revision[seat]=rev;life[seat]=int16_t(value);known[seat]=true;lifeReady[seat]=true;if(rev)observeRevision(rev);return true;
    }
    // Native 674f32b9 hosts answer a baseline request (11/16) with a sweep of
    // DOMAIN_REPAIR 19/kind 2: seat, type, ref, the host's revision and value.
    // Untouched counters appear at revision 0, value 0. From the host of this
    // room it is an authoritative baseline for an unknown (or older) counter,
    // never a new edit: life is not coupled here.
    if(p.type==19&&fromHost&&((p.flags&7)==2||(p.flags&7)==3)&&!(p.flags&8)&&p.sequence==stamp&&
       p.context[0]==context[0]&&p.context[1]==context[1]&&p.context[2]==context[2]){
      const unsigned seat=p.body[0],type=p.body[1],ref=p.body[2];const uint16_t rev=le16(p.body+3);const int value=int16_t(le16(p.body+5));
      if((p.flags&7)==3&&(!sharedType(type)||ref!=255))return false;
      if(!validReference(seat,type,ref)||value<0||value>999)return false;
      Counter* found=counterFor(seat,type,ref);if(!found)return false;
      if(found->known&&(!rev||int16_t(rev-found->revision)<=0))return false;
      found->value=value;found->revision=rev;found->reference=uint8_t(ref);found->known=true;if(rev)observeRevision(rev);return true;
    }
    // per-counter. Initial timer/metadata revisions can already exceed an
    // untouched life domain. Learn them, including summaries, before editing.
    const unsigned kind=p.flags&7;
    const bool domainMessage=p.type==16||p.type==17||p.type==18||p.type==20;
    if(domainMessage&&kind>=1&&kind<=6&&(fromHost||isPeer(p.senderId)))observeRevision(le16(p.body+3));
    // Captured global timer settings. Body0 is active seat, not the actor.
    // Same-state updates are common after passes: only an edge can reset state.
    if(domainMessage&&kind==6){
      const uint16_t rev=le16(p.body+3);
      if((p.flags&8)||!(fromHost||isPeer(p.senderId))||p.sequence!=stamp||p.context[0]!=context[0]||p.context[1]!=context[1]||p.context[2]!=context[2]||p.body[0]>=seats||
         (p.body[1]!=1&&p.body[1]!=65)||p.body[2]||le16(p.body+5)||le16(p.body+7)||!rev||
         (turnSettingRevision&&int16_t(rev-turnSettingRevision)<=0))return false;
      turnSettingRevision=rev;const bool enabled=p.body[1]==1;
      if(enabled!=turnEnabled){turnEnabled=enabled;turnPending=false;
        if(enabled){unsigned actor=0;for(unsigned seat=0;seat<seats;++seat)if(owner[seat]==p.senderId)actor=seat;
          turnOriginSeat=fromHost?p.body[0]:actor;turnNumber=0;turnKnown=false;turnRevision=rev-1;if(!turnConfigRevision)requestNativeRestart(now);}
      }
      if(turnSettingPending&&enabled==settingDesired)turnSettingPending=false;
      return true;
    }
    // Native turn domain: seat/value = active seat, key byte1 = direction,
    // suffix = turn number (not an old life value). Host is authoritative.
    if(domainMessage&&kind==4){
      const uint16_t rev=le16(p.body+3);
      if(!(fromHost||(hostMissing&&!managedRoom&&isPeer(p.senderId)))||p.body[0]>=seats||p.body[1]>1||p.body[2]||le16(p.body+5)!=p.body[0]||
         !rev||(turnRevision&&int16_t(rev-turnRevision)<0))return false;
      const uint32_t value=le16(p.body+7)|(uint32_t(le16(p.context+3))<<16);
      if(!value)return false;
      if(!fromHost){const uint32_t current=tableTurnCount(turnNumber,activePlayer,seats),proposed=tableTurnCount(value,p.body[0],seats);
        const bool restart=turnRestartPending&&value==1&&p.body[0]==turnOriginSeat&&int16_t(rev-turnRestartRevision)>=0;
        if(!restart&&(proposed<=current||proposed-current>=seats))return false;
      }
      if(turnRevision&&rev==turnRevision){if(value!=turnNumber||p.body[0]!=activePlayer)return false;turnKnown=true;return false;}
      // Native rooms can start at another seat. A newer authoritative seat
      // change within a round is valid; an older round is never a repair.
      if(turnRevision&&value<turnNumber&&!(turnRestartPending&&value==1&&p.body[0]==turnOriginSeat&&int16_t(rev-turnRestartRevision)>=0))return false;
      if(turnRestartPending&&value==1&&p.body[0]==turnOriginSeat&&int16_t(rev-turnRestartRevision)>=0)turnRestartPending=false;
      if(turnPending&&tableTurnCount(value,p.body[0],seats)>tableTurnCount(turnNumber,activePlayer,seats)){turnPending=false;turnFailed=false;}
      turnNumber=value;
      turnRevision=rev;confirmTurn(p.body[0]);return true;
    }
    if((p.type==16||p.type==17||p.type==18||p.type==20)&&(p.flags&7)==1){
      const unsigned seat=p.body[0];const uint16_t rev=le16(p.body+3);
      if(seat>=seats||p.body[1]||p.body[2]||(!rev&&!(fromHost&&(p.type==18||p.type==20))))return false;
      if(!fromHost&&p.senderId!=owner[seat]&&!(hostMissing&&!managedRoom&&isPeer(p.senderId)))return false;
      if(p.type==18&&!fromHost)return false;
      // A summary is an absolute seed/repair value; zero is a valid initial
      // revision but must never replace a locally edited newer life value.
      if(!rev&&revision[seat])return false;
      if(revision[seat]&&int16_t(rev-revision[seat])<0)return false;
      if(revision[seat]&&rev==revision[seat]){
        // A matching authoritative snapshot confirms a repair without
        // replaying an older value over a local change.
        if(fromHost&&(p.type==18||p.type==20)&&int16_t(le16(p.body+5))==life[seat])lifeReady[seat]=true;
        return false;
      }
      revision[seat]=rev;life[seat]=int16_t(le16(p.body+5));known[seat]=true;
      lifeReady[seat]=true;return true;
    }
    if((p.type==16||p.type==17||p.type==18||p.type==20)&&((p.flags&7)==2||(p.flags&7)==3)){
      const unsigned seat=p.body[0],type=p.body[1];const uint16_t rev=le16(p.body+3);
      const bool absolute=p.type==18||p.type==20;
      if(kind==3&&(!sharedType(type)||p.body[2]!=255))return false;
      Counter* found=counterFor(seat,type,p.body[2]);
      if(!found||(!rev&&!(fromHost&&absolute))||(p.flags&8))return false;
      // Existing Soul peers may edit another seat's counters. Do not equate
      // the target seat with the sender. Only this joined room's peers qualify.
      if(!fromHost&&!isPeer(p.senderId))return false;
      if(p.type==18&&!fromHost)return false;
      if(!validReference(seat,type,p.body[2]))return false;
      Counter& counter=*found;
      if(counter.revision&&int16_t(rev-counter.revision)<=0)return false;
      const int next=int16_t(le16(p.body+5));if(next<0||next>999)return false;
      // DOMAIN_VALUE and COMMIT carry the same edit under different revisions.
      // Deduct only the change from the value already applied, not wire oldValue
      // on every copy. A snapshot is absolute state, never another life edit.
      const int previous=counter.known?counter.value:int16_t(le16(p.body+7));
      if(type==10&&!absolute&&(p.flags&128)&&known[seat]&&
         (!revision[seat]||int16_t(rev-revision[seat])>0)){
        const int adjusted=int(life[seat])+previous-next;
        if(adjusted<-999||adjusted>999)return false;
        life[seat]=adjusted;
      }
      counter.value=next;counter.revision=rev;counter.reference=p.body[2];counter.known=true;return true;
    }
    return fromHost;
  }
  bool backupReady()const{
    if(continuityReady&&managedRoom&&phase==Joined&&started&&selected>=0&&owner[selected]==id)return true;
    if(!managedRoom||phase!=Joined||!started||recovering||selected<0||owner[selected]!=id||!uuidKnown||(turnEnabled&&!turnKnown))return false;
    for(unsigned t=0;t<seats;++t){if(!owner[t]||!known[t]||!lifeReady[t]||!poison[t].known||!commander[t].known)return false;
      for(unsigned source=0;source<seats;++source){if(source!=t&&!commanderFrom[t][source].known)return false;if(!partnerFrom[t][source].known)return false;}
      for(unsigned i=0;i<CoreExtras;++i)if(!extraFor(t,i).known)return false;
    }return true;
  }
  bool changeCounter(bool isCommander,int delta,uint32_t now){
    return changeTrackedCounter(isCommander?10:0,delta,now);
  }
  bool changeTrackedCounter(unsigned type,int delta,uint32_t now){return changeCounterFrom(type,type==10?unsigned(selected):255,delta,now);}
  bool changeCounterFrom(unsigned type,unsigned reference,int delta,uint32_t now,bool coupled=true){
    return selected>=0&&changeCounterSeat(unsigned(selected),type,reference,delta,now,coupled);
  }
  // Any seated player may edit any assigned seat's counters (Soul peers do;
  // the host accepts them), including unowned seats that a Soul Dial table
  // tracks without a device. Shared Storm (20) always targets seat 0.
  bool changeCounterSeat(unsigned seat,unsigned type,unsigned reference,int delta,uint32_t now,bool coupled=true){
    if(phase!=Joined||recovering||selected<0||owner[selected]!=id||!started||count>4||!delta)return false;
    if(sharedType(type))seat=0;
    if(seat>=seats)return false;
    Counter* found=counterFor(seat,type,reference);if(!found)return false;
    const bool isCommander=type==10&&coupled;Counter& counter=*found;
    // Setup/snapshot synchronization establishes a baseline automatically.
    // Never overwrite an unknown counter with an assumed zero. An optional
    // counter nobody has added yet is absent, which the native UI shows as 0.
    if(!counter.known&&optionalType(type)){counter.value=0;counter.reference=uint8_t(reference);}
    else if(!counter.known||(isCommander&&(!known[seat]||!lifeReady[seat])))return false;
    const int next=int(counter.value)+delta;
    if(next<0||next>(toggleType(type)?1:999))return false;
    const int adjusted=int(life[seat])-delta;
    if(isCommander&&(adjusted<-999||adjusted>999))return false;
    Packet p=base(16,isCommander?130:sharedType(type)?3:2);p.body[0]=uint8_t(seat);
    p.body[1]=type;p.body[2]=counter.reference;
    uint16_t rev=nextRevision();
    put16(p.body+3,rev);put16(p.body+5,uint16_t(next));put16(p.body+7,uint16_t(counter.value));
    if(!queue(p))return false;
    p.type=17;rev=nextRevision();put16(p.body+3,rev);
    queue(p);queue(p);queue(p);counter.value=next;counter.revision=rev;counter.known=true;
    if(isCommander)life[seat]=adjusted;
    lastWrite=now;return true;
  }
  bool change(int delta,uint32_t now){return selected>=0&&changeSeat(unsigned(selected),delta,now);}
  // Soul Dial lets any seated player edit any assigned seat's life; the host
  // commits it like an owner edit (observed with native 674f32b9 peers).
  bool changeSeat(unsigned seat,int delta,uint32_t now){
    if(phase!=Joined||recovering||selected<0||owner[selected]!=id||!started||seat>=seats||!known[seat]||!lifeReady[seat]||count>4)return false;
    const int next=int(life[seat])+delta;if(next<-999||next>999||!delta)return false;
    Packet p=base(16,1);p.body[0]=uint8_t(seat);
    uint16_t rev=nextRevision();
    put16(p.body+3,rev);put16(p.body+5,uint16_t(next));put16(p.body+7,uint16_t(life[seat]));
    if(!queue(p))return false;
    p.type=17;rev=nextRevision();put16(p.body+3,rev);
    queue(p);queue(p);queue(p);
    revision[seat]=rev;life[seat]=next;lastWrite=now;return true;
  }
  void tick(uint32_t now){
    if(phase==Joining&&uint32_t(now-joinAt)>=2000){
      if(retries>=4){phase=Lost;count=head=tail=0;return;}
      sendCaps(now);hello(3);++retries;joinAt=now;
    }
    if(phase==Joined){
      if(uint32_t(now-lastHost)>12000){hostMissing=true;if(!(started&&!recovering&&livePeers(now))){phase=Lost;count=head=tail=0;return;}}
      if(turnRestartPending&&uint32_t(now-turnRestartAt)>=500&&count<4){if(turnRestartAttempts>=5){turnRestartPending=false;refreshPending=true;}else if(queue(restartIntent())){++turnRestartAttempts;turnRestartAt=now;}}
      if(turnSettingPending&&uint32_t(now-settingSentAt)>=5000){turnSettingPending=false;refreshPending=true;}
      if(turnSettingPending&&uint32_t(now-settingRetryAt)>=400&&count<4){if(queue(settingIntent()))settingRetryAt=now;}
      if(refreshPending&&requestState())refreshPending=false;
      if(recovering&&selected>=0&&lifeReady[selected]&&countersReady()&&(turnKnown||!turnEnabled)){recovering=false;continuityReady=false;}
      if(recovering&&continuityReady&&uint32_t(now-joinAt)>=1500&&retries<4&&count<4){hello(3);joinAt=now;++retries;}
      if(turnPending&&uint32_t(now-turnSentAt)<5000&&uint32_t(now-turnRetryAt)>=400&&count<4){if(queue(passIntent()))turnRetryAt=now;}
      if(turnPending&&uint32_t(now-turnSentAt)>=5000){turnPending=false;turnKnown=false;turnFailed=true;refreshPending=true;}
      if(started&&selected>=0&&owner[selected]==id&&lifeReady[selected]){
        if(extraResyncPending&&uint32_t(now-extraResyncAt)>=300&&count<8){
          if(requestState())extraResyncPending=false;
        }
        bool askedExtra=false;
        for(unsigned ref=0;ref<12&&count<8;++ref){
          if(!validReference(selected,10,ref)||!(commanderWanted&(1u<<ref))||counterFor(selected,10,ref)->known||commanderAttempts[ref]>=3||
             (commanderAttempts[ref]&&uint32_t(now-commanderAt[ref])<3000))continue;
          Packet p=base(11,16);p.body[0]=seats;p.body[1]=activePlayer;p.body[2]=ref;p.body[3]=10;p.body[4]=selected;
          if(queue(p)){++commanderAttempts[ref];commanderAt[ref]=now;askedExtra=true;}
        }
        for(unsigned i=0;i<ExtraCount&&count<8;++i){
          if(!(extraWanted&(1u<<i))||extraFor(selected,i).known||extraAttempts[i]>=3||
             (extraAttempts[i]&&uint32_t(now-extraAt[i])<3000))continue;
          Packet p=base(11,16);p.body[0]=seats;p.body[1]=activePlayer<seats?activePlayer:0;
          p.body[2]=255;p.body[3]=extraType(i);p.body[4]=selected;
          if(queue(p)){++extraAttempts[i];extraAt[i]=now;askedExtra=true;}
        }
        if(askedExtra){extraResyncAt=now;extraResyncPending=true;}
        else if(countersReady())askTableBaseline(now);
        if(counterResyncPending&&uint32_t(now-counterSetupAt)>=300&&count<8){
          // Explicit forced full-resync marker from the vendor sender/receiver.
          // This retrieves legacy counter state even before a domain record exists.
          Packet p=base(9);p.body[0]=seats;p.body[1]=activePlayer<seats?activePlayer:0;p.body[2]=0xa5;
          put16(p.body+3,le16(context+3));
          if(queue(p)){counterResyncPending=false;counterSetupAt=now;}
        }else if(!counterResyncPending&&!countersReady()&&counterAttempts<3&&count<=6&&
                 (!counterAttempts||uint32_t(now-counterSetupAt)>=3000)){
          for(unsigned type=0;type<2;++type){const Counter& counter=type?commander[selected]:poison[selected];
            if(counter.known)continue;
            // Legacy INTENT_DELTA counter event, delta=0 and life delta=0.
            // Host find-or-creates type/reference before adding delta; existing
            // values are preserved. This is NOT an absolute zero-value write.
            Packet p=base(11,16);p.body[0]=seats;p.body[1]=activePlayer<seats?activePlayer:0;
            p.body[2]=type?selected:255;p.body[3]=type?10:0;p.body[4]=selected;
            queue(p);
          }
          ++counterAttempts;counterSetupAt=now;counterResyncPending=true;
        }
      }
      if(started&&uint32_t(now-lastRepair)>=1000){
        // A native host answers a repair only when our revision/value differ
        // from its own; silence after every try means the known value matches.
        for(unsigned seat=0;seat<seats;++seat)if(!lifeReady[seat]&&repairAttempts[seat]>=4&&known[seat])lifeReady[seat]=true;
        for(unsigned seat=0;seat<seats;++seat)if(!lifeReady[seat]&&repairAttempts[seat]<4&&count<8){
          // Captured DOMAIN_REPAIR_REQUEST: key, current revision/value,
          // zero reserved suffix. Read-only request; never changes host life.
          Packet p=base(19,1);p.body[0]=seat;
          put16(p.body+3,revision[seat]);put16(p.body+5,uint16_t(known[seat]?life[seat]:0));
          if(queue(p))++repairAttempts[seat];
        }
        lastRepair=now;
      }
      if(claiming>=0&&uint32_t(now-claimAt)>=1200){
        if(claimAttempts>=4){claiming=-1;claimAttempts=0;claimTimedOut=true;}
        else {Packet p=base(12,1);p.body[0]=claiming;if(queue(p)){++claimAttempts;claimAt=now;}}
      }
      if(uint32_t(now-lastHello)>=2000){hello();lastHello=now;}
      // Native peers repeat PEER_CAPS about every 15 s while in a room.
      if(uint32_t(now-capsAt)>=15000&&count<6)sendCaps(now);
    }
  }
};
}
