#pragma once
#include "platform.h"
struct SidebarState;
struct EditorState;
enum class WritingExperience { Basic, Beginner, Writer };
// Defaults to Basic when setup is missing or invalid.
WritingExperience settings_writing_experience();
bool settings_set_writing_experience(WritingExperience experience);
bool settings_active();
void settings_refresh();
void settings_open(SidebarState&, EditorState&);
void settings_handle_event(const platform::PlatformEvent&, SidebarState&, EditorState&);

bool settings_capturing_binding();

void settings_start_oobe(SidebarState&, EditorState&);

void settings_rerun_oobe(SidebarState&, EditorState&);
