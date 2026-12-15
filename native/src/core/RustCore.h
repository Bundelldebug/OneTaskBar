#pragma once
#include <cstddef>
#include <cstdint>

extern "C" {

// Korean search & text matching engine (native/rust/otb_core/src/search.rs)
size_t otb_search_from_english(const uint16_t* ptr, size_t len, uint16_t* out, size_t cap);
size_t otb_search_to_english(const uint16_t* ptr, size_t len, uint16_t* out, size_t cap);
size_t otb_search_fold(const uint16_t* ptr, size_t len, uint16_t* out, size_t cap);
size_t otb_search_initials(const uint16_t* ptr, size_t len, uint16_t* out, size_t cap);
size_t otb_search_aliases(const uint16_t* name, size_t nlen, const uint16_t* id, size_t ilen, uint16_t* out, size_t cap);
int32_t otb_search_matches(const uint16_t* text, size_t tlen, const uint16_t* query, size_t qlen);

// CPU pixel & image processing engine (native/rust/otb_core/src/pixels.rs)
void otb_mipmap_downsample_bgra(const uint8_t* src, int32_t sw, int32_t sh, uint8_t* dst, int32_t dw, int32_t dh);
void otb_refraction_render(const uint32_t* screen, int32_t aw, int32_t ah, int32_t off_x, int32_t off_y, int32_t w,
                           int32_t h, float radius, float scale, int32_t dark, int32_t rim, int32_t soft_radius,
                           uint8_t* out_pbgra);
uint64_t otb_tray_hash(const uint32_t* frame, int32_t fw, int32_t fh, int32_t left, int32_t top, int32_t side);
void otb_tray_remove_background(uint32_t* pixels, int32_t side);

struct OtbIconAnalysis {
    int32_t squircle;
    int32_t full_artwork;
    int32_t has_edge;
    float edge_r;
    float edge_g;
    float edge_b;
    int32_t has_box;
    float box_left;
    float box_top;
    float box_right;
    float box_bottom;
    int32_t bg_dark;
};
void otb_icon_analyze_64(const uint8_t* bgra64, OtbIconAnalysis* out);

struct OtbRgb {
    int32_t r;
    int32_t g;
    int32_t b;
};
int32_t otb_palette_extract(const uint8_t* bgra, size_t pixel_count, OtbRgb* out_dominant, OtbRgb* out_tone,
                            OtbRgb* out_progress);

// Additional pixel & adaptive-ink hotspots (native/rust/otb_core/src/pixels.rs)
double otb_mean_luminance_bgra(const uint8_t* bgra, size_t pixel_count);
int32_t otb_icon_trim_bounds(const uint8_t* bgra, int32_t w, int32_t h, int32_t* out_left, int32_t* out_top,
                             int32_t* out_right, int32_t* out_bottom);
uint32_t otb_fluid_glow_extract(const uint8_t* bgra, size_t pixel_count);

// Fast JSON string unescaper & escaper (native/rust/otb_core/src/json.rs)
int32_t otb_json_unescape_string(const uint8_t* src, size_t len, size_t start, uint8_t* out, size_t out_cap,
                                 size_t* out_len, size_t* next_pos);
size_t otb_json_escape_utf8(const uint8_t* src, size_t len, uint8_t* out, size_t out_cap);

// Wallpaper pixel fill, alpha-over composite, and strided average RGB (native/rust/otb_core/src/pixels.rs)
void otb_wallpaper_fill_bgra(uint8_t* dst, size_t pixel_count, uint8_t b, uint8_t g, uint8_t r);
void otb_wallpaper_composite_pbgra(uint8_t* dst, size_t dst_w, size_t to_x, size_t to_y, const uint8_t* src,
                                   size_t copy_w, size_t copy_h);
int32_t otb_wallpaper_average_rgb(const uint8_t* bgra, size_t pixel_count, size_t stride_pixels, uint8_t* out_r,
                                  uint8_t* out_g, uint8_t* out_b);

// Zero-allocation AI usage JSONL telemetry scanners (native/rust/otb_core/src/ai_scan.rs)
struct OtbCodexScan {
    int32_t exact_5h;
    int64_t reset_5h;
    int32_t exact_7d;
    int64_t reset_7d;
    int64_t total_tokens;
};
struct OtbClaudeScan {
    int64_t tokens;
    int32_t turns;
};
void otb_ai_scan_codex_tail(const uint8_t* data, size_t len, int32_t want_5h, int32_t want_7d, OtbCodexScan* out);
void otb_ai_scan_claude_chunk(const uint8_t* data, size_t len, OtbClaudeScan* out);

}  // extern "C"
