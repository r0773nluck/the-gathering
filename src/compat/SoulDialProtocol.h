// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>

// Independent interoperability implementation. No manufacturer firmware or credentials.
// Initial public draft supports the tested v5 life-counter subset.
namespace SoulDialProtocol {
constexpr size_t PacketSize = 28;
enum class Result { Ok, Length, Magic, Version, Checksum, MessageType, Frame };
inline const char* messageName(uint8_t type) {
  static const char* const names[] = {
    "UNKNOWN", "HELLO", "HOST_ANNOUNCE", "JOIN_REQUEST", "JOIN_ACCEPT",
    "FULL_STATE", "DELTA_EVENT", "HEARTBEAT", "LEAVE", "RESYNC_REQUEST",
    "FULL_STATE_COUNTERS", "INTENT_DELTA", "LOBBY_EVENT", "LOBBY_TEXT",
    "JOIN_REJECTED", "TIMER_STATE", "DOMAIN_VALUE", "DOMAIN_COMMIT",
    "DOMAIN_SUMMARY", "DOMAIN_REPAIR_REQUEST", "DOMAIN_SNAPSHOT",
    "WIFI_CREDENTIAL", "WIFI_CREDENTIAL_REQUEST", "DISCOVERY_TEXT",
    "PEER_CAPS", "POWER_TIMING", "COUNTER_TOPOLOGY", "GAME_UUID",
    "GAME_TYPE_DEF", "GAME_TYPE_REQUEST", "GAME_TYPE_ID", "DND_PARTY_STATUS",
    "DND_PARTY_NAME", "UNMAPPED_33", "W40K_STATE", "W40K_NAME"
  };
  return type < sizeof(names)/sizeof(names[0]) ? names[type] : names[0];
}
inline uint16_t le16(const uint8_t* p) { return uint16_t(p[0]) | uint16_t(p[1]) << 8; }
inline uint32_t le32(const uint8_t* p) {
  return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
struct Packet {
  uint8_t type, flags;
  uint16_t sessionKey; // Matching key at bytes 5-6; exact lifetime still under study.
  uint32_t senderId;
  uint16_t sequence;
  uint8_t context[5]; // Bytes 13-17: retain without assigning unverified meanings.
  uint8_t body[9]; // Message-specific bytes 18-26.
};
inline Result decode(const uint8_t* p, size_t n, Packet& out) {
  if (!p || n != PacketSize) return Result::Length;
  if (p[0] != 0x53 || p[1] != 0x44) return Result::Magic;
  // Firmware accepts 3..5, but only version 5 is implemented here.
  if (p[2] != 5) return Result::Version;
  uint8_t sum=0;
  for (size_t i=0;i<n;++i) sum ^= p[i];
  if (sum) return Result::Checksum;
  // Another captured unit sends type 33. Preserve its valid envelope but never
  // assign counter/session semantics to that currently unmapped message.
  if (!p[3] || p[3] > 35) return Result::MessageType;
  Packet value{};
  value.type=p[3]; value.flags=p[4]; value.sessionKey=le16(p+5);
  value.senderId=le32(p+7); value.sequence=le16(p+11);
  for (size_t i=0;i<5;++i) value.context[i]=p[13+i];
  for (size_t i=0;i<9;++i) value.body[i]=p[18+i];
  out=value;
  return Result::Ok;
}
inline void put16(uint8_t* p,uint16_t v){p[0]=v;p[1]=v>>8;}
// Message families whose sequence field carries the room session stamp and
// whose context bytes 13-15 must match the room term (firmware mask 0x7f1fbd60).
inline bool stampedType(uint8_t type){return type<=30&&((0x7f1fbd60u>>type)&1);}
// Room beacons. A lobby host sends HOST_ANNOUNCE (2). A host whose room is in
// game (Soul Dial 674f32b9 rooms are in game from creation) sends only the
// HEARTBEAT (7, flags bit 7) with the same seats/active/owned-mask prefix and
// body5 = mode | 0x80 when a seat is free. Neither carries the session stamp.
inline bool roomBeacon(const Packet& p){
  return (p.type==2||(p.type==7&&(p.flags&0x80)))&&p.body[0]>=1&&p.body[0]<=6;
}
// PEER_CAPS (24/flags 1), 674f32b9 layout: body0-1 device profile word (0),
// body2 bit0 option, body3 = 10, body4 = 1, body5-6 capability bits. A native
// host with extended counter types (>15) rejects (type 14, reason 0xf0) a
// fresh join unless the joiner's last caps include CapExtendedCounters.
constexpr uint16_t CapBase=0x0001,CapExtendedCounters=0x0100;
constexpr uint16_t LibraryCaps=CapBase|CapExtendedCounters;
constexpr uint8_t RejectCapabilities=0xf0;
inline void put32(uint8_t* p,uint32_t v){for(unsigned i=0;i<4;++i)p[i]=v>>(8*i);}
inline void encode(const Packet& p,uint8_t (&out)[PacketSize]) {
  out[0]=0x53;out[1]=0x44;out[2]=5;out[3]=p.type;out[4]=p.flags;
  put16(out+5,p.sessionKey);put32(out+7,p.senderId);put16(out+11,p.sequence);
  for(unsigned i=0;i<5;++i)out[13+i]=p.context[i];
  for(unsigned i=0;i<9;++i)out[18+i]=p.body[i];
  out[27]=0;for(unsigned i=0;i<27;++i)out[27]^=out[i];
}
// Extract only the single public ESP-NOW vendor element used in the capture.
// Do not interpret driver tail bytes as FCS. Protected/fragmented formats are
// deliberately unsupported rather than misreading them as plaintext packets.
inline Result decodeFrame(const uint8_t* f, size_t n, Packet& out) {
  if (!f || n<39+PacketSize || (f[0]&0xfc)!=0xd0 || (f[1]&0x40) ||
      f[24]!=127 || f[25]!=0x18 || f[26]!=0xfe || f[27]!=0x34 ||
      f[32]!=221 || f[33]!=5+PacketSize ||
      f[34]!=0x18 || f[35]!=0xfe || f[36]!=0x34 || f[37]!=4 ||
      (f[38]!=1 && f[38]!=2)) return Result::Frame;
  return decode(f+39,PacketSize,out);
}
struct Lobby {
  bool used;
  uint16_t sessionKey;
  uint32_t hostId, lastSeenMs;
  uint16_t sequence;
  uint8_t channel, seats, seatIndexRaw, ownedSeatMask;
};
template<size_t Capacity=8> struct LobbyTable {
  static_assert(Capacity>0, "Lobby table must have capacity");
  Lobby entries[Capacity]{};
  bool observe(const Packet& p, uint8_t channel, uint32_t now) {
    if (!roomBeacon(p) || !p.senderId || !channel || channel>13) return false;
    size_t chosen=Capacity, oldest=0;
    uint32_t age=0;
    for (size_t i=0;i<Capacity;++i) {
      if (entries[i].used && entries[i].hostId==p.senderId && entries[i].sessionKey==p.sessionKey) { chosen=i; break; }
      if (!entries[i].used && chosen==Capacity) chosen=i;
      const uint32_t a=now-entries[i].lastSeenMs;
      if (a>=age) { age=a; oldest=i; }
    }
    if (chosen==Capacity) chosen=oldest;
    entries[chosen]={true,p.sessionKey,p.senderId,now,p.sequence,channel,p.body[0],p.body[1],p.body[2]};
    return true;
  }
  void expire(uint32_t now, uint32_t timeoutMs=15000) {
    for (auto& entry:entries) if (entry.used && uint32_t(now-entry.lastSeenMs)>=timeoutMs) entry.used=false;
  }
};
}
