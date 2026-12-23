#include "shell/SnapGroups.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <mutex>

#include "shell/AdminSupport.h"
#include "shell/AppWindows.h"

namespace otb::snap_groups {

namespace {

constexpr LONG kSnapGap = 24;
constexpr LONG kEdgeTol = 26;
constexpr double kMaxOverlapRatio = 0.04;
constexpr double kMinCoverage = 0.78;

std::mutex cacheGate;
std::vector<Group> remembered;

int64_t Area(const RECT& r) {
    if (r.right <= r.left || r.bottom <= r.top) return 0;
    return int64_t(r.right - r.left) * int64_t(r.bottom - r.top);
}

int64_t OverlapArea(const RECT& a, const RECT& b) {
    RECT inter{};
    return IntersectRect(&inter, &a, &b) ? Area(inter) : 0;
}

bool SameRectApprox(const RECT& a, const RECT& b, LONG tol = 28) {
    return std::abs(a.left - b.left) <= tol && std::abs(a.top - b.top) <= tol &&
           std::abs(a.right - b.right) <= tol && std::abs(a.bottom - b.bottom) <= tol;
}

bool VisualRect(HWND hwnd, RECT& out) {
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &out, sizeof(out)))) {
        return out.right > out.left && out.bottom > out.top;
    }
    return GetWindowRect(hwnd, &out) && out.right > out.left && out.bottom > out.top;
}

bool TouchesWorkEdge(const RECT& r, const RECT& work) {
    return std::abs(r.left - work.left) <= kEdgeTol || std::abs(r.right - work.right) <= kEdgeTol ||
           std::abs(r.top - work.top) <= kEdgeTol || std::abs(r.bottom - work.bottom) <= kEdgeTol;
}

bool InsideWork(const RECT& r, const RECT& work) {
    return r.left >= work.left - kEdgeTol && r.top >= work.top - kEdgeTol &&
           r.right <= work.right + kEdgeTol && r.bottom <= work.bottom + kEdgeTol;
}

bool Adjacent(const RECT& a, const RECT& b) {
    // Share a vertical edge (side-by-side) with substantial vertical overlap
    LONG vOverlap = std::min(a.bottom, b.bottom) - std::max(a.top, b.top);
    LONG minH = std::min(a.bottom - a.top, b.bottom - b.top);
    if (vOverlap > minH / 3 && (std::abs(a.right - b.left) <= kSnapGap || std::abs(b.right - a.left) <= kSnapGap)) {
        return true;
    }
    // Share a horizontal edge (top-bottom) with substantial horizontal overlap
    LONG hOverlap = std::min(a.right, b.right) - std::max(a.left, b.left);
    LONG minW = std::min(a.right - a.left, b.right - b.left);
    if (hOverlap > minW / 3 && (std::abs(a.bottom - b.top) <= kSnapGap || std::abs(b.bottom - a.top) <= kSnapGap)) {
        return true;
    }
    return false;
}

bool NonOverlapping(const RECT& a, const RECT& b) {
    int64_t smaller = std::min(Area(a), Area(b));
    if (smaller <= 0) return false;
    return double(OverlapArea(a, b)) / double(smaller) <= kMaxOverlapRatio;
}

std::wstring WindowTitle(HWND hwnd) {
    wchar_t buf[256] = L"";
    GetWindowTextW(hwnd, buf, ARRAYSIZE(buf));
    return buf;
}

bool SameMemberSet(const Group& a, const Group& b) {
    if (a.members.size() != b.members.size()) return false;
    for (const auto& ma : a.members) {
        bool found = std::any_of(b.members.begin(), b.members.end(), [&](const Member& mb) { return mb.handle == ma.handle; });
        if (!found) return false;
    }
    return true;
}

bool GroupStillValid(const Group& group) {
    if (group.members.size() < 2) return false;
    for (const auto& m : group.members) {
        if (!IsWindow(m.handle) || !IsWindowVisible(m.handle)) return false;
        if (IsZoomed(m.handle)) return false;
        if (!IsIconic(m.handle)) {
            RECT current{};
            if (!VisualRect(m.handle, current) || !SameRectApprox(current, m.rect)) return false;
        }
    }
    return true;
}

}  // namespace

// The top-most window `first` and up to three more behind it that do not overlap one another.
static std::vector<size_t> ChooseTiles(const std::vector<Member>& pool, const std::vector<bool>& used, size_t first, int64_t& totalArea) {
    std::vector<size_t> chosen{first};
    for (size_t j = first + 1; j < pool.size() && chosen.size() < 4; ++j) {
        if (used[j]) continue;
        bool fits = true;
        for (size_t idx : chosen) {
            if (!NonOverlapping(pool[idx].rect, pool[j].rect)) {
                fits = false;
                break;
            }
        }
        if (fits) {
            chosen.push_back(j);
            totalArea += Area(pool[j].rect);
        }
    }
    return chosen;
}

// Every member lies against at least one other member.
static bool AllConnected(const std::vector<Member>& pool, const std::vector<size_t>& chosen) {
    for (size_t a = 0; a < chosen.size(); ++a) {
        bool touches = false;
        for (size_t b = 0; b < chosen.size(); ++b) {
            if (a != b && Adjacent(pool[chosen[a]].rect, pool[chosen[b]].rect)) {
                touches = true;
                break;
            }
        }
        if (!touches) {
            return false;
        }
    }
    return true;
}

static Group MakeGroup(const RECT& work, const std::vector<Member>& pool, const std::vector<size_t>& chosen, std::vector<bool>& used) {
    Group group;
    group.workArea = work;
    for (size_t idx : chosen) {
        used[idx] = true;
        group.members.push_back(pool[idx]);
    }
    // Sort members left-to-right, top-to-bottom for stable thumbnail ordering.
    std::sort(group.members.begin(), group.members.end(), [](const Member& a, const Member& b) {
        if (std::abs(a.rect.left - b.rect.left) > kSnapGap) return a.rect.left < b.rect.left;
        return a.rect.top < b.rect.top;
    });
    return group;
}

