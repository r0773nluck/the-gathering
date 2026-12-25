// SPDX-License-Identifier: MIT
#include <OpenLifeCounterEspNow.h>
using namespace OpenLifeCounter;
EspNowRadio radio;
Session* game=nullptr;
uint32_t shownAt=0;
char command[80];unsigned used=0;

void help(){Serial.println("l=list rooms; h HEXCODE SEATS=create (e.g. h 8428 4); j INDEX=join; c SEAT=claim 0..3; s=start; +=life up; -=life down; p=pass; q=leave; t=turn tracking; e=energy up; x=experience up; m=white mana up; o=poison up; k=partner toggle; L SEAT DELTA=host edits any seat life");}
void setup(){
  Serial.begin(115200);delay(1000);
  if(!radio.begin()){Serial.println("Radio failed. Use an ESP32 with Arduino-ESP32 3.x; disconnect Wi-Fi AP and restart.");return;}
  static Session session(radio.deviceId(),EspNowRadio::send,&radio);game=&session;
  game->labels("My Counter","My Deck");help();
}
void execute(){
  const uint32_t now=millis();unsigned value=0,seats=0;
  if(command[0]=='l'){for(unsigned i=0;i<8;++i){const auto& l=radio.lobbies[i];if(l.used)Serial.printf("%u: code %04X, %u seats, channel %u%s%s\n",i,l.announcement.sessionKey,l.announcement.body[0],l.channel,l.inGame()?", in game":"",l.stamp?", stamp known":"");}return;}
  bool ok=false;
  if(sscanf(command,"h %x %u",&value,&seats)==2){
    if(!value||value>65535||radio.codeSeen(value,now)){Serial.println("Invalid or occupied code. Listen for rooms first; choose another code.");return;}
    ok=radio.host(*game,seats,value,40,true,now);
  }else if(sscanf(command,"j %u",&value)==1)ok=radio.join(*game,value,now);
  else if(sscanf(command,"c %u",&value)==1)ok=game->claim(value,now);
  else if(command[0]=='L'){int delta=0;
    // Coordinator only: edit any assigned seat's life (native peers may too).
    if(sscanf(command,"L %u %d",&value,&delta)==2&&game->isCoordinator())ok=game->coordinator.edit(game->state,value,Life,255,delta,true);}
  else switch(command[0]){
    case 's':ok=game->start(now);break;
    case '+':ok=game->adjust(Life,1,now);break;
    case '-':ok=game->adjust(Life,-1,now);break;
    case 'p':ok=game->pass(now);break;
    case 't':ok=game->setTurnTracking(!game->state.turnEnabled,now);break;
    case 'e':ok=game->adjust(Energy,1,now);break;
    case 'x':ok=game->adjust(Experience,1,now);break;
    case 'm':ok=game->adjust(WhiteMana,1,now);break;
    case 'o':ok=game->adjust(Poison,1,now);break;
    case 'k':ok=game->state.selected>=0&&game->setPartner(game->state.commanderCount[game->state.selected]!=2);break;
    case 'q':game->leave(now);ok=true;break;
    default:help();return;
  }
  Serial.println(ok?"Requested. Watch the totals/phase for confirmation.":"Not available yet. Wait for sync, check turn/seat, then retry.");
}
void loop(){
  if(!game){delay(10);return;}
  radio.poll(*game,millis());
  while(Serial.available()){char ch=Serial.read();if(ch=='\r')continue;if(ch=='\n'){command[used]=0;if(used)execute();used=0;}else if(used<sizeof(command)-1)command[used++]=ch;}
  if(millis()-shownAt>=2000){shownAt=millis();const auto& s=game->state;
    Serial.printf("phase=%d coordinator=%d seat=%d started=%d recovering=%d active=%u totalTurns=%lu canPass=%d rxDrops=%lu txFailures=%lu rejected=%u\n",s.phase,game->isCoordinator(),s.selected,s.started,s.recovering,s.activePlayer,(unsigned long)game->totalTurns(),s.canPass(),(unsigned long)radio.drops,(unsigned long)game->sendFailures,s.rejectReason);
    for(unsigned i=0;i<s.seats;++i)Serial.printf("  seat %u owner=%08lX life=%d ready=%d poison=%d\n",i,(unsigned long)s.owner[i],s.life[i],s.lifeReady[i],s.poison[i].value);
  }
  delay(1);
}
