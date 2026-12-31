#pragma once
#include <windows.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "ui/Loc.h"

// The features written in Rust (native/rust/otb_core): their logic, decisions and Windows calls. The C++ side draws them
// in the app's look and hands them its input. Texts are UTF-16; lists of texts end each one with a zero.
extern "C" {

struct OtbText {
    wchar_t* ptr;
    size_t len;
};
void otb_text_free(OtbText text);

// src/answers.rs
struct OtbAnswer {
    int32_t kind, conversion, task, colour;
    double value, seconds;
    OtbText copy, due, words;
};
OtbAnswer otb_answer(const wchar_t* query, size_t len, int32_t lang);
OtbText otb_answer_number(double value);
OtbText otb_answer_example(size_t index, int32_t lang);

// src/arch.rs: 0 when the release file `name` is not a setup for this PC (x64 or ARM64), else the higher the better
uint32_t otb_setup_rank(const wchar_t* name, size_t len);

// src/power_plan.rs: an act (0 shut down, 1 restart, 2 sleep, 3 lock, 4 screen off, 5 pause what plays) done later
void otb_power_run(int32_t act, int32_t lang);
void otb_power_cancel();
OtbText otb_power_title(int32_t act, int32_t lang);

// src/layouts.rs: where the windows are, kept under names in the file `path` (task: 0 save, 1 restore)
OtbText otb_layout_words(const wchar_t* path, size_t path_len, const wchar_t* name, size_t name_len, int32_t task, int32_t lang);
int32_t otb_layout_save(const wchar_t* path, size_t path_len, const wchar_t* name, size_t name_len);
void otb_layout_restore(const wchar_t* path, size_t path_len, const wchar_t* name, size_t name_len);
void otb_layout_probe(const HWND* windows, size_t count, const int32_t* rects);

// src/money.rs: the rates for a question about money, or the measuring of heavy apps, are still on their way
bool otb_money_loading();
void otb_money_probe();

// src/snippets.rs: texts under names in the file `path`; an answer of kind Snippet, or none
OtbAnswer otb_snippet_answer(const wchar_t* path, size_t path_len, const wchar_t* query, size_t query_len, int32_t lang);
bool otb_snippet_keep(const wchar_t* path, size_t path_len, const wchar_t* name, size_t name_len, const wchar_t* text, size_t text_len);
bool otb_snippet_remove(const wchar_t* path, size_t path_len, const wchar_t* name, size_t name_len);

// src/file_lists.rs: large, recent or received files instead of a search
bool otb_file_list_asked(const wchar_t* text, size_t len);
OtbText otb_file_list(const wchar_t* text, size_t len);
OtbText otb_file_list_in(const wchar_t* folder, size_t folder_len, const wchar_t* text, size_t len);

// src/corners.rs: posts `message` (`command`, the corner's action) when the pointer rests in a corner; four actions, 0 for none
void otb_corners_set(HWND window, uint32_t message, size_t command, const int32_t* actions);

// src/lock_keys.rs: tells how Caps Lock, Num Lock or Scroll Lock now is
void otb_lock_key(int32_t key, int32_t lang);
void otb_lock_key_probe(int32_t key, bool on, int32_t lang);
HWND otb_tell_window();

// src/awake.rs: minutes, 0 to end it, less than 0 without an end
bool otb_awake_set(int32_t minutes);
int32_t otb_awake_left();
OtbText otb_awake_words(int32_t lang);

// src/find_mouse.rs: a ring about the pointer; every key goes through the second one, true when Ctrl was pressed twice
void otb_find_mouse(bool moves);
bool otb_find_mouse_key(uint32_t key, bool down, uint64_t now);
HWND otb_find_mouse_window();

// src/mini.rs: a window's live picture in a small one on top; false when there are four already
bool otb_mini_show(HWND source);
HWND otb_mini_window();

// src/clicks.rs: a ring at every press of the mouse
void otb_clicks_set(bool wanted);
void otb_clicks_probe(int32_t x, int32_t y, bool right);
HWND otb_clicks_window();

// src/layouts.rs: brings windows that lie beside the screens back onto the main one and says how many
void otb_windows_gather(int32_t lang);
bool otb_gather_probe(HWND window);

// src/darker.rs: how much darker every screen is, in hundredths, 0 for off
void otb_darker_set(int32_t hundredths);
HWND otb_darker_window();

// src/quiet.rs: an end for do-not-disturb, kept in `path`; `message` goes to `window` when it is reached
void otb_quiet_open(const wchar_t* path, size_t len, HWND window, uint32_t message);
void otb_quiet_for(int32_t minutes);  // 0: without an end
OtbText otb_quiet_words(int32_t lang);

// src/file_lists.rs: the downloads folder, then its newest files, each ended by a zero
OtbText otb_received();

// src/dim.rs: how dark everything behind the window in use is, in hundredths, 0 for off
void otb_dim_set(int32_t hundredths);
HWND otb_dim_window(HWND front);

// src/breaks.rs: minutes of use before a rest is suggested, and the battery's marks in hundredths; 0 for off
void otb_reminders_set(int32_t rest, int32_t full, int32_t empty, int32_t lang);
void otb_reminder_show(int32_t kind, int32_t value, int32_t lang);  // 0 rest, 1 charged, 2 nearly empty
bool otb_has_battery();

// the notes kept in this file, shown again; how many
int32_t otb_notes_open(const wchar_t* path, size_t len);
// a text as a note on top
bool otb_pin_text(const wchar_t* text, size_t len, bool dark);

// src/pin.rs: the newest piece of the screen kept on top
HWND otb_pin_window();

// src/pick.rs: text (mode 0), a colour (1), a piece kept on top (2) or a size (3) off the screen; the probe copies nothing
void otb_pick_start(int32_t mode, int32_t lang);
bool otb_pick_probe(int32_t mode, int32_t lang);
HWND otb_pick_window();
bool otb_pick_busy();
OtbText otb_pick_found();

// src/qr.rs
int32_t otb_qr_make(const wchar_t* text, size_t len, uint8_t* out, size_t room);
bool otb_qr_copy(const wchar_t* text, size_t len);

// src/dates.rs
struct OtbDay {
    int32_t year, month, day;
};
OtbText otb_day_summary(OtbDay day, OtbDay today, int32_t lang);
OtbDay otb_day_page(OtbDay day, int32_t months, int32_t edge);
OtbDay otb_day_week_edge(OtbDay day, int32_t end);
OtbDay otb_day_walk(OtbDay day, int32_t days);
OtbText otb_clock_words(const wchar_t* zone, size_t zone_len, const wchar_t* name, size_t name_len, int32_t lang);

// src/clip.rs
bool otb_copy_text(const wchar_t* text, size_t len, bool secret);
bool otb_copy_files(const wchar_t* paths, size_t len);
struct DockOptions {
    int32_t combine, clock, search, desktops, covered;
    int32_t seconds, strip, edgeGap, startGap;
    int32_t hover, running, badge, charge;
    int32_t middle, wheelWindows, wheelVolume, logo;
};
OtbText otb_display_key(const wchar_t* name, size_t len);
DockOptions otb_display_options(DockOptions global, DockOptions local);

struct ClipImage;
struct ClipPreview {
    int width, height, thumbWidth, thumbHeight;
    const uint32_t* pixels;
};
ClipImage* otb_clip_image(const void* dib, size_t bytes, ClipPreview* preview);
size_t otb_clip_bytes(const ClipImage* image);
void otb_clip_release(ClipImage* image);
bool otb_clip_restore(const ClipImage* image, HWND owner);
bool otb_clip_display(const ClipImage* image, int x, int y);
bool otb_drag_text(const wchar_t* text, size_t len);
bool otb_drag_image(const ClipImage* image);
bool otb_clip_same(const ClipImage* a, const ClipImage* b);
int32_t otb_clip_page(const void* rows, size_t count, int32_t current, float height, bool forward);
bool otb_clip_matches(const wchar_t* text, size_t len, bool image, bool pinned, const wchar_t* query, size_t count);
OtbText otb_clip_link(const wchar_t* text, size_t len);
int32_t otb_clip_colour(const wchar_t* text, size_t len);
OtbText otb_clip_extent(const wchar_t* text, size_t len, int32_t lang);
OtbText otb_clip_shape(const wchar_t* text, size_t len, int32_t shape);
int32_t otb_find_text(const wchar_t* text, size_t len, const wchar_t* asked, size_t asked_len, int32_t* found);

// src/files.rs
struct OtbFileFacts {
    int32_t known, folder, year, month, day;
    uint64_t bytes;
};
void otb_show_in_folder(const wchar_t* path, size_t len);
bool otb_open_files(const wchar_t* app, size_t app_len, const wchar_t* program, size_t program_len, const wchar_t* paths, size_t paths_len);
OtbFileFacts otb_file_facts(const wchar_t* path, size_t len);
OtbText otb_file_words(OtbFileFacts facts, const wchar_t* path, size_t len, int32_t lang);
OtbText otb_stash_words(const wchar_t* path, size_t len, int32_t lang, bool* missing);
void otb_pc_task(int32_t task);
OtbText otb_toggle_page(const wchar_t* key, size_t len);

// src/menu.rs
int32_t otb_menu_key(const uint8_t* usable, size_t count, int32_t row, uint32_t key, bool tiles);

// src/meter.rs
int32_t otb_meter_sample();
OtbText otb_meter_text(const wchar_t* key, size_t len, bool* high);
OtbText otb_meter_words(const wchar_t* key, size_t len, int32_t lang);
void otb_meter_probe(int32_t cpu, int32_t memory, double down, double up);

// src/edge.rs: a coloured edge round the window in use, 0xRRGGBB
void otb_edge_set(bool wanted, uint32_t colour);
HWND otb_edge_probe(HWND window);

// src/alt_drag.rs: windows moved and sized with Alt and the mouse
void otb_alt_drag_set(bool wanted, size_t mark);
bool otb_alt_drag_probe(HWND window, int32_t x, int32_t y, int32_t to_x, int32_t to_y, bool size);

// src/grid.rs: the windows of the pointer's screen side by side, and back
struct TrayGrid {
    int32_t columns;
    float zoom;
};
TrayGrid otb_tray_grid(int32_t count, float zoom, float width, float height);
int32_t otb_tray_hit(int32_t count, int32_t columns, float zoom, float x, float y);
void otb_grid(bool undo, int32_t lang);
bool otb_grid_kept();
int32_t otb_grid_probe(const HWND* windows, size_t count, bool undo);

// src/keys_shown.rs: the shortcuts pressed, at the bottom of the screen
void otb_keys_shown_set(bool wanted);
bool otb_keys_shown_probe(uint32_t held, uint32_t key);  // 1 Ctrl, 2 Alt, 4 Shift, 8 Win

// src/microphone.rs: every microphone at once; -1 none, 0 open, 1 muted
int32_t otb_microphone();
void otb_microphone_look();
void otb_microphone_toggle(int32_t lang);

// src/single.rs: one app at a time, whatever rights each start has. True: this process is the app. A copy without its
// control window (`cls`) is on its way out and is waited for, `wait` ms at most. otb_exit_within ends a closing process
// that a worker would keep alive.
bool otb_single_claim(const wchar_t* name, size_t name_len, const wchar_t* cls, size_t cls_len, uint32_t wait);
void otb_single_release();
void otb_exit_within(uint32_t milliseconds, int32_t code);

// src/closed.rs: File Explorer's windows changed; the folders whose windows were closed, the last one first (Parted)
void otb_folders_changed();
OtbText otb_folders_closed();

// src/report.rs: writes a report about a fault to the downloads folder and gives its path; nothing is sent
OtbText otb_fault_report(const wchar_t* head, size_t head_len, const wchar_t* log, size_t log_len);

// src/screens.rs: windows go back to where they were when the same monitors are there again
void otb_screens_keep(bool on);
void otb_screens_note();
void otb_screens_changed();

// src/pin.rs: a screenshot that was just copied waits in the corner
void otb_shot_copied();
HWND otb_shot_probe(bool show);

// src/cover.rs: `message` (lParam 1 or 0) to `window` when another program's window comes to lie over one of the pieces or
// none does any longer, and once at the start; no pieces ends it
void otb_cover_watch(HWND window, uint32_t message, const RECT* pieces, size_t count);

// src/display.rs: false while every display is off. The watching thread gets an empty message at each change.
void otb_display_watch();
bool otb_display_on();
void otb_display_probe(bool on);

// src/battery.rs: what stands beside the number in the battery capsule: 0 nothing, 1 the bolt, 2 the shield (full, or at
// the limit that protects it), 3 the saving mark. A watching window gets WM_POWERBROADCAST when saving begins or ends.
int32_t otb_battery_mark(int32_t level, bool plugged);
void otb_battery_watch(HWND window);
void otb_battery_probe(bool saving, int32_t limit);  // a check's readings; limit -1: the PC's again

// src/samsung.rs: Samsung Settings' battery protection, and changes made on its own page (blocks; for a worker).
// what: 0 performance mode, 1 protection on or off, 2 its limit. 0 done, 1 no app, 2 no control, 3 not taken, 4 not supported
struct OtbProtect {
    bool supported, on, adjustable;
    int32_t limit;
};
OtbProtect otb_protect_read();
int32_t otb_samsung_apply(int32_t what, int32_t value);

// src/type_out.rs: one copied line typed into `window` key by key
bool otb_type_out_can(const wchar_t* text, size_t len);
void otb_type_out(const wchar_t* text, size_t len, HWND window);

// src/app_mute.rs
void otb_app_volume_step(const wchar_t* name, size_t len, const wchar_t* shown, size_t shown_len, int32_t steps, int32_t lang);
int32_t otb_mute_look(const wchar_t* name, size_t len, uint32_t wait);
void otb_mute_toggle(const wchar_t* name, size_t len);
bool otb_mute_is(const wchar_t* name, size_t len);
void otb_mute_tick();
void otb_mute_probe(const wchar_t* name, size_t len, bool muted);

// src/window_ops.rs
HWND otb_window_next(const HWND* windows, size_t count, HWND front, int32_t step);
HWND otb_window_last(const HWND* windows, size_t count);
HWND otb_window_on_top(const HWND* windows, size_t count);
// Screen readers (ui/Access): how the parts of a window are read and pressed, the answer to WM_GETOBJECT, where the keyboard
// is (negative: other parts than before), and the end of a window.
typedef void (*OtbAccessAdd)(void* into, int32_t id, int32_t kind, int32_t state, const RECT* at, const wchar_t* name, size_t length);
void otb_access_set(void (*read)(HWND window, void* into, OtbAccessAdd add), bool (*press)(HWND window, int32_t id));
LRESULT otb_access_answer(HWND window, WPARAM w, LPARAM l);
void otb_access_tell(HWND window, int32_t id);
void otb_access_end(HWND window);
// App groups (shell/AppGroups): kept with the places of their windows, read, changed, opened. The fields of an app (name,
// app id, target, executable, program) are parted by 0x1f, apps by a zero.
OtbText otb_folder_add_app(const wchar_t* path, size_t path_len, const wchar_t* id, size_t id_len, const wchar_t* row, size_t row_len, int32_t lang);
OtbText otb_group_save(const wchar_t* path, size_t path_len, const wchar_t* id, size_t id_len, const wchar_t* apps, size_t apps_len, int32_t lang);
OtbText otb_group_read(const wchar_t* path, size_t path_len, const wchar_t* id, size_t id_len);
bool otb_group_change(const wchar_t* path, size_t path_len, const wchar_t* id, size_t id_len, int32_t what, size_t index, const wchar_t* text, size_t text_len);
OtbText otb_group_open(const wchar_t* path, size_t path_len, const wchar_t* id, size_t id_len);
OtbText otb_window_program(HWND window);
// A folder kept on the dock. The list: "ok" (or "gone"), then "d" or "f" and a name each. What a path is: 1 a folder, 2 a
// file, 0 a program or a shortcut. Files put into it as Explorer does it, and Windows' window for choosing one.
OtbText otb_folder_list(const wchar_t* path, size_t length, bool newest);
int32_t otb_place_kind(const wchar_t* path, size_t length);
bool otb_folder_take(const wchar_t* folder, size_t length, const wchar_t* files, size_t filesLength, bool copy);
OtbText otb_folder_pick(HWND owner);
// The row of apps with names (0 icons only, 1 windows together when full, 2 never): the width of a named button, 0 for
// icons only; `together` says per app whether its windows share one button.
float otb_row_plan(const uint32_t* windows, size_t count, float room, float pitch, int32_t mode, bool* together);
int32_t otb_wheel_notches(int32_t* rest, int32_t delta);
void otb_may_activate();
void otb_step_desktop(int32_t step, size_t mark);
bool otb_window_tile(HWND window, HWND beside, int32_t count, int32_t index);
bool otb_window_next_monitor(HWND window);
bool otb_window_topmost(HWND window);
int32_t otb_window_opacity(HWND window);
bool otb_window_set_opacity(HWND window, int32_t hundredths);
bool otb_window_set_topmost(HWND window, bool on, HWND below);
int32_t otb_end_task(const HWND* windows, size_t count);
bool otb_taskbar_end_task();  // Windows' own switch for "End task" on its taskbar

// src/close_app.rs: asks the windows of this program to close
void otb_close_app(const wchar_t* path, size_t len);

// src/window_size.rs: usual sizes; 0 the middle of the screen, 1 to 6 a size (its name is empty when it does not fit)
OtbText otb_window_size_name(HWND window, int32_t index, int32_t lang);
bool otb_window_size(HWND window, int32_t index);

// src/jump_list.rs
struct OtbJumpList;
OtbJumpList* otb_jump_read(const wchar_t* app, size_t app_len, const wchar_t* program, size_t program_len, const HWND* windows, size_t count, uint32_t wait);
void otb_jump_free(OtbJumpList* list);
OtbText otb_jump_title(const OtbJumpList* list, bool task, size_t index);
OtbText otb_jump_path(const OtbJumpList* list, size_t index);
bool otb_jump_run(const OtbJumpList* list, bool task, size_t index);

// src/tips.rs
struct OtbTipLook {
    COLORREF back, ink;
};
void otb_tip_style(HWND tip, OtbTipLook look);
HWND otb_tip_show(HWND owner, const wchar_t* text, size_t len, OtbTipLook look);
void otb_tip_hide(HWND owner);

// src/watch.rs
struct OtbKeyWatch;
OtbKeyWatch* otb_key_watch_new(const wchar_t* path, size_t len);
bool otb_key_watch_changed(OtbKeyWatch* watch);
void otb_key_watch_free(OtbKeyWatch* watch);
struct OtbFolderWatch;
OtbFolderWatch* otb_folder_watch_new(const wchar_t* path, size_t len);
bool otb_folder_watch_changed(OtbFolderWatch* watch);
void otb_folder_watch_free(OtbFolderWatch* watch);
// `usual` milliseconds, or twice that when nobody has used the PC for more than a minute.
uint32_t otb_idle_pause(uint32_t usual);
// Changes with every write to a SQLite file; 0 when that cannot be told from its header.
uint64_t otb_sqlite_version(const wchar_t* path, size_t len);

// src/backup.rs
struct OtbStore {
    bool (*load)(const char* name, size_t name_len, void* into);
    bool (*save)(const char* name, size_t name_len, const char* text, size_t len);
};
void otb_backup_give(void* into, const char* text, size_t len);
bool otb_backup_save(const wchar_t* path, size_t len, OtbStore store);
int32_t otb_backup_restore(const wchar_t* path, size_t len, const wchar_t* kept, size_t kept_len, OtbStore store);
OtbText otb_backup_name();

}  // extern "C"

