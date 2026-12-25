// SPDX-License-Identifier: MIT
#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "OpenLifeCounterMultiplayer.h"

namespace OpenLifeCounter {
// Arduino-ESP32 3.x adapter, one instance per radio. Does not connect to an AP.
// The callback only copies bounded frames. All parsing/state runs in poll().
class EspNowRadio {
public:
  // announcement is the latest HOST_ANNOUNCE (2) or in-game HEARTBEAT (7).
  // stamp/term: session stamp and room term from the host's stamped messages.
  struct Lobby {bool used=false;Packet announcement{};uint8_t mac[6]{};uint8_t channel=1;uint32_t seen=0;
    uint16_t stamp=0;uint8_t term[3]{};bool inGame()const{return announcement.type==7;}
    // While hopping, frames from channel 1 are also received (weaker) when
    // tuned to 2-5. Keep the strongest RSSI per tuned channel; channel = best.
    int8_t rssi[12]={-128,-128,-128,-128,-128,-128,-128,-128,-128,-128,-128,-128};
    void heard(uint8_t ch,int8_t level){if(ch<1||ch>11)return;if(level>rssi[ch])rssi[ch]=level;
      uint8_t best=channel;for(uint8_t c=1;c<=11;++c)if(rssi[c]>rssi[best])best=c;channel=best;}};
  Lobby lobbies[8]{};uint32_t drops=0,hostMacDrops=0,bindingDrops=0;
  // false: stay on the current channel while idle (no discovery hopping).
  // Required while a soft AP serves clients on the same radio.
  bool hopping=true;
  // Optional diagnostics: called from poll() for every decoded room frame.
  void (*tap)(const SoulDialProtocol::Packet& p,const uint8_t* mac,int8_t rssi)=nullptr;
  // withAp: run ESP-NOW beside a soft AP (WIFI_AP_STA). Start the soft AP on
  // the same channel first. Channel changes then deauthenticate AP clients.
  bool begin(uint8_t channel=1,bool withAp=false){
    if(instance_||channel<1||channel>11||WiFi.status()==WL_CONNECTED)return false;
    if(!WiFi.mode(withAp?WIFI_AP_STA:WIFI_STA))return false;withAp_=withAp;
    WiFi.setAutoReconnect(false);WiFi.disconnect(false,false);
    if(esp_wifi_set_ps(WIFI_PS_NONE)!=ESP_OK||esp_wifi_set_channel(channel,WIFI_SECOND_CHAN_NONE)!=ESP_OK)return false;
    if(esp_now_init()!=ESP_OK)return false;
    instance_=this;channel_=channel;esp_wifi_get_mac(WIFI_IF_STA,ownMac_);esp_now_peer_info_t p{};
    memset(p.peer_addr,255,6);p.ifidx=WIFI_IF_STA;p.channel=0;p.encrypt=false;
    if(esp_now_add_peer(&p)!=ESP_OK||esp_now_register_recv_cb(onReceive)!=ESP_OK){end();return false;}
    return true;
  }
  void end(){if(instance_==this){esp_now_unregister_recv_cb();esp_now_deinit();instance_=nullptr;}}
  // Several Sessions may share one radio ("virtual devices", e.g. one per
  // phone): deviceId(k) gives each its own stable sender id. With loopback on,
  // every sent frame is also delivered to this radio's other sessions, which
  // ESP-NOW itself never does for a device's own broadcasts.
  bool loopback=false;
  uint32_t deviceId(unsigned k)const{const uint32_t base=deviceId();if(!k||!base)return base;
    uint32_t id=base^(uint32_t(k)<<20)^(uint32_t(k)*0x9e37u);return id&&id!=base?id:base^0x00f00001u;}
  uint32_t deviceId()const{uint8_t mac[6];if(esp_wifi_get_mac(WIFI_IF_STA,mac)!=ESP_OK)return 0;
    uint32_t id=0x44470000u^(uint32_t(mac[2])<<24)^(uint32_t(mac[3])<<16)^(uint32_t(mac[4])<<8)^mac[5];return id?id:1;}
  static bool send(const uint8_t* b,size_t n,void* context){auto* self=static_cast<EspNowRadio*>(context);
    if(!self||instance_!=self)return false;const uint8_t all[6]={255,255,255,255,255,255};
    if(self->loopback&&(n==28||n==52))self->enqueue(b,int(n),self->ownMac_,-30);
    return esp_now_send(all,b,n)==ESP_OK;}
  bool join(Session& s,unsigned index,uint32_t now){
    if(index>=8||!lobbies[index].used||uint32_t(now-lobbies[index].seen)>=15000)return false;
    auto& l=lobbies[index];if(!setChannel(l.channel))return false;
    if(!s.join(l.announcement,now,l.stamp?l.term:nullptr,l.stamp))return false;memcpy(hostMac_,l.mac,6);clearBindings();return true;
  }
  bool restore(Session& s,const SoulDialProtocol::ResumeTicket& t,uint32_t now){
    if(!SoulDialProtocol::validResume(t)||!setChannel(t.channel)||!s.restore(t,now))return false;
    memcpy(hostMac_,t.mac,6);clearBindings();return true;
  }
  bool ticket(const Session& s,SoulDialProtocol::ResumeTicket& t)const{
    if(!s.ticket(t))return false;t.channel=channel_;memcpy(t.mac,hostMac_,6);return SoulDialProtocol::validResume(t);}
  // Discover channels 1..11 only while idle. After joining/hosting stay fixed.
  void poll(Session& s,uint32_t now){Session* one[1]={&s};poll(one,1,now);}
  // All sessions sharing this radio. Lobbies are observed even while in a
  // room (the list stays fresh, and a second session can join the same room).
  void poll(Session* const* list,unsigned n,uint32_t now){
    bool anyActive=false;for(unsigned i=0;i<n;++i)anyActive|=list[i]&&list[i]->active();
    Frame f;while(pop(f)){
      if(f.length==28){Packet p;if(SoulDialProtocol::decode(f.bytes,f.length,p)!=SoulDialProtocol::Result::Ok)continue;
        if(SoulDialProtocol::roomBeacon(p))observeLobby(p,f,now);else observeRoomTraffic(p,f,now);
        if(tap)tap(p,f.mac,f.rssi);
        if(!checkBinding(p.senderId,f.mac)){++bindingDrops;continue;}
        for(unsigned i=0;i<n;++i){Session* s=list[i];if(!s||!s->active())continue;
          if(!s->isCoordinator()&&p.senderId==s->state.host&&memcmp(f.mac,hostMac_,6)){++hostMacDrops;continue;}
          const bool accepted=s->receive(f.bytes,f.length,now,!memcmp(f.mac,hostMac_,6));
          if(accepted&&(s->state.isPeer(p.senderId)||(s->isCoordinator()&&s->coordinator.admitted(p.senderId))))bind(p.senderId,f.mac);
        }
      }else{
        SoulDialProtocol::LeaseFrame lease;
        if(!SoulDialProtocol::LeaseFrame::decode(f.bytes,f.length,lease)||!checkBinding(lease.sender,f.mac))continue;
        for(unsigned i=0;i<n;++i){Session* s=list[i];if(!s||!s->active())continue;
          if(s->receive(f.bytes,f.length,now,!memcmp(f.mac,hostMac_,6))&&lease.kind==1&&s->lease.coordinator==lease.sender)
            memcpy(hostMac_,f.mac,6);}
      }
    }
    for(auto& l:lobbies)if(l.used&&uint32_t(now-l.seen)>=15000)l.used=false;
    // A native in-game host beacons only every ~8 s but sends POWER_TIMING /
    // PEER_CAPS more often: dwell on a channel with such traffic.
    if(hopping&&!anyActive&&uint32_t(now-hopAt_)>=450&&int32_t(now-holdUntil_)>=0){setChannel(channel_>=11?1:channel_+1);hopAt_=now;}
    for(unsigned i=0;i<n;++i)if(list[i])list[i]->tick(now);
  }
  // A second session joins the room another session is already in (same
  // host, channel and bindings): no channel change, bindings kept.
  bool joinSame(Session& s,unsigned index,uint32_t now){
    if(index>=8||!lobbies[index].used||uint32_t(now-lobbies[index].seen)>=15000)return false;
    auto& l=lobbies[index];
    // When another session hosts this room, its frames come from our own MAC.
    bool none=true;for(unsigned i=0;i<6;++i)none&=!hostMac_[i];if(none)memcpy(hostMac_,l.mac,6);
    return s.join(l.announcement,now,l.stamp?l.term:nullptr,l.stamp);
  }
  // Host must be on channel 1 before creating a room.
  bool host(Session& s,unsigned seats,uint16_t code,int life,bool turns,uint32_t now){
    if(s.active()||!setChannel(1))return false;clearBindings();memset(hostMac_,0,6);
    return s.host(seats,code,life,turns,esp_random(),now);
  }
  uint8_t channel()const{return channel_;}
  // Retune the radio (and a soft AP sharing it). Not while in a session.
  bool tune(uint8_t ch){return ch>=1&&ch<=11&&setChannel(ch);}
  bool codeSeen(uint16_t code,uint32_t now)const{for(const auto& l:lobbies)if(l.used&&l.announcement.sessionKey==code&&uint32_t(now-l.seen)<15000)return true;return false;}
private:
  struct Frame{uint8_t bytes[52],mac[6],length=0,channel=1;int8_t rssi=-128;};
  struct Binding{uint32_t id=0;uint8_t mac[6]{};};Binding bindings_[8]{};
  Frame frames_[48]{};unsigned head_=0,tail_=0,count_=0;uint8_t hostMac_[6]{},ownMac_[6]{},channel_=1;bool withAp_=false;uint32_t hopAt_=0,holdUntil_=0;
  portMUX_TYPE mux_=portMUX_INITIALIZER_UNLOCKED;
  static EspNowRadio* instance_;
  static void onReceive(const esp_now_recv_info_t* info,const uint8_t* b,int n){
    auto* self=instance_;if(!self||!info||!info->src_addr||!b||(n!=28&&n!=52))return;
    self->enqueue(b,n,info->src_addr,info->rx_ctrl?int8_t(info->rx_ctrl->rssi):-128);
  }
  void enqueue(const uint8_t* b,int n,const uint8_t* mac,int8_t rssi){
    portENTER_CRITICAL(&mux_);
    if(count_==48){++drops;portEXIT_CRITICAL(&mux_);return;}
    auto& f=frames_[head_];memcpy(f.bytes,b,n);memcpy(f.mac,mac,6);f.length=uint8_t(n);f.channel=channel_;/*tuned channel; rx_ctrl->channel reported 2/3 for channel-1 frames*/f.rssi=rssi;
    head_=(head_+1)%48;++count_;portEXIT_CRITICAL(&mux_);
  }
  bool pop(Frame& f){portENTER_CRITICAL(&mux_);if(!count_){portEXIT_CRITICAL(&mux_);return false;}
    f=frames_[tail_];tail_=(tail_+1)%48;--count_;portEXIT_CRITICAL(&mux_);return true;}
  // A soft AP follows the radio channel; its stations must be dropped first.
  bool setChannel(uint8_t ch){if(ch==channel_)return true;if(withAp_)esp_wifi_deauth_sta(0);
    if(esp_wifi_set_channel(ch,WIFI_SECOND_CHAN_NONE)!=ESP_OK)return false;channel_=ch;return true;}
  void clearBindings(){for(auto& b:bindings_)b=Binding{};}
  bool checkBinding(uint32_t id,const uint8_t* mac)const{for(const auto& b:bindings_)if(b.id==id)return !memcmp(b.mac,mac,6);return true;}
  void bind(uint32_t id,const uint8_t* mac){for(auto& b:bindings_)if(b.id==id)return;for(auto& b:bindings_)if(!b.id){b.id=id;memcpy(b.mac,mac,6);return;}}
  void observeLobby(const Packet& p,const Frame& f,uint32_t now){
    if(!SoulDialProtocol::Client::validSeats(p.body[0])||f.channel<1||f.channel>11)return;
    unsigned slot=8;for(unsigned i=0;i<8;++i)if(lobbies[i].used&&lobbies[i].announcement.senderId==p.senderId&&lobbies[i].announcement.sessionKey==p.sessionKey){slot=i;break;}
    if(slot==8)for(unsigned i=0;i<8;++i)if(!lobbies[i].used||uint32_t(now-lobbies[i].seen)>=15000){slot=i;break;}
    if(slot==8)return;auto& l=lobbies[slot];
    if(!l.used||l.announcement.senderId!=p.senderId||l.announcement.sessionKey!=p.sessionKey){l=Lobby{};l.channel=f.channel;}
    l.used=true;l.announcement=p;l.heard(f.channel,f.rssi);l.seen=now;memcpy(l.mac,f.mac,6);
  }
  // Learn the room stamp/term from a listed host's stamped traffic (674f32b9
  // POWER_TIMING 25 / PEER_CAPS 24) and keep its lobby entry fresh.
  void observeRoomTraffic(const Packet& p,const Frame& f,uint32_t now){
    if(!SoulDialProtocol::stampedType(p.type)||!p.sequence||(!p.context[0]&&!p.context[1]&&!p.context[2]))return;
    for(auto& l:lobbies)if(l.used&&l.announcement.senderId==p.senderId&&l.announcement.sessionKey==p.sessionKey&&!memcmp(l.mac,f.mac,6)){
      l.stamp=p.sequence;memcpy(l.term,p.context,3);l.heard(f.channel,f.rssi);l.seen=now;return;}
    if(p.type==24||p.type==25)holdUntil_=now+9000;
  }
};
}
