#pragma once
#include <windows.h>

#include <functional>
#include <string>

#include "ui/TextField.h"

namespace otb {

// The open folder's name in Start and all apps (the C# folderName TextBox: 18 semibold, at most 48 characters): it
// shows the name, takes the keyboard when clicked (or when a menu asks to rename), and renames the folder on Enter or
// when the focus goes elsewhere. `rename` gets the folder key and the typed name.
class FolderName {
public:
    FolderName();
    std::function<void(const std::wstring& folder, const std::wstring& name)> rename;
    std::function<void()> redraw;
    // A folder opened (or closed: empty key); the field shows `name` and loses the keyboard.
    void Show(const std::wstring& folder, const std::wstring& name);
    // Takes the keyboard with the name selected (menu "폴더 이름 변경", "새 폴더 만들기").
    void Edit(HWND window);
    // Commits a changed name and gives the keyboard back.
    void Commit(HWND window);
    bool Focused() const { return field.Focused(); }
    void Draw(ID2D1DeviceContext* context, const D2D1_RECT_F& box, bool darkText = false);
    // Keyboard and IME while focused; Enter commits.
    bool Message(HWND window, UINT message, WPARAM w, LPARAM l, LRESULT& result);

private:
    TextField field;
    std::wstring key, shownName;
};

}  // namespace otb
