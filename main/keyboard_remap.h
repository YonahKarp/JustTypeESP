#pragma once
#include <array>
#include <cstdint>
#include <fstream>
#include <string>
#include "justtype/src/file_manager.h"

namespace keyboard_remap {
// A virtual usage represents a character override for one physical key.
constexpr uint8_t physical_keys[] = {
  0x29,0x3a,0x3b,0x3c,0x3d,0x3e,0x3f,0x40,0x41,0x42,0x43,0x44,0x45,0x49,0x4c,
  0x35,0x1e,0x1f,0x20,0x21,0x22,0x23,0x24,0x25,0x26,0x27,0x2d,0x2e,0x2a,
  0x2b,0x14,0x1a,0x08,0x15,0x17,0x1c,0x18,0x0c,0x12,0x13,0x2f,0x30,0x31,
  0x39,0x04,0x16,0x07,0x09,0x0a,0x0b,0x0d,0x0e,0x0f,0x33,0x34,0x28,
  0xe1,0x1d,0x1b,0x06,0x19,0x05,0x11,0x10,0x36,0x37,0x38,0xe5,0x52,
  0xe0,0xe2,0xe3,0x2c,0xe6,0xe7,0xe4,0x50,0x51,0x4f,0x4a,0x4d,0x4b,0x4e,0x64};
constexpr size_t key_count=sizeof(physical_keys);
struct Entry { uint8_t target=0; uint32_t plain=0, shifted=0; };
using Map=std::array<Entry,256>;
inline bool editing=false;
inline bool valid_codepoint(uint32_t c){return c==0 || (c>=32 && c<=0x10ffff && !(c>=0x7f && c<=0x9f) && !(c>=0xd800 && c<=0xdfff));}
inline Map defaults(){Map m{};for(unsigned i=0;i<256;++i)m[i].target=uint8_t(i);return m;}
inline Map active=defaults();
inline bool leaf_physical_key(uint8_t key){
  return key!=0x35 && !(key>=0x3a && key<=0x45) && key!=0x49 && key!=0x4c &&
         key!=0x4a && key!=0x4d && key!=0x4b && key!=0x4e && key!=0x64;
}
inline bool valid(const Map &map, std::string &error){
  bool seen[256]{};
  for(auto physical:physical_keys){const auto &e=map[physical];if(!valid_codepoint(e.plain)||!valid_codepoint(e.shifted) || (e.target && !((e.target>=4 && e.target<=0x73)||(e.target>=0xe0 && e.target<=0xe7)))){error="Invalid mapping";return false;}if(leaf_physical_key(physical) && !e.plain)seen[e.target]=true;}
  const struct {uint8_t code;const char *name;} required[]={ {0x50,"Left"},{0x4f,"Right"},{0x52,"Up"},{0x51,"Down"},{0x29,"Esc"},{0x28,"Enter"},{0x2a,"Backspace"} };
  for(const auto &r:required)if(!seen[r.code]){error=std::string("Required: ")+r.name;return false;}
  if(!seen[0xe0]&&!seen[0xe4]){error="Required: Ctrl";return false;}
  if(!seen[0xe1]&&!seen[0xe5]){error="Required: Shift";return false;}
  if(!seen[0xe2]&&!seen[0xe6]){error="Required: Alt";return false;}
  if(!seen[0xe3]&&!seen[0xe7]){error="Required: Menu";return false;}
  error.clear();return true;
}
inline bool save(const Map &map){
  std::string error;if(!valid(map,error))return false;
  std::ofstream out("/spiffs/user_files/.keymap.tmp");out<<"LEAF_KEYMAP_1\n";
  for(auto key:physical_keys){const auto &e=map[key];out<<int(key)<<' '<<int(e.target)<<' '<<e.plain<<' '<<e.shifted<<'\n';}
  out.close();if(!out || !replace_saved_file("/spiffs/user_files/.keymap.tmp","/spiffs/user_files/.keymap"))return false;
  active=map;return true;
}
inline void load(){
  active=defaults();recover_saved_file("/spiffs/user_files/.keymap");
  std::ifstream in("/spiffs/user_files/.keymap");std::string magic;if(!(in>>magic)||magic!="LEAF_KEYMAP_1")return;
  auto map=defaults();bool seen[256]{};unsigned key,target;uint32_t plain,shifted;
  for(size_t i=0;i<key_count;++i){if(!(in>>key>>target>>plain>>shifted)||key>255||target>255||seen[key])return;
    bool known=false;for(auto k:physical_keys)if(k==key)known=true;if(!known)return;
    seen[key]=true;map[key]={uint8_t(target),plain,shifted};}
  std::string error;if(valid(map,error))active=map;
}
inline int index(uint8_t physical){for(size_t i=0;i<key_count;++i)if(physical_keys[i]==physical)return int(i);return -1;}
inline uint8_t source(uint8_t virtual_key){const int i=int(virtual_key)-0x80;return i>=0 && i<int(key_count) ? physical_keys[i] : 0;}
inline std::string utf8(uint32_t c){std::string s;if(c<0x80)s+=char(c);else if(c<0x800){s+=char(0xc0|(c>>6));s+=char(0x80|(c&63));}else if(c<0x10000){s+=char(0xe0|(c>>12));s+=char(0x80|((c>>6)&63));s+=char(0x80|(c&63));}else{s+=char(0xf0|(c>>18));s+=char(0x80|((c>>12)&63));s+=char(0x80|((c>>6)&63));s+=char(0x80|(c&63));}return s;}
inline void transform(const uint8_t raw[8],uint8_t out[8]){
  for(int i=0;i<8;++i)out[i]=0;
  unsigned count=2;
  auto add=[&](uint8_t key){const int slot=index(key);const auto &e=active[key];
    uint8_t target=(slot>=0 && (e.plain||e.shifted))?uint8_t(0x80+slot):e.target;
    if(target>=0xe0 && target<=0xe7)out[0]|=uint8_t(1u<<(target-0xe0));
    else if(target && count<8)out[count++]=target;};
  for(unsigned i=0;i<8;++i)if(raw[0]&(1u<<i))add(uint8_t(0xe0+i));
  for(int i=2;i<8;++i)if(raw[i])add(raw[i]);
}
}
