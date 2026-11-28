/*
 * SPDX-License-Identifier: MIT
 *
 * Icon code points and colour tokens.
 */

#pragma once

#include <cstdint>

namespace view {

// Phosphor Fill 2.1 code points (assets/fonts/Phosphor-Fill.ttf), from the
// official @phosphor-icons/web 2.1.1 mapping.
constexpr const char* ICON_SERVER          = "";  // hard-drives
constexpr const char* ICON_CONNECT         = "";  // plugs-connected
constexpr const char* ICON_PLUS            = "";
constexpr const char* ICON_EDIT            = "";  // pencil-simple
constexpr const char* ICON_TRASH           = "";
constexpr const char* ICON_DOWNLOAD        = "";  // download-simple
constexpr const char* ICON_UPLOAD          = "";  // upload-simple
constexpr const char* ICON_FOLDER          = "";
constexpr const char* ICON_FOLDER_PLUS     = "";
constexpr const char* ICON_FILE            = "";
constexpr const char* ICON_FILE_TEXT       = "";
constexpr const char* ICON_FILE_IMAGE      = "";
constexpr const char* ICON_FILE_AUDIO      = "";
constexpr const char* ICON_FILE_VIDEO      = "";
constexpr const char* ICON_FILE_ZIP        = "";
constexpr const char* ICON_SORT            = "";  // sort-ascending
constexpr const char* ICON_EYE             = "";
constexpr const char* ICON_EYE_SLASH       = "";
constexpr const char* ICON_COPY            = "";  // copy
constexpr const char* ICON_SKIP            = "";  // skip-forward
constexpr const char* ICON_CANCEL          = "";  // x-circle
constexpr const char* ICON_SHARE           = "";  // share-network
constexpr const char* ICON_UP_LEVEL        = "";  // arrow-u-up-left
constexpr const char* ICON_SETTINGS        = "";  // gear-six
constexpr const char* ICON_INFO            = "";
constexpr const char* ICON_WARNING         = "";  // warning-circle
constexpr const char* ICON_CHECK           = "";  // check-circle
constexpr const char* ICON_LOCK           = "";  // lock-simple
constexpr const char* ICON_USER            = "";
constexpr const char* ICON_GLOBE           = "";
constexpr const char* ICON_REFRESH         = "";  // arrows-clockwise
constexpr const char* ICON_CHECKBOX_ON     = "";  // check-square
constexpr const char* ICON_CHECKBOX_OFF    = "";  // square

// Title bar status icons (used by TitleBar).
constexpr const char* ICON_WIFI_NONE       = "";
constexpr const char* ICON_WIFI_LOW        = "";
constexpr const char* ICON_WIFI_MEDIUM     = "";
constexpr const char* ICON_WIFI_HIGH       = "";
constexpr const char* ICON_ETHERNET        = "";
constexpr const char* ICON_BAT_FULL        = "";
constexpr const char* ICON_BAT_HIGH        = "";
constexpr const char* ICON_BAT_MEDIUM      = "";
constexpr const char* ICON_BAT_LOW         = "";
constexpr const char* ICON_BAT_EMPTY       = "";
constexpr const char* ICON_BAT_CHARGING    = "";

namespace color {

// Dark theme: follows the official CardputerZero Files app.
namespace dark {
constexpr uint32_t kBackground   = 0x000000;
constexpr uint32_t kSurface      = 0x000000;
constexpr uint32_t kBar          = 0x313131;
constexpr uint32_t kButton       = 0x474747;
constexpr uint32_t kBorder       = 0x595959;
constexpr uint32_t kSelection    = 0x313131;
constexpr uint32_t kText         = 0xFFFFFF;
constexpr uint32_t kTextMuted    = 0x9A9A9A;
constexpr uint32_t kPrimary      = 0xFED40D;  // Files "Enter: OK" yellow
constexpr uint32_t kOnPrimary    = 0x2B2300;
constexpr uint32_t kInfo         = 0x70C0E8;
constexpr uint32_t kSuccess      = 0x63E2B7;
constexpr uint32_t kWarning      = 0xF2C97D;
constexpr uint32_t kError        = 0xFF7A70;
constexpr uint32_t kDanger       = 0xC33630;  // Files "Enter: Delete" red
} // namespace dark

namespace light {
constexpr uint32_t kBackground   = 0xFFFFFF;
constexpr uint32_t kSurface      = 0xFFFFFF;
constexpr uint32_t kBar          = 0xE6E6E6;
constexpr uint32_t kButton       = 0xF0F0F0;
constexpr uint32_t kBorder       = 0xC8C8C8;
constexpr uint32_t kSelection    = 0xE6E6E6;
constexpr uint32_t kText         = 0x1F2225;
constexpr uint32_t kTextMuted    = 0x6B6B6B;
constexpr uint32_t kPrimary      = 0x9A7B00;
constexpr uint32_t kOnPrimary    = 0xFFFFFF;
constexpr uint32_t kInfo         = 0x2080F0;
constexpr uint32_t kSuccess      = 0x18A058;
constexpr uint32_t kWarning      = 0xB07000;
constexpr uint32_t kError        = 0xD03050;
constexpr uint32_t kDanger       = 0xC33630;
} // namespace light

} // namespace color

} // namespace view
