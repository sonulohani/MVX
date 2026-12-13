// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Minimal immediate-mode widget facade for the native examples.
//
// With MVX_EXAMPLES_UI=IMGUI every call forwards to Dear ImGui. With MVX_EXAMPLES_UI=GLFW the whole
// class compiles to no-ops that return false / leave values untouched, and Ui::available() is false:
// examples then simply keep their defaults and are driven by keys (NativeApp's onKey callback).
// Examples therefore never include <imgui.h> and use the same code in both modes.
//
// Conventions: widgets returning bool return true in the frame the value was changed (or the button
// was pressed). Labels must be unique within a window (append "##id" to disambiguate).

#include <array>
#include <string>
#include <vector>

namespace mvx::examples {

class Ui {
public:
    /// True when widgets are really drawn (MVX_EXAMPLES_UI=IMGUI).
    [[nodiscard]] static constexpr bool available() noexcept
    {
#ifdef MVX_EXAMPLES_UI_IMGUI
        return true;
#else
        return false;
#endif
    }

    // --- extra floating windows (the side panel itself is opened by NativeApp) ---------------------
    bool begin(const std::string& title);   ///< returns false when collapsed; always pair with end()
    void end();

    // --- display -----------------------------------------------------------------------------------
    void text(const std::string& s);
    void textWrapped(const std::string& s);
    void textColored(float r, float g, float b, const std::string& s);
    void separator();
    void sameLine();
    /// Section header; returns true while open (default open).
    bool collapsingHeader(const std::string& label);

    // --- input -------------------------------------------------------------------------------------
    bool checkbox(const std::string& label, bool& value);
    bool slider(const std::string& label, float& value, float min, float max, const char* format = "%.2f");
    bool sliderInt(const std::string& label, int& value, int min, int max);
    /// Two-handle range slider (e.g. window/level or iso-value ranges); keeps lo <= hi.
    bool rangeSlider(const std::string& label, float& lo, float& hi, float min, float max, const char* format = "%.1f");
    bool combo(const std::string& label, int& index, const std::vector<std::string>& items);
    /// Scrollable list; `index` is the selected row. `visibleRows` limits the height.
    bool listBox(const std::string& label, int& index, const std::vector<std::string>& items, int visibleRows = 8);
    bool button(const std::string& label);
    bool radioButton(const std::string& label, int& value, int thisValue);
    bool colorEdit3(const std::string& label, std::array<float, 3>& rgb);
    bool inputText(const std::string& label, std::string& value);
    /// Disables the widgets between beginDisabled() and endDisabled() when `disabled` is true.
    void beginDisabled(bool disabled = true);
    void endDisabled();
};

} // namespace mvx::examples