namespace otb::rust {

inline std::wstring Take(OtbText text) {
    std::wstring made(text.ptr ? text.ptr : L"", text.len);
    otb_text_free(text);
    return made;
}

// The texts of such a list.
inline std::vector<std::wstring> Parted(OtbText list) {
    std::vector<std::wstring> texts;
    const std::wstring all = Take(list);
    for (size_t at = 0; at < all.size();) {
        const std::wstring text = all.c_str() + at;
        at += text.size() + 1;
        if (!text.empty()) texts.push_back(text);
    }
    return texts;
}

inline int Lang() { return static_cast<int>(loc::Which()); }

// The texts, each ended by a zero.
inline std::wstring Joined(const std::vector<std::wstring>& texts) {
    std::wstring all;
    for (const auto& text : texts)
        if (!text.empty()) (all += text) += L'\0';
    return all;
}

// Where `asked` is in `text`, whatever the case; npos when it is not.
inline size_t Find(std::wstring_view text, std::wstring_view asked, int* length = nullptr) {
    const int at = otb_find_text(text.data(), text.size(), asked.data(), asked.size(), length);
    return at < 0 ? std::wstring_view::npos : size_t(at);
}

// What Windows' own taskbar shows for an app; empty when it takes too long to read.
class JumpList {
public:
    JumpList(const std::wstring& app, const std::wstring& program, const std::vector<HWND>& windows, DWORD wait = 350)
        : list(otb_jump_read(app.data(), app.size(), program.data(), program.size(), windows.data(), windows.size(), wait)) {}
    ~JumpList() { otb_jump_free(list); }
    JumpList(const JumpList&) = delete;
    JumpList& operator=(const JumpList&) = delete;
    // Empty past the last one.
    std::wstring Title(bool task, size_t index) const { return Take(otb_jump_title(list, task, index)); }
    std::wstring Path(size_t index) const { return Take(otb_jump_path(list, index)); }
    bool Run(bool task, size_t index) const { return otb_jump_run(list, task, index); }

private:
    OtbJumpList* list;
};

// A key of the user's registry: written since the last look? Used by one thread, which stays.
class KeyWatch {
public:
    explicit KeyWatch(std::wstring_view path) : watch(otb_key_watch_new(path.data(), path.size())) {}
    ~KeyWatch() { otb_key_watch_free(watch); }
    KeyWatch(const KeyWatch&) = delete;
    KeyWatch& operator=(const KeyWatch&) = delete;
    bool Changed() { return otb_key_watch_changed(watch); }

private:
    OtbKeyWatch* watch;
};

// The names in a folder: one added, taken away or changed since the last look?
class FolderWatch {
public:
    explicit FolderWatch(std::wstring_view path) : watch(otb_folder_watch_new(path.data(), path.size())) {}
    ~FolderWatch() { otb_folder_watch_free(watch); }
    FolderWatch(const FolderWatch&) = delete;
    FolderWatch& operator=(const FolderWatch&) = delete;
    bool Changed() { return otb_folder_watch_changed(watch); }

private:
    OtbFolderWatch* watch;
};

}  // namespace otb::rust
