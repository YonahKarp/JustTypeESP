#include "keyboard_remap_ui.h"
#include "keyboard_remap.h"
#include "keyboard_accent_choices.h"
#include "keyboard_input.h"
#include "editor.h"
#include "international_font.h"
#include "spelling/unicode_word.h"
#include "theme.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace keyboard_remap_ui {
namespace {
struct Choice { std::string label; uint8_t target; uint32_t character; };
lv_obj_t *panel=nullptr,*popup=nullptr,*search_label=nullptr,*popup_title=nullptr,*hint=nullptr,*assignment=nullptr;
lv_obj_t *buttons[keyboard_remap::key_count]{},*labels[keyboard_remap::key_count]{},*choices_ui[6]{},*footer[3]{};
keyboard_remap::Map draft;
EditorState *editor=nullptr;
int selected=0,footer_selection=0,layer=0,result=0;
std::string query;
std::vector<Choice> choices;

std::string key_name(uint8_t key) {
  if(key>=4 && key<=29)return std::string(1,char('A'+key-4));
  if(key>=0x1e && key<=0x26)return std::string(1,char('1'+key-0x1e));
  if(key==0x27)return "0";
  if(key>=0x3a && key<=0x45)return "F"+std::to_string(key-0x39);
  switch(key){case 0x29:return "Esc";case 0x35:return "`";case 0x2d:return "-";case 0x2e:return "=";
    case 0x2a:return "Bksp";case 0x2b:return "Tab";case 0x2f:return "[";case 0x30:return "]";
    case 0x31:return "\\";case 0x39:return "Caps";case 0x33:return ";";case 0x34:return "'";
    case 0x28:return "Enter";case 0xe1:return "LShift";case 0xe5:return "RShift";case 0x36:return ",";
    case 0x37:return ".";case 0x38:return "/";case 0x52:return "Up";case 0xe0:return "LCtrl";case 0xe4:return "RCtrl";
    case 0xe2:return "LAlt";case 0xe6:return "RAlt";case 0xe3:return "LMenu";case 0xe7:return "RMenu";case 0x2c:return "Space";
    case 0x50:return "Left";case 0x51:return "Down";case 0x4f:return "Right";case 0x49:return "Ins";
    case 0x4c:return "Del";case 0x4a:return "Home";case 0x4d:return "End";case 0x4b:return "PgUp";
    case 0x4e:return "PgDn";case 0x64:return "ISO";default:return "Key";}
}
std::string lower(std::string s){for(char &c:s)c=char(std::tolower(static_cast<unsigned char>(c)));return s;}
std::string grid_name(uint8_t key) {
  switch(key){case 0x2a:return "Bksp";case 0x28:return "Enter";case 0x39:return "Caps";
    case 0xe1:case 0xe5:return "Shift";case 0xe0:case 0xe4:return "Ctrl";
    case 0xe2:case 0xe6:return "Alt";case 0xe3:case 0xe7:return "Menu";
    case 0x2c:return "Space";case 0x50:return LV_SYMBOL_LEFT;case 0x51:return LV_SYMBOL_DOWN;
    case 0x4f:return LV_SYMBOL_RIGHT;case 0x52:return LV_SYMBOL_UP;
    case 0x4a:return "Home";case 0x4b:return "PgUp";case 0x4e:return "PgDn";default:return key_name(key);}
}
struct KeyGeometry { int x,y,w; };
KeyGeometry geometry[keyboard_remap::key_count]{};
void layout_keys(){
  // Keep the saved physical-key identities stable while displaying only Leaf's keys.
  static constexpr uint8_t rows[][15]={
    {0x29,0x1e,0x1f,0x20,0x21,0x22,0x23,0x24,0x25,0x26,0x27,0x2d,0x2e,0x2a},
    {0x2b,0x14,0x1a,0x08,0x15,0x17,0x1c,0x18,0x0c,0x12,0x13,0x2f,0x30,0x31},
    {0x39,0x04,0x16,0x07,0x09,0x0a,0x0b,0x0d,0x0e,0x0f,0x33,0x34,0x28},
    {0xe1,0x1d,0x1b,0x06,0x19,0x05,0x11,0x10,0x36,0x37,0x38,0xe5},
    {0xe0,0xe2,0xe3,0x2c,0xe6,0xe7,0xe4,0x50,0x51,0x52,0x4f}
  };
  static constexpr int counts[]={14,14,13,12,11};
  auto units=[](uint8_t key){
    if(key==0x2c)return 230;
    if(key==0xe1 || key==0xe5)return 190;
    if(key==0x39 || key==0x28)return 150;
    if(key==0x2a || key==0x2b || key==0x31)return 130;
    if(key>=0xe0 && key<=0xe7)return 110;
    return 100;
  };
  for(auto &g:geometry)g={0,0,0};
  constexpr int width=540,gap=3;
  for(int row=0;row<5;++row){
    int total=0;for(int col=0;col<counts[row];++col)total+=units(rows[row][col]);
    const int available=width-gap*(counts[row]-1);int cumulative=0;
    for(int col=0;col<counts[row];++col){
      const auto key=rows[row][col];const int i=keyboard_remap::index(key);
      const int left=available*cumulative/total+gap*col;cumulative+=units(key);
      const int right=available*cumulative/total+gap*col;
      if(i>=0)geometry[i]={left,38+row*37,right-left};
    }
  }
}
std::string mapped_name(const keyboard_remap::Entry &entry,bool shifted){
  const auto cp=shifted?entry.shifted:entry.plain;
  return cp?keyboard_remap::utf8(cp):(entry.target?key_name(entry.target):"Unassigned");
}
bool glyph_available(uint32_t cp){
  lv_font_glyph_dsc_t glyph{};
  const auto *body=lv_obj_get_style_text_font(editor->textarea,LV_PART_MAIN);
  if(!body || !lv_font_get_glyph_dsc(body,&glyph,cp,0) || glyph.is_placeholder)return false;
  return lv_font_get_glyph_dsc(get_ui_font(16),&glyph,cp,0) && !glyph.is_placeholder;
}
void add_character(uint32_t cp){
  if(!keyboard_remap::valid_codepoint(cp) || !cp || !glyph_available(cp))return;
  for(const auto &v:choices)if(v.character==cp)return;
  choices.push_back({keyboard_remap::utf8(cp),0,cp});
}
void rebuild_choices(){
  choices.clear();const auto q=lower(query);
  std::vector<unsigned> codepoints;
  if(spelling::codepoints(query,codepoints) && codepoints.size()==1)add_character(codepoints[0]);
  if(query.size()==1 && static_cast<unsigned char>(query[0])<128){
    add_character(static_cast<unsigned char>(query[0]));
    if(std::isalpha(static_cast<unsigned char>(query[0])))for(const auto &item:accent_choices)
      if(item.base==char(std::tolower(static_cast<unsigned char>(query[0]))) && item.upper==bool(std::isupper(static_cast<unsigned char>(query[0]))) && choices.size()<70)add_character(item.codepoint);
  }
  if(q.rfind("u+",0)==0 && q.size()>2){char *end=nullptr;auto cp=std::strtoul(q.c_str()+2,&end,16);if(end && !*end)add_character(uint32_t(cp));}
  for(auto key:keyboard_remap::physical_keys){
    const auto name=key_name(key);const auto display="Key "+name;
    if(!q.empty() && (q.size()==1 ? lower(name)!=q : lower(display).find(q)==std::string::npos && lower(name).find(q)==std::string::npos))continue;
    bool duplicate=false;for(const auto &v:choices)if(!v.character && v.label==display){duplicate=true;break;}
    if(!duplicate)choices.push_back({display,key,0});
  }
  if(q.empty() || std::string("unassigned").find(q)!=std::string::npos)choices.push_back({"Unassigned",0,0});
  result=std::max(0,std::min(result,int(choices.size())-1));
}
void render_popup(){
  if(!popup)return;
  const auto &t=get_theme(editor->dark_theme);
  const auto &entry=draft[keyboard_remap::physical_keys[selected]];
  const auto cp=layer?entry.shifted:entry.plain;
  const std::string mapped=cp?keyboard_remap::utf8(cp):(entry.target ? key_name(entry.target) : "Unassigned");
  lv_label_set_text_fmt(popup_title,"Map %s  |  %s: %s",key_name(keyboard_remap::physical_keys[selected]).c_str(),layer?"Shift":"Normal",mapped.c_str());
  lv_label_set_text_fmt(search_label,"Search: %s",query.c_str());
  const int start=std::max(0,result-5);
  for(int i=0;i<6;++i){const int n=start+i;lv_label_set_text(choices_ui[i],n<int(choices.size())?choices[n].label.c_str():"");
    lv_obj_set_style_bg_color(choices_ui[i],n==result?t.sidebar_selected:t.sidebar_bg,0);
    lv_obj_set_style_bg_opa(choices_ui[i],n==result?LV_OPA_COVER:LV_OPA_TRANSP,0);}
}
void render(){
  if(!panel)return;
  const auto &t=get_theme(editor->dark_theme);
  lv_obj_set_style_bg_color(panel,t.sidebar_bg,0);lv_obj_set_style_border_color(panel,t.sidebar_btn_hover,0);
  for(size_t i=0;i<keyboard_remap::key_count;++i){
    if(!buttons[i])continue;
    lv_obj_set_style_bg_color(buttons[i],int(i)==selected?t.sidebar_selected:t.sidebar_btn_normal,0);
    lv_obj_set_style_text_color(labels[i],t.sidebar_btn_text,0);
    const auto key=keyboard_remap::physical_keys[i];const auto &e=draft[key];
    std::string name=grid_name(key);if(e.target!=key || e.plain || e.shifted)name+="*";
    lv_label_set_text(labels[i],name.c_str());
  }
  for(int i=0;i<3;++i)lv_obj_set_style_bg_color(footer[i],selected<0 && footer_selection==i?t.sidebar_selected:t.sidebar_btn_normal,0);
  if(selected>=0){const auto key=keyboard_remap::physical_keys[selected];const auto &e=draft[key];
    if(e.target!=key || e.plain || e.shifted){
      lv_label_set_text_fmt(assignment,"%s: %s  |  Shift: %s",key_name(key).c_str(),mapped_name(e,false).c_str(),mapped_name(e,true).c_str());
      lv_obj_clear_flag(assignment,LV_OBJ_FLAG_HIDDEN);
    }else lv_obj_add_flag(assignment,LV_OBJ_FLAG_HIDDEN);
  }else lv_obj_add_flag(assignment,LV_OBJ_FLAG_HIDDEN);
}
void close_popup(){if(popup)lv_obj_delete(popup);popup=nullptr;query.clear();choices.clear();}
void open_popup(){
  if(popup || selected<0)return;
  query.clear();layer=0;result=0;
  const auto &t=get_theme(editor->dark_theme);popup=lv_obj_create(panel);lv_obj_set_size(popup,470,300);lv_obj_center(popup);
  lv_obj_clear_flag(popup,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_style_bg_color(popup,t.sidebar_bg,0);
  lv_obj_set_style_border_color(popup,t.sidebar_selected,0);lv_obj_set_style_text_color(popup,t.sidebar_btn_text,0);
  popup_title=lv_label_create(popup);lv_obj_set_style_text_font(popup_title,get_ui_font(18),0);lv_obj_align(popup_title,LV_ALIGN_TOP_LEFT,0,0);
  search_label=lv_label_create(popup);lv_obj_set_style_text_font(search_label,get_ui_font(16),0);lv_obj_align(search_label,LV_ALIGN_TOP_LEFT,0,30);
  for(int i=0;i<6;++i){choices_ui[i]=lv_label_create(popup);lv_obj_set_size(choices_ui[i],420,24);lv_obj_set_style_text_font(choices_ui[i],get_ui_font(16),0);lv_obj_align(choices_ui[i],LV_ALIGN_TOP_LEFT,0,61+i*25);}
  for(int i=0;i<6;++i){lv_obj_add_flag(choices_ui[i],LV_OBJ_FLAG_CLICKABLE);lv_obj_add_event_cb(choices_ui[i],[](lv_event_t *e){
    const int n=std::max(0,result-5)+int(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
    if(n>=int(choices.size()))return;
    result=n;platform::PlatformEvent event{};event.type=platform::PlatformEvent::Type::KeyDown;event.key=platform::KeyCode::Enter;handle(event);
  },LV_EVENT_CLICKED,reinterpret_cast<void *>(intptr_t(i)));}
  auto *tip=lv_label_create(popup);lv_label_set_text(tip,content::international_font(16)?"Type to search  |  Tab: Normal / Shift\nUp/Down: choose  |  Enter: set  |  Esc: back":"Type to search  |  Tab: Normal / Shift\nFor accents, install Spanish or Russian layout");
  lv_obj_set_style_text_font(tip,get_ui_font(14),0);lv_obj_set_style_text_color(tip,t.text_dim,0);lv_obj_align(tip,LV_ALIGN_BOTTOM_LEFT,0,0);
  rebuild_choices();render_popup();
}
void move_grid(int dx,int dy){
  if(selected<0){if(dy<0){selected=74;return;}if(dx)footer_selection=std::max(0,std::min(2,footer_selection+dx));return;}
  const auto current=geometry[selected];const int cx=current.x+current.w/2;
  int best=-1,best_score=100000;
  for(size_t i=0;i<keyboard_remap::key_count;++i){if(int(i)==selected || !geometry[i].w)continue;const auto candidate=geometry[i];
    const int x=candidate.x+candidate.w/2, distance_x=std::abs(x-cx), distance_y=std::abs(candidate.y-current.y);
    if(dx && (candidate.y!=current.y || (dx<0?x>=cx:x<=cx)))continue;
    if(dy && (dy<0?candidate.y>=current.y:candidate.y<=current.y))continue;
    const int score=dx?distance_x:distance_y*100+distance_x;
    if(score<best_score){best=int(i);best_score=score;}
  }
  if(best>=0)selected=best;else if(dy>0){selected=-1;footer_selection=0;}
}
}
bool active(){return panel!=nullptr;}
void open(lv_obj_t *parent,EditorState &e){
  if(panel)return;
  editor=&e;draft=keyboard_remap::active;selected=0;footer_selection=0;
  keyboard_remap::editing=true;keyboard_input::discard_pending();
  const auto &t=get_theme(e.dark_theme);panel=lv_obj_create(parent);lv_obj_set_size(panel,590,410);lv_obj_center(panel);
  lv_obj_clear_flag(panel,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_style_text_color(panel,t.sidebar_btn_text,0);
  auto *title=lv_label_create(panel);lv_label_set_text(title,"Remap keyboard");lv_obj_set_style_text_font(title,get_ui_font(20),0);lv_obj_align(title,LV_ALIGN_TOP_LEFT,0,0);
  layout_keys();
  for(size_t i=0;i<keyboard_remap::key_count;++i){
    buttons[i]=labels[i]=nullptr;if(!geometry[i].w)continue;
    buttons[i]=lv_btn_create(panel);lv_obj_set_size(buttons[i],geometry[i].w,30);lv_obj_set_pos(buttons[i],geometry[i].x,geometry[i].y);
    lv_obj_set_style_pad_all(buttons[i],0,0);lv_obj_set_style_radius(buttons[i],3,0);lv_obj_set_style_shadow_width(buttons[i],0,0);
    labels[i]=lv_label_create(buttons[i]);lv_obj_set_style_text_font(labels[i],get_ui_font(14),0);lv_obj_center(labels[i]);
    lv_obj_add_event_cb(buttons[i],[](lv_event_t *e){selected=int(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));render();open_popup();},LV_EVENT_CLICKED,reinterpret_cast<void *>(intptr_t(i)));
  }
  for(int i=0;i<3;++i){footer[i]=lv_btn_create(panel);lv_obj_set_size(footer[i],150,34);lv_obj_align(footer[i],LV_ALIGN_BOTTOM_LEFT,i*160,-26);lv_obj_set_style_shadow_width(footer[i],0,0);
    auto *l=lv_label_create(footer[i]);lv_label_set_text(l,i==0?"Save":i==1?"Reset":"Cancel");lv_obj_center(l);
    lv_obj_add_event_cb(footer[i],[](lv_event_t *e){selected=-1;footer_selection=int(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));platform::PlatformEvent event{};event.type=platform::PlatformEvent::Type::KeyDown;event.key=platform::KeyCode::Enter;handle(event);},LV_EVENT_CLICKED,reinterpret_cast<void *>(intptr_t(i)));}
  assignment=lv_label_create(panel);lv_obj_set_style_text_font(assignment,get_ui_font(16),0);
  lv_obj_set_style_text_color(assignment,t.sidebar_btn_text,0);lv_obj_set_style_bg_color(assignment,t.sidebar_selected,0);
  lv_obj_set_style_bg_opa(assignment,LV_OPA_COVER,0);lv_obj_set_style_pad_all(assignment,5,0);
  lv_obj_align(assignment,LV_ALIGN_TOP_LEFT,0,250);lv_obj_add_flag(assignment,LV_OBJ_FLAG_HIDDEN);
  hint=lv_label_create(panel);lv_obj_set_width(hint,540);lv_obj_set_style_text_font(hint,get_ui_font(14),0);lv_obj_set_style_text_color(hint,t.text_dim,0);
  lv_label_set_text(hint,"Arrows: select  |  Enter: edit  |  Esc: discard");lv_obj_align(hint,LV_ALIGN_BOTTOM_LEFT,0,0);render();
}
void close(){if(!panel)return;close_popup();lv_obj_delete(panel);panel=nullptr;editor=nullptr;keyboard_remap::editing=false;keyboard_input::discard_pending();}
void handle(const platform::PlatformEvent &e){
  using K=platform::KeyCode;using T=platform::PlatformEvent::Type;if(!panel)return;
  if(popup){
    if(e.type==T::TextInput){if(query.size()+std::strlen(e.text)<=24){query+=e.text;result=0;rebuild_choices();render_popup();}return;}
    if(e.type!=T::KeyDown)return;
    if(e.key==K::Escape || e.key==K::Grave){close_popup();return;}
    if(e.key==K::Tab){layer=1-layer;render_popup();return;}
    if(e.key==K::Backspace){if(!query.empty()){size_t at=query.size()-1;while(at>0 && (static_cast<unsigned char>(query[at])&0xc0)==0x80)--at;query.erase(at);}result=0;rebuild_choices();render_popup();return;}
    if(e.key==K::Down || e.key==K::Up){if(!choices.empty())result=std::max(0,std::min(int(choices.size())-1,result+(e.key==K::Down?1:-1)));render_popup();return;}
    if(e.key==K::Enter && !choices.empty()){
      const auto choice=choices[result];auto &entry=draft[keyboard_remap::physical_keys[selected]];
      if(choice.character){if(layer)entry.shifted=choice.character;else entry.plain=choice.character;}
      else {entry.target=choice.target;entry.plain=entry.shifted=0;}
      close_popup();render();return;
    }
    return;
  }
  if(e.type!=T::KeyDown)return;
  if(e.key==K::Escape || e.key==K::Grave){close();return;}
  if(e.key==K::Left)move_grid(-1,0);else if(e.key==K::Right)move_grid(1,0);
  else if(e.key==K::Up)move_grid(0,-1);else if(e.key==K::Down)move_grid(0,1);
  else if(e.key==K::Enter){if(selected>=0)open_popup();else if(footer_selection==2)close();else if(footer_selection==1){draft=keyboard_remap::defaults();lv_label_set_text(hint,"Defaults restored in draft. Save to apply.");}else {
    std::string error;if(!keyboard_remap::valid(draft,error))lv_label_set_text(hint,error.c_str());
    else if(!keyboard_remap::save(draft))lv_label_set_text(hint,"Could not save key map");else close();}}
  if(panel)render();
}
}
