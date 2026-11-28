/*
 * SPDX-License-Identifier: MIT
 */

#include "text_fit.h"

namespace view {
namespace {

// The label wraps at a word break a few pixels before the measured width,
// hiding the end on a second line; keep a margin.
constexpr int32_t kSafetyMargin = 8;

} // namespace

void set_text_keep_end(lv_obj_t* label, const std::string& text, int32_t width) {
    const lv_font_t* font = lv_obj_get_style_text_font(label, LV_PART_MAIN);
    const int32_t limit = width - kSafetyMargin;
    const auto measure = [font](const std::string& s) {
        lv_point_t size{};
        lv_text_get_size(&size, s.c_str(), font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        return size.x;
    };
    if (!font || measure(text) <= limit) {
        lv_label_set_text(label, text.c_str());
        return;
    }

    static const std::string kEllipsis = "\xE2\x80\xA6";  // …
    std::string tail = text;
    while (!tail.empty() && measure(kEllipsis + tail) > limit) {
        // Drop one UTF-8 character from the front.
        std::size_t cut = 1;
        while (cut < tail.size() && (static_cast<unsigned char>(tail[cut]) & 0xC0) == 0x80) {
            ++cut;
        }
        tail.erase(0, cut);
    }
    lv_label_set_text(label, (kEllipsis + tail).c_str());
}

} // namespace view
