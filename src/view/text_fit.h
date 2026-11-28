/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "lvgl.h"

#include <string>

namespace view {

// Sets a one-line label's text, trimming from the front with "…" if it is
// wider than `width` pixels, so the end of a path (the current folder) stays
// visible. The label should have a fixed one-line height.
void set_text_keep_end(lv_obj_t* label, const std::string& text, int32_t width);

} // namespace view
