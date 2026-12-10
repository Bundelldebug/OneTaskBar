// No Windows listener, clipboard, registry access or live user data.
#include "../src/dock/InlinePreview.h"
#include <cassert>
using namespace otb::compact_notice;
int main() {
    assert(!Sensitive(L"Build ready",L"The preview is available."));
    assert(!Sensitive(L"December 2026 update",L"Meet at 10:30."));
    assert(Sensitive(L"Reminder",L"Your verification code: B7-KA"));
    assert(Sensitive(L"private 924613",L"Do not display"));
    assert(Sensitive(L"New message",L"482-913"));
    assert(Sensitive(L"4823",L""));
    assert(Sensitive(L"New message",L"\uFF18\uFF11\uFF12\uFF13\uFF14\uFF15"));
    assert(Sensitive(L"New message",L"\uC778\uC99D\uBC88\uD638"));
    assert(Sensitive(L"New message",L"Content hidden"));
    assert(Sensitive(L"New message",std::wstring(8193,L'x')));
    assert(Line(L"\tTitle\nwith  words \r\n",72)==L"Title with words");
    assert(Line(L"hello\u202Etext\u2069",72)==L"hellotext");
    assert(Line(std::wstring(150,L'B'),144).size()==144);
    assert(Line(std::wstring(71,L'A')+wchar_t(0xd83e)+wchar_t(0xddec),72).size()==71);
    assert(Line(L"",72).empty());
}