static std::vector<Member> SnappedOn(const RECT& work, const std::vector<Member>& candidates) {
    std::vector<Member> pool;
    for (const auto& c : candidates) {
        if (!EqualRect(&c.workArea, &work)) continue;
        if (!InsideWork(c.rect, work) || !TouchesWorkEdge(c.rect, work)) continue;
        if (double(Area(c.rect)) / double(Area(work)) >= 0.90) continue;
        pool.push_back(c);
    }
    return pool;
}

std::vector<Group> Detect(const std::vector<Member>& candidates) {
    std::vector<Group> groups;
    // Partition candidates by workArea rectangle (same monitor).
    std::vector<RECT> areas;
    for (const auto& c : candidates) {
        if (Area(c.workArea) <= 0 || Area(c.rect) <= 0) continue;
        if (!InsideWork(c.rect, c.workArea) || !TouchesWorkEdge(c.rect, c.workArea)) continue;
        // Skip nearly full-screen / maximized-size windows
        if (double(Area(c.rect)) / double(Area(c.workArea)) >= 0.90) continue;
        if (std::none_of(areas.begin(), areas.end(), [&](const RECT& w) { return EqualRect(&w, &c.workArea); })) {
            areas.push_back(c.workArea);
        }
    }

    for (const RECT& work : areas) {
        const std::vector<Member> pool = SnappedOn(work, candidates);
        if (pool.size() < 2) continue;

        // Greedy Z-order tiling: pick top-most non-overlapping snapped members (2..4) covering >= 78% of workArea.
        std::vector<bool> used(pool.size(), false);
        for (size_t i = 0; i < pool.size(); ++i) {
            if (used[i]) continue;
            int64_t totalArea = Area(pool[i].rect);
            std::vector<size_t> chosen = ChooseTiles(pool, used, i, totalArea);
            if (chosen.size() < 2) continue;
            if (double(totalArea) / double(Area(work)) < kMinCoverage) continue;
            // Verify every member is adjacent to at least one other member in the group.
            if (!AllConnected(pool, chosen)) continue;

            groups.push_back(MakeGroup(work, pool, chosen, used));
        }
    }
    return groups;
}

static std::vector<Member> SnapCandidates(const std::vector<AppWindow>& windows) {
    std::vector<Member> candidates;
    candidates.reserve(windows.size());
    for (const auto& w : windows) {
        if (!w.handle || IsIconic(w.handle) || IsZoomed(w.handle)) continue;
        RECT r{};
        if (!VisualRect(w.handle, r)) continue;
        HMONITOR mon = MonitorFromWindow(w.handle, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{sizeof(mi)};
        if (!mon || !GetMonitorInfoW(mon, &mi)) continue;
        candidates.push_back(Member{w.handle, w.title, r, mi.rcWork});
    }
    return candidates;
}

// A fresh group takes the place of the remembered one with the same windows, or of every one it shares a window with.
static void Remember(std::vector<Group>& fresh) {
    for (auto& g : fresh) {
        auto it = std::find_if(remembered.begin(), remembered.end(), [&](const Group& old) { return SameMemberSet(old, g); });
        if (it != remembered.end()) {
            *it = std::move(g);
        } else {
            // Remove older remembered groups that share any member HWND with the new snap layout.
            remembered.erase(std::remove_if(remembered.begin(), remembered.end(), [&](const Group& old) {
                for (const auto& m : g.members) {
                    if (std::any_of(old.members.begin(), old.members.end(), [&](const Member& om) { return om.handle == m.handle; })) {
                        return true;
                    }
                }
                return false;
            }), remembered.end());
            remembered.push_back(std::move(g));
        }
    }
}

void Observe() {
    auto windows = ListAppWindows(false);
    const std::vector<Member> candidates = SnapCandidates(windows);
    std::vector<Group> fresh = Detect(candidates);

    std::lock_guard<std::mutex> lock(cacheGate);
    // Prune invalid remembered groups and update titles.
    remembered.erase(std::remove_if(remembered.begin(), remembered.end(), [](const Group& g) { return !GroupStillValid(g); }), remembered.end());
    for (auto& g : remembered) {
        for (auto& m : g.members) {
            std::wstring t = WindowTitle(m.handle);
            if (!t.empty()) m.title = std::move(t);
        }
    }
    Remember(fresh);
}

std::vector<Group> GroupsFor(const std::vector<HWND>& appWindows) {
    if (appWindows.empty()) return {};
    Observe();
    std::lock_guard<std::mutex> lock(cacheGate);
    std::vector<Group> out;
    for (const auto& g : remembered) {
        bool match = false;
        for (HWND h : appWindows) {
            if (std::any_of(g.members.begin(), g.members.end(), [&](const Member& m) { return m.handle == h; })) {
                match = true;
                break;
            }
        }
        if (match) out.push_back(g);
    }
    return out;
}

void Activate(const Group& group, HWND preferred) {
    HWND last = nullptr;
    for (const auto& m : group.members) {
        if (!IsWindow(m.handle)) continue;
        if (m.handle == preferred) {
            last = m.handle;
            continue;
        }
        ActivateWindow(m.handle);
    }
    if (last && IsWindow(last)) {
        ActivateWindow(last);
    }
}

void Close(const Group& group) {
    for (const auto& m : group.members) {
        if (IsWindow(m.handle)) {
            admin::Close(m.handle);
        }
    }
}

}  // namespace otb::snap_groups
