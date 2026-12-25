// SPDX-License-Identifier: MIT
#pragma once
#include "compat/SoulDialDirected.h"
#include "compat/SoulDialLease.h"
#include "compat/SoulDialResume.h"

namespace OpenLifeCounter {
using Packet = SoulDialProtocol::Packet;
using Damage = SoulDialProtocol::Directed::Input;
enum Counter : unsigned { Life=254, Poison=0, Energy=1, Experience=2,
  Commander=10, WhiteMana=11, BlueMana=12, BlackMana=13, RedMana=14,
  GreenMana=15, ColorlessMana=16, Storm=20,
  // Optional native counters (a seat has one only after someone adds it).
  // Monarch, Initiative, Ascend, K.O and Day/Night are on/off (0 or 1);
  // Monarch and Initiative have one holder; Storm and Day/Night are shared.
  Treasure=3, Radiation=4, Monarch=5, Initiative=6, Ascend=7, DayNight=8,
  CommanderTax=9, Shield=17, KnockedOut=18, Food=21 };

// Single-threaded session controller. Feed received bytes and call tick from
// your main loop, never from an ESP-NOW callback. The application owns radio,
// channel selection, persistence, clock and UI. All times are uint32_t millis.
class Session {
public:
  using Send = bool (*)(const uint8_t*, size_t, void*);
  SoulDialProtocol::Client state;
  SoulDialProtocol::Host coordinator;
  SoulDialProtocol::Lease lease;
  SoulDialProtocol::Directed damage;
  SoulDialProtocol::Reconcile reconcile; // host only: peers' digests after a restore

