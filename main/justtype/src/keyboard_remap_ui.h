#pragma once
#include "lvgl.h"
#include "justtype/platforms/platform.h"
struct EditorState;
namespace keyboard_remap_ui {
bool active();
void open(lv_obj_t *parent, EditorState &editor);
void close();
void handle(const platform::PlatformEvent &event);
}
