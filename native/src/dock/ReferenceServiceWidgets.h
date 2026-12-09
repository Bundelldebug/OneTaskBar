#pragma once

#include "core/Json.h"
#include "gfx/Graphics.h"
#include <string>
#include <vector>

namespace otb::reference_service {

// Only enabled widgets read bounded files. Readers never start OAuth, open sites, or read credentials.
struct Descriptor {
    const char* id;
    const char* source;
    const wchar_t* title;
    const char* glyph;
    const wchar_t* url;
    unsigned accent;
    enum class Layout { Series, Revenue, Lists, Quotes, Video, Api, Analytics } layout;
    bool chartOnly = false;
};

const std::vector<Descriptor>& Catalog();
const Descriptor* Find(const std::string& id);

struct View {
    std::string id;
    int period=0, mode=0, currency=0, scroll=0;
};

struct Cache {
    struct Entry {
        std::string source;
        ULONGLONG checked=0;
        FILETIME modified{};
        Json value;
    };
    std::vector<Entry> entries;
    void Refresh(const std::vector<std::string>& visible);
    const Json& Get(const Descriptor& descriptor) const;
};
std::wstring Compact(const Descriptor&,const Json&);
float Width(const Descriptor&);
float Height(const Descriptor&, const Json&);
void Paint(ID2D1DeviceContext*,const Descriptor&,const Json&,const View&,float width,float height);
bool Wheel(const Descriptor&,const Json&,View&,int direction);
bool Press(const Descriptor&,const Json&,View&,float x,float y,float width,float height,bool probe);
bool Check(std::string& report);

}  // namespace otb::reference_service
