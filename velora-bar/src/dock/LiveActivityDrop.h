#pragma once
#include "launcher/LauncherPanel.h"
#include "activity/Activities.h"

namespace otb {
class LiveActivityDrop : public LauncherPanel {
public:
    LiveActivityDrop();
    ~LiveActivityDrop();
    void Show(const activity::Item& item, float center, LiveActivityDrop* previous = nullptr);
    float companionPixels=0;
    void CompanionResumed()override{SetTimer(Handle(),13,500,nullptr);}
    float CompanionAnchorWidth()const override{return companionPixels>0?companionPixels/surface.Scale():0;}
    bool TunedPlate(ID2D1DeviceContext*,const D2D1_RECT_F&,float)const override;
    std::wstring SourceKey() const { return activity::Key(item); }
private:
    activity::Item item;
    float anchor = 0;
    D2D1_SIZE_F Preferred() override;
    D2D1_POINT_2F Position(float w, float, float screenWidth, float, const D2D1_RECT_F&) override;
    void Content(ID2D1DeviceContext* context) override;
    void Pressed(int id) override;
    bool Extra(UINT message, WPARAM w, LPARAM, LRESULT&) override;
    void Leaving() override;
    void Refresh();
};
}  // namespace otb