  Session(uint32_t deviceId, Send send, void* context=nullptr)
    : id_(deviceId), send_(send), context_(context) {}
  bool host(unsigned seats, uint16_t room, int startingLife, bool turns,
            uint32_t entropy, uint32_t now) {
    if(active()||!send_||!id_)return false;
    uint32_t roomId=0xd1d60000u|(entropy&65535);
    if(roomId==id_)roomId^=0x10000u;
    if(!coordinator.begin(state,id_,seats,entropy,now,room,startingLife,turns,roomId))return false;
    reconcile={};
    lease.start(state,now); resetNames(); return true;
  }
  // announcement: HOST_ANNOUNCE or in-game HEARTBEAT. term/stamp: optional room
  // term and session stamp heard from the host (needed by native 674f32b9 hosts).
  bool join(const Packet& announcement,uint32_t now,const uint8_t* term=nullptr,uint16_t stamp=0) {
    if(active()||!send_||!id_)return false;
    coordinator={};lease={};damage={};resetNames();
    return state.join(announcement,id_,now,term,stamp);
  }
  bool active()const{return state.phase==SoulDialProtocol::Client::Joining||state.phase==SoulDialProtocol::Client::Joined;}
  bool isCoordinator()const{return coordinator.running;}
  bool claim(unsigned seat,uint32_t now){return seat<state.seats&&state.claim(uint8_t(seat),now);}
  bool start(uint32_t now){return coordinator.running&&coordinator.start(state,now);}
  bool adjust(unsigned type,int delta,uint32_t now,unsigned reference=255) {
    if(state.selected<0)return false;
    return coordinator.running?coordinator.edit(state,state.selected,type,reference,delta,true)
      :type==Life?state.change(delta,now):state.changeCounterFrom(type,reference,delta,now,true);
  }
  // Life edit for any assigned seat (the Dial allows this to every seated player).
  bool adjustSeat(unsigned seat,int delta,uint32_t now){
    if(state.selected<0||seat>=state.seats)return false;
    return coordinator.running?coordinator.edit(state,seat,Life,255,delta,true):state.changeSeat(seat,delta,now);
  }
  // Counter edit for any assigned seat. type: Counter (Life included);
  // reference: commander source seat (A) or source+6 (B), else 255. coupled:
  // commander damage also lowers life, as Soul Dial does.
  bool adjustCounter(unsigned seat,unsigned type,int delta,uint32_t now,unsigned reference=255,bool coupled=true){
    if(state.selected<0)return false;
    if(type==Life)return adjustSeat(seat,delta,now);
    if(SoulDialProtocol::Client::sharedType(type))seat=0;
    // Monarch/Initiative have one holder: taking it clears whoever had it. All
    // or nothing: check the send queue has room for every edit first, and give
    // it back if the new holder's edit still fails, so it never ends up unheld.
    if(SoulDialProtocol::Client::exclusiveType(type)&&delta>0){
      if(seat>=state.seats)return false;
      const auto* mine=counter(seat,type);
      if(!mine||(mine->known&&mine->value+delta>1))return false;
      unsigned holders=0;int previous=-1;
      for(unsigned other=0;other<state.seats;++other){const auto* held=counter(other,type);
        if(other!=seat&&held&&held->known&&held->value>0){++holders;previous=int(other);}}
      // A host queues one frame per edit into 8 slots; a joiner needs count<=4 before each.
      if(coordinator.running?state.count+holders+1>8:state.count+holders>4)return false;
      for(unsigned other=0;other<state.seats;++other){const auto* held=counter(other,type);
        if(other!=seat&&held&&held->known&&held->value>0&&!edit(other,type,-held->value,now,reference,coupled))return false;}
      if(edit(seat,type,delta,now,reference,coupled))return true;
      if(previous>=0)edit(unsigned(previous),type,1,now,reference,coupled);
      return false;
    }
    return edit(seat,type,delta,now,reference,coupled);
  }
  // Partner (second commander) for a seat: own seat, or any seat when hosting.
  bool setPartnerFor(unsigned seat,bool enabled){
    if(coordinator.running&&seat<state.seats&&state.phase==SoulDialProtocol::Client::Joined&&!state.recovering)
      return coordinator.setPartner(state,seat,enabled);
    return int(seat)==state.selected&&setPartner(enabled);
  }
  // Game clock in ms since start (host timer frames / own start), 0 before.
  uint32_t elapsed(uint32_t now)const{
    if(!state.started)return 0;
    if(coordinator.running)return uint32_t(now-coordinator.startedAt);
    return state.elapsedAt?state.elapsedMs+uint32_t(now-state.elapsedAt):0;
  }
  // Pass on behalf of whoever holds the turn (override). Coordinator: advance.
  bool passAny(uint32_t now){
    if(coordinator.running){if(state.selected<0||!state.turnKnown||!coordinator.pass(state,now))return false;reconcile.until=0;return true;}
    return state.canPass()?pass(now):state.passOverride(now);
  }
  bool pass(uint32_t now){
    if(!state.canPass()||!(coordinator.running?coordinator.pass(state,now):state.passTurn(now)))return false;
    if(coordinator.running)reconcile.until=0;return true;
  }
  bool setTurnTracking(bool enabled,uint32_t now){return state.selected>=0&&(coordinator.running
    ?coordinator.setTurnPassing(state,enabled,state.selected,now):state.setTurnPassing(enabled,now));}
  bool setPartner(bool enabled){
    if(state.selected<0||state.recovering||state.phase!=SoulDialProtocol::Client::Joined)return false;
    if(coordinator.running)return coordinator.setPartner(state,state.selected,enabled);
    if(state.count>5)return false;Packet p=state.base(12,8);p.body[0]=state.selected;p.body[1]=enabled?2:1;
    state.queue(p);state.queue(p);state.commanderCount[state.selected]=p.body[1];state.wantCommanders();return true;
  }
  bool attack(unsigned target,const Damage& hit,uint32_t now){return damage.begin(state,coordinator.running?&coordinator:nullptr,target,hit,now);}
  void labels(const char* player,const char* deck="") {copy(name_,player);copy(deck_,deck,27);resetNames();}
  const SoulDialProtocol::Client::Counter* counter(unsigned seat,unsigned type,unsigned reference=255){
    return coordinator.running?coordinator.counter(state,seat,type,reference):state.counterFor(seat,type,reference);
  }
  uint32_t totalTurns()const{
    if(!state.started||!state.turnEnabled)return 0;
    const uint32_t n=SoulDialProtocol::Client::tableTurnCount(coordinator.running?coordinator.turnNumber:state.turnNumber,state.activePlayer,state.seats);
    return n>state.turnOriginSeat?n-state.turnOriginSeat:0;
  }
  bool restore(const SoulDialProtocol::ResumeTicket& t,uint32_t now){
    if(active()||t.self!=id_||!SoulDialProtocol::validResume(t))return false;
    coordinator={};lease={};damage={};resetNames();
    if(!state.resume(id_,t.host,t.key,t.stamp,t.term,t.seat,now,t.seats))return false;
    lease.managed=state.managedRoom=t.managedRoom;return true;
  }
  // Caller stores ticket.channel and ticket.mac from its actual radio binding.
  bool ticket(SoulDialProtocol::ResumeTicket& t)const{
    if(coordinator.running)return false; // a host resumes with restoreHost, never as a joiner
    if(state.selected<0||!state.started||state.recovering||state.host==id_)return false;
    t.self=id_;t.host=state.host;t.key=state.key;t.stamp=state.stamp;t.seat=state.selected;t.seats=state.seats;
    t.mixedRoom=true;t.managedRoom=state.managedRoom;
    for(unsigned i=0;i<3;++i)t.term[i]=state.context[i];return true;
  }
  // Host resume. A coordinator's whole room state is plain data: save it
  // (rate-limited) and restore it after a reboot so joined devices continue
  // with the same code, term, stamp and revisions. The caller must keep one
  // monotonic timeline: after a restore, pass now >= image.savedAt (e.g. a
  // clock offset), so every stored timestamp stays meaningful.
  struct HostImage {uint32_t magic=0,size=0,device=0,savedAt=0;SoulDialProtocol::Client state{};
    SoulDialProtocol::Host coordinator{};SoulDialProtocol::Lease lease{};char name[16]{},deck[28]{};};
  static constexpr uint32_t HostImageMagic=0x32484253u; // "SBH2" (optional counters)
  bool hostImage(HostImage& out,uint32_t now)const{
    if(!coordinator.running)return false;
    out=HostImage{};out.magic=HostImageMagic;out.size=sizeof(HostImage);out.device=id_;out.savedAt=now;
    out.state=state;out.coordinator=coordinator;out.lease=lease;
    for(unsigned i=0;i<16;++i)out.name[i]=name_[i];for(unsigned i=0;i<28;++i)out.deck[i]=deck_[i];return true;
  }
  // A value that changes whenever the room's meaningful state does (owners,
  // labels, life, counters, topology, turn): save on change, not on timers.
  uint32_t hostChangeKey(){
    if(!coordinator.running)return 0;
    uint32_t k=coordinator.stateHash(state);k=k*31u+coordinator.turnNumber;k=k*31u+state.activePlayer;
    k=k*31u+state.started;k=k*31u+state.turnEnabled;k=k*31u+state.domainClock;return k?k:1;
  }
  // snapshot=false: peers keep their copy and no full state burst is pushed
  // (a native Soul Dial re-ran its game-start screen on that burst mid-game).
  bool restoreHost(const HostImage& in,uint32_t now,bool snapshot=true){
    if(active()||in.magic!=HostImageMagic||in.size!=sizeof(HostImage)||in.device!=id_||!in.coordinator.running)return false;
    if(int32_t(now-in.savedAt)<0)return false; // the caller's clock must continue the saved timeline
    state=in.state;coordinator=in.coordinator;lease=in.lease;damage={};
    for(unsigned i=0;i<16;++i)name_[i]=in.name[i];name_[15]=0;for(unsigned i=0;i<28;++i)deck_[i]=in.deck[i];deck_[27]=0;
    state.count=state.head=state.tail=0;coordinator.snapshot=false;coordinator.snapshotAgain=false;coordinator.cursor=0;
    // Peers that outlived the restart may hold newer values: take them from their
    // digests (and, for 30 s, a turn they saw that this image missed).
    reconcile={};reconcile.until=(now+30000)?now+30000:1;
    reconcile.restoredAt=now;reconcile.probeAt=now+1500;reconcile.probes=2;
    if(snapshot)coordinator.requestSnapshot();namePart_=labelParts();return true;
  }
  // Best-effort intentional departure. Call before shutting down the radio.
  // Persistence policy is the application's responsibility (see integration).
  void leave(uint32_t now){
    if(coordinator.running){coordinator.exportState(state);sendLease(2,now);}
    Packet p=state.base(8);p.body[0]=state.seats;p.body[1]=state.selected>=0?state.selected:0;
    if(active()){uint8_t b[28];SoulDialProtocol::encode(p,b);for(unsigned i=0;i<3;++i)emit(b,sizeof(b));}
    coordinator={};lease={};damage={};state={};reconcile={};resetNames();
  }
  // Radio adapter must reject a changed MAC for an already-bound sender ID.
  // A newly observed coordinator lease is trusted only when its source MAC
  // matches the currently selected coordinator. Checksums are not authentication.
  bool receive(const uint8_t* bytes,size_t length,uint32_t now,bool trustedCoordinator=false){
    using namespace SoulDialProtocol;
    if(length==LeaseFrame::Size){
      LeaseFrame f;if(!LeaseFrame::decode(bytes,unsigned(length),f))return false;
      const uint32_t old=lease.coordinator;
      if(!lease.observe(state,f,now,trustedCoordinator,state.phase==SoulDialProtocol::Client::Joining&&state.managedRoom))return false;
      if(f.kind==1&&lease.coordinator==f.sender&&lease.generation==f.generation){
        if(coordinator.running&&lease.coordinator!=id_){coordinator.exportState(state);coordinator={};state.count=state.head=state.tail=0;}
        state.lastHost=now;state.hostMissing=false;
        if(old&&old!=lease.coordinator&&state.phase==SoulDialProtocol::Client::Joined&&state.selected>=0){
          state.continuityReady=state.backupReady();if(damage.active)damage.fail("Coordinator changed. Check totals.",true);
          state.count=state.head=state.tail=0;state.desiredSeat=state.selected;state.recovering=true;
          state.lifeReady[state.selected]=false;state.repairAttempts[state.selected]=0;state.joinAt=now;state.retries=0;state.hello(3);
        }
      }return true;
    }
    Packet p;if(decode(bytes,length,p)!=Result::Ok)return false;
    if(coordinator.running)return coordinator.receive(state,p,now,&reconcile);
    const bool accepted=state.receive(p,now);damage.observe(state,p);return accepted;
  }
  void tick(uint32_t now){
    using namespace SoulDialProtocol;
    if(lease.managed&&state.phase==SoulDialProtocol::Client::Joined&&state.started){
      if(!coordinator.running&&!state.backupReady()&&uint32_t(now-shadowAt_)>=1800&&state.count<3)
        if(state.requestState())shadowAt_=now;
      if(lease.elect(state,now,state.backupReady())&&coordinator.promote(state,now)){
        if(damage.active)damage.fail("Coordinator changed. Check totals.",true);sendLease(1,now);
      }
      if(coordinator.running){lease.lastLease=now;state.lastHost=now;coordinator.exportState(state);
        if(uint32_t(now-state.lastHello)>=2000&&state.count<7){state.hello();state.lastHello=now;}}
    }
    if(lease.managed&&uint32_t(now-lease.lastSend)>=500)sendLease(coordinator.running?1:0,now);
    if(coordinator.running&&reconcile.probes&&int32_t(now-reconcile.probeAt)>=0){
      // Once a peer is back after a restore, nudge it (twice) to report its values.
      bool back=false;for(const auto& q:coordinator.peers)back|=q.id&&int32_t(q.seen-reconcile.restoredAt)>0;
      if(back&&coordinator.retryLife(state,state.selected>=0?unsigned(state.selected):0)){--reconcile.probes;reconcile.probeAt=now+4000;}
    }
    if(coordinator.running)coordinator.tick(state,now);else state.tick(now);
    damage.tick(state,coordinator.running?&coordinator:nullptr,now);
    if(state.selected>=0){state.wantCommanders();state.wantExtras(now);sendName();}
    if(state.count&&uint32_t(now-lastSend_)>=20){Packet p;if(state.pop(p)){
      uint8_t bytes[PacketSize];encode(p,bytes);if(!emit(bytes,sizeof(bytes)))++sendFailures;lastSend_=now;}}
  }
  uint32_t sendFailures=0;
private:
  uint32_t id_,lastSend_=0,shadowAt_=0;Send send_;void* context_;
  bool edit(unsigned seat,unsigned type,int delta,uint32_t now,unsigned reference,bool coupled){
    return coordinator.running?coordinator.edit(state,seat,type,reference,delta,coupled)
      :state.changeCounterSeat(seat,type,reference,delta,now,coupled);
  }
  char name_[16]="Counter",deck_[28]="";unsigned namePart_=0;
  static void copy(char* out,const char* in,unsigned max=15){unsigned i=0;if(in)for(;i<max&&in[i];++i)out[i]=in[i];out[i]=0;}
  // Name: 3 five-byte parts. Deck: 3 parts, or up to 6 for labels over 15 bytes.
  unsigned labelParts()const{unsigned n=0;while(deck_[n])++n;return 3+(n>15?(n+4)/5:3);}
  void resetNames(){namePart_=0;}
  bool emit(const uint8_t* b,size_t n){return send_&&send_(b,n,context_);}
  void sendLease(uint8_t kind,uint32_t now){
    if(!lease.managed||state.phase!=SoulDialProtocol::Client::Joined||state.selected<0||!state.uuidKnown)return;
    auto f=lease.frame(state,coordinator.running||state.backupReady(),kind);uint8_t b[SoulDialProtocol::LeaseFrame::Size];
    f.encode(b);if(!emit(b,sizeof(b)))++sendFailures;lease.lastSend=now;
  }
  void sendName(){
    const unsigned parts=labelParts();
    if(namePart_>=parts||state.count>=4)return;
    const bool deck=namePart_>=3;const unsigned part=deck?namePart_-3:namePart_;const char* text=deck?deck_:name_;
    unsigned length=0;while(text[length])++length;
    if(coordinator.running){
      for(unsigned i=0;i<16;++i)coordinator.names[state.selected][i]=name_[i];
      for(unsigned i=0;i<28;++i)coordinator.decks[state.selected][i]=deck_[i];
      coordinator.nameLength[state.selected]=0;coordinator.deckLength[state.selected]=0;
      while(name_[coordinator.nameLength[state.selected]])++coordinator.nameLength[state.selected];
      while(deck_[coordinator.deckLength[state.selected]])++coordinator.deckLength[state.selected];
      coordinator.requestSnapshot();namePart_=parts;return;}
    Packet p=state.base(13,uint8_t((deck?2:1)|(part<<4)));p.body[0]=state.selected;p.body[1]=length;
    for(unsigned i=0;i<5&&part*5+i<length;++i)p.body[2+i]=text[part*5+i];if(state.queue(p))++namePart_;
  }
};
}
