#pragma once
#include <windows.h>

#include <audiopolicy.h>
#include <mmdeviceapi.h>

#include <atomic>
#include <memory>
#include <vector>

#include "core/Com.h"

namespace otb {

// The recording devices in use and what records from each. Listing the devices is most of the cost of a look, so the list
// is kept until Windows says a device came, went or changed. Used by one thread in a COM apartment.
class CaptureDevices {
public:
    CaptureDevices();
    ~CaptureDevices();
    CaptureDevices(const CaptureDevices&) = delete;
    CaptureDevices& operator=(const CaptureDevices&) = delete;

    // The sessions of every active recording device, as they are now.
    std::vector<Com<IAudioSessionEnumerator>> Sessions();
    unsigned Lists() const { return lists; }  // how often the devices were listed
    static bool Check();                      // part of --power-cadence-test

private:
    class Notice;
    bool List();

    Com<IMMDeviceEnumerator> devices;
    Com<Notice> notice;  // none when Windows would not tell: the devices are then listed each time
    std::vector<Com<IAudioSessionManager2>> managers;
    ULONGLONG listed = 0;
    unsigned lists = 0;
};

}  // namespace otb
