#pragma once
#include <atomic>
#include <ctime>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include "justtype/src/file_manager.h"
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#include <sys/time.h>

namespace leaf_clock {
struct Zone { const char *name; const char *posix; const char *iana; };
inline constexpr Zone zones[]={
  {"US Eastern", "EST5EDT,M3.2.0/2,M11.1.0/2", "America/New_York"},
  {"US Central", "CST6CDT,M3.2.0/2,M11.1.0/2", "America/Chicago"},
  {"US Mountain", "MST7MDT,M3.2.0/2,M11.1.0/2", "America/Denver"},
  {"US Arizona", "MST7", "America/Phoenix"},
  {"US Pacific", "PST8PDT,M3.2.0/2,M11.1.0/2", "America/Los_Angeles"},
  {"Alaska", "AKST9AKDT,M3.2.0/2,M11.1.0/2", "America/Anchorage"},
  {"Hawaii", "HST10", "Pacific/Honolulu"},
  {"Atlantic Canada", "AST4ADT,M3.2.0/2,M11.1.0/2", "America/Halifax"},
  {"Newfoundland", "NST3:30NDT,M3.2.0/2,M11.1.0/2", "America/St_Johns"},
  {"Brazil (Sao Paulo)", "BRT3", "America/Sao_Paulo"},
  {"UTC", "UTC0", "Etc/UTC"},
  {"UK / Ireland", "GMT0BST,M3.5.0/1,M10.5.0/2", "Europe/London"},
  {"Central Europe", "CET-1CEST,M3.5.0/2,M10.5.0/3", "Europe/Paris"},
  {"Eastern Europe", "EET-2EEST,M3.5.0/3,M10.5.0/4", "Europe/Helsinki"},
  {"South Africa", "SAST-2", "Africa/Johannesburg"},
  {"Turkey", "TRT-3", "Europe/Istanbul"},
  {"Moscow", "MSK-3", "Europe/Moscow"},
  {"Gulf (Dubai)", "GST-4", "Asia/Dubai"},
  {"India", "IST-5:30", "Asia/Kolkata"},
  {"Nepal", "NPT-5:45", "Asia/Kathmandu"},
  {"Bangladesh", "BST-6", "Asia/Dhaka"},
  {"Thailand", "ICT-7", "Asia/Bangkok"},
  {"China / Singapore", "CST-8", "Asia/Shanghai"},
  {"Japan / Korea", "JST-9", "Asia/Tokyo"},
  {"Australia Western", "AWST-8", "Australia/Perth"},
  {"Australia Central", "ACST-9:30ACDT,M10.1.0/2,M4.1.0/3", "Australia/Adelaide"},
  {"Australia Eastern", "AEST-10AEDT,M10.1.0/2,M4.1.0/3", "Australia/Sydney"},
  {"Queensland", "AEST-10", "Australia/Brisbane"},
  {"New Zealand", "NZST-12NZDT,M9.5.0/2,M4.1.0/3", "Pacific/Auckland"}
};
inline constexpr int zone_count=sizeof(zones)/sizeof(zones[0]);
inline int zone_index=0;
inline void apply_zone(int index){zone_index=index;setenv("TZ",zones[index].posix,1);tzset();}
inline void load_zone(){
  recover_saved_file("/spiffs/user_files/.timezone");std::ifstream in("/spiffs/user_files/.timezone");std::string name;std::getline(in,name);
  int index=0;for(int i=0;i<zone_count;++i)if(name==zones[i].iana){index=i;break;}apply_zone(index);
}
inline bool set_zone(int index){
  if(index<0 || index>=zone_count)return false;
  if(index==zone_index)return true;
  std::ofstream out("/spiffs/user_files/.timezone.tmp");out<<zones[index].iana<<'\n';out.close();
  if(!out || !replace_saved_file("/spiffs/user_files/.timezone.tmp","/spiffs/user_files/.timezone"))return false;
  apply_zone(index);return true;
}
#ifdef __EMSCRIPTEN__
extern "C" int browser_zone_offset(double timestamp,const char *zone);
#endif
#ifdef __EMSCRIPTEN__
inline std::atomic<bool> valid{true}; // The browser supplies its local clock.
inline std::atomic<long long> offset{0};
#else
inline std::atomic<bool> valid{false};
#endif
inline std::atomic<bool> network_synced{false};
inline void mark_synced(){valid.store(true);network_synced.store(true);}
inline bool synced(){return network_synced.load();}
inline bool available(){return valid.load();}
inline std::time_t now(){
  const auto system=std::time(nullptr);
#ifdef __EMSCRIPTEN__
  return system+offset.load();
#else
  return system;
#endif
}
inline bool local(std::tm &result){auto value=now();
#ifdef __EMSCRIPTEN__
  value+=browser_zone_offset(double(value),zones[zone_index].iana)*60;
  return gmtime_r(&value,&result)!=nullptr;
#else
  return localtime_r(&value,&result)!=nullptr;
#endif
}
inline bool set(int hour,int minute){
  if(synced() || hour<0 || hour>23 || minute<0 || minute>59)return false;
  std::tm current{};if(!local(current))return false;
  current.tm_hour=hour;current.tm_min=minute;current.tm_sec=0;current.tm_isdst=-1;
#ifdef __EMSCRIPTEN__
  const auto wall=timegm(&current);if(wall==std::time_t(-1))return false;
  auto target=wall-browser_zone_offset(double(now()),zones[zone_index].iana)*60;
  target=wall-browser_zone_offset(double(target),zones[zone_index].iana)*60;
  offset.store(static_cast<long long>(target)-static_cast<long long>(std::time(nullptr)));
#else
  const auto target=std::mktime(&current);if(target==std::time_t(-1))return false;
  timeval tv{};tv.tv_sec=target;if(settimeofday(&tv,nullptr)!=0)return false;
#endif
  valid.store(true);return true;
}
}
