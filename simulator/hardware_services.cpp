// Content has a browser transport; physical radios and Google backup remain
// unavailable in this client-only demo.
#include "backup/backup.h"
#include "content.h"
#include "content_browser.h"
#include "backup/storage.h"
#include "serial_export.h"
namespace backup {
Progress progress() { return {}; }
Status status() { Status s; s.message = "Unavailable in browser simulator"; s.wifi_message = s.message; return s; }
WifiCredentials wifi_credentials() { return {}; }
bool test_saved_wifi() { return false; }
bool scan_wifi() { return false; }
void init() { browser_content::init(); }
void shutdown() {}
bool pending_storage() { return false; }
void tick(EditorState&) { browser_content::tick(); }
void note_input() {}
void before_storage_mutation() {}
void request_now() {}
void request_content() { browser_content::request(); }
void request_verify() {}
bool mark_document_dirty(const std::string&) { return true; }
bool mark_tree_dirty() { return true; }
void request_link() {}
void forget_google() {}
void set_automatic(bool) {}
bool configure_wifi(const std::string&, const std::string&) { return false; }
}
namespace leaf_backup {
// Persistence calls must succeed locally even though cloud backup is absent.
bool storage_mark_dirty(const std::string&) { return true; }
bool storage_mark_tree_dirty() { return true; }
}
namespace serial_export {
bool init() { return true; }
bool requested() { return false; }
void send_documents(const char*, bool) {}
}

#include "ble_keyboard.h"
namespace bluetooth_settings {
bool devices(std::vector<Address> &out) { out.clear(); return false; }
bool forget(const Address &) { return false; }
Removal removal() { return Removal::Idle; }
}

#include <emscripten.h>
EM_JS(int, browser_zone_offset, (double timestamp, const char *zone), {
  const f=new Intl.DateTimeFormat('en-GB',{timeZone:UTF8ToString(zone),year:'numeric',month:'2-digit',day:'2-digit',hour:'2-digit',minute:'2-digit',second:'2-digit',hourCycle:'h23'});
  const p=Object.fromEntries(f.formatToParts(new Date(timestamp*1000)).map(x=>[x.type,x.value]));
  return Math.round((Date.UTC(+p.year,+p.month-1,+p.day,+p.hour,+p.minute,+p.second)/1000-Math.floor(timestamp))/60);
});
