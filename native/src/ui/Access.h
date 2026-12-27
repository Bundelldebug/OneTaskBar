#pragma once
#include <windows.h>

#include <functional>
#include <string>
#include <vector>

// What a drawn window says to screen readers (the provider itself is otb_core's access.rs). A window offers the parts it
// shows and takes presses on them. Names come from what is drawn: while a program that wants them is there, the words a
// button draws are gathered as its name, and a button with only a mark is called what the mark stands for.
namespace otb::access {

enum Kind { kButton, kSwitch, kText };
enum State { kOn = 1, kDisabled = 2, kFocused = 4 };

struct Part {
    int id = 0, kind = kButton, state = 0;
    RECT at{};  // on the screen
    std::wstring name;
};

// Until the window is destroyed. `press` runs from the message loop, after the asking program has its answer.
void Offer(HWND window, std::function<std::vector<Part>()> read, std::function<void(int)> press);
void Withdraw(HWND window);
// WM_GETOBJECT and the press it leads to; true when `result` holds the answer.
bool Message(HWND window, UINT message, WPARAM w, LPARAM l, LRESULT& result);
// The keyboard is on part `id`; negative: the window shows something else now.
void Tell(HWND window, int id);
// Some program has asked for parts: names are worth gathering.
bool Asked();
void Ask();  // the checks: as if one had

// Gathers what is drawn while it lives.
class Naming {
public:
    Naming();
    ~Naming();
    Naming(const Naming&) = delete;
    Naming& operator=(const Naming&) = delete;
    std::wstring Name() const;

private:
    friend void Said(const std::wstring& text);
    friend void Marked(const std::string& mark);
    Naming* outer;
    std::wstring words;
    std::string mark;
};
void Said(const std::wstring& text);
void Marked(const std::string& mark);
// What a mark stands for, in the interface language; empty when it is only decoration.
std::wstring MarkName(const std::string& mark);

}  // namespace otb::access
