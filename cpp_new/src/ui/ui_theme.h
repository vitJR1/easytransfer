#pragma once
// Look of the app (shared with minitasks): dark blue palette + neumorphic cards
// (soft dark shadow bottom-right, faint light rim top-left), drawn with ImDrawList.
#include <deque>

#include "imgui.h"

namespace theme {

// Palette
inline const ImVec4 kBg(0.055f, 0.086f, 0.129f, 1.0f);       // #0E1621 window background
inline const ImVec4 kPanel(0.090f, 0.129f, 0.169f, 1.0f);    // #17212B sidebar
inline const ImVec4 kCard(0.094f, 0.145f, 0.200f, 1.0f);     // #182533 cards
inline const ImVec4 kHover(0.125f, 0.169f, 0.212f, 1.0f);    // #202B36
inline const ImVec4 kSelect(0.169f, 0.322f, 0.471f, 1.0f);   // #2B5278 selected item
inline const ImVec4 kAccent(0.200f, 0.565f, 0.925f, 1.0f);   // #3390EC
inline const ImVec4 kText(0.961f, 0.961f, 0.961f, 1.0f);
inline const ImVec4 kTextDim(0.439f, 0.518f, 0.600f, 1.0f);  // #708499
inline const ImVec4 kGreen(0.32f, 0.80f, 0.52f, 1.0f);
inline const ImVec4 kYellow(0.98f, 0.75f, 0.30f, 1.0f);
inline const ImVec4 kRed(0.94f, 0.40f, 0.40f, 1.0f);
inline const ImVec4 kPurple(0.66f, 0.52f, 0.98f, 1.0f);
inline const ImVec4 kTeal(0.30f, 0.80f, 0.86f, 1.0f);
inline const ImVec4 kPink(0.95f, 0.47f, 0.72f, 1.0f);

// Icons (Segoe Fluent Icons / Segoe MDL2 Assets, merged into the main font)
inline constexpr const char* kIconDevices = "\xEE\xA5\xB7";     // U+E977 PC
inline constexpr const char* kIconTransfers = "\xEE\xA2\xAB";   // U+E8AB switch (two arrows)
inline constexpr const char* kIconDownload = "\xEE\xA2\x96";    // U+E896
inline constexpr const char* kIconUpload = "\xEE\xA2\x98";      // U+E898
inline constexpr const char* kIconFolder = "\xEE\xA2\xB7";      // U+E8B7
inline constexpr const char* kIconFolderOpen = "\xEE\xA0\xB8";  // U+E838
inline constexpr const char* kIconDocument = "\xEE\xA2\xA5";    // U+E8A5
inline constexpr const char* kIconPause = "\xEE\x9D\xA9";       // U+E769
inline constexpr const char* kIconPlay = "\xEE\x9D\xA8";        // U+E768
inline constexpr const char* kIconCheck = "\xEE\x9C\xBE";       // U+E73E
inline constexpr const char* kIconDelete = "\xEE\x9D\x8D";      // U+E74D
inline constexpr const char* kIconWifi = "\xEE\x9C\x81";        // U+E701
inline constexpr const char* kIconHistory = "\xEE\xA0\x9C";     // U+E81C
inline constexpr const char* kIconSpeed = "\xEE\xA2\x95";       // U+E895 sync
inline constexpr const char* kIconPower = "\xEE\x9F\xA8";       // U+E7E8
inline constexpr const char* kIconSettings = "\xEE\x9C\x93";    // U+E713
inline constexpr const char* kIconClose = "\xEE\x9C\x91";       // U+E711
inline constexpr const char* kIconSearch = "\xEE\x9C\xA1";      // U+E721
inline constexpr const char* kIconWarning = "\xEE\x9E\xBA";     // U+E7BA
// Window buttons
inline constexpr const char* kIconChromeMinimize = "\xEE\xA4\xA1";  // U+E921
inline constexpr const char* kIconChromeMaximize = "\xEE\xA4\xA2";  // U+E922
inline constexpr const char* kIconChromeRestore = "\xEE\xA4\xA3";   // U+E923
inline constexpr const char* kIconChromeClose = "\xEE\xA2\xBB";     // U+E8BB

void Apply(float scale);       // style, colors, sizes
void SetBoldFont(ImFont* f);
ImFont* Bold();
void SetMonoFont(ImFont* f);
ImFont* Mono();  // monospace; falls back to the main font
float Scale();

// Card = child window whose body and shadow are drawn behind it.
void BeginCard(const char* id, const ImVec2& size, bool autoHeight = false, const ImVec4& color = kCard);
void EndCard();
void NeuRect(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, ImU32 fill);

// Left navigation item: icon, label, optional counter badge.
bool NavItem(const char* icon, const char* label, const char* badge, bool selected, bool badgeAlert = false);
// Pill-shaped button.
bool PillButton(const char* label, bool accent = false, bool compact = false);
// Area chart of the last values (right-aligned, scrolls left).
void Sparkline(ImDrawList* dl, ImVec2 a, ImVec2 b, const std::deque<float>& v, size_t capacity, float maxValue,
               const ImVec4& color);
// Table header row in the dim text color.
void HeadersRow();
// Title text in the bold font, `size` relative to the base font.
void Title(const char* text, float size = 1.25f);
// Draws a one-glyph icon so that its visible pixels are centred on (cx, cy).
void IconCentered(ImDrawList* dl, float cx, float cy, const char* icon, ImU32 col);
// Compact radio button / checkbox sized to the text line, framed and accent when on.
bool Radio(const char* label, bool active);
bool Check(const char* label, bool* v);
// Search field (see minitasks).
bool SearchBox(const char* id, char* buf, size_t size, float width, const char* hint, const char* shortcut, bool focus);

// --- Settings (grouped list) ---------------------------------------
inline const ImVec4 kInset(0.067f, 0.106f, 0.153f, 1.0f);  // sunken block inside a card
bool Toggle(const char* id, bool* v);
void BeginSettingsGroup(const char* id, const char* title);
void EndSettingsGroup();
void SettingRow(const char* label, const char* desc = nullptr);
bool SliderInt(const char* id, int* v, int lo, int hi, const char* fmt, bool logarithmic = false);
bool SliderFloat(const char* id, float* v, float lo, float hi, const char* fmt);

// --- EasyTransfer additions -----------------------------------------
// Rounded progress track from a to b with a filled part (fraction 0..1).
void ProgressBar(ImDrawList* dl, ImVec2 a, ImVec2 b, float fraction, const ImVec4& color);
// Round icon button; draws a hover circle and a tooltip.
bool IconButton(const char* id, const char* icon, const char* tooltip, const ImVec4& color = kText, bool enabled = true);
// Round avatar with a letter (device), color picked from the name.
void LetterAvatar(ImDrawList* dl, ImVec2 center, float radius, const char* name);
ImVec4 ColorForName(const char* name);
// App logo: accent circle with two arrows; `halo` adds a soft glow (sidebar brand).
void Logo(ImDrawList* dl, ImVec2 center, float radius, bool halo);
// Small colored dot + text on one line.
void StatusText(const ImVec4& color, const char* text);

}  // namespace theme
