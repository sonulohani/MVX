// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "Ui.hpp"

#ifdef MVX_EXAMPLES_UI_IMGUI
#include <algorithm>
#include <cfloat>

#include <imgui.h>

namespace mvx::examples {

bool Ui::begin(const std::string& title) { return ImGui::Begin(title.c_str()); }
void Ui::end() { ImGui::End(); }

void Ui::text(const std::string& s) { ImGui::TextUnformatted(s.c_str()); }
void Ui::textWrapped(const std::string& s)
{
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(s.c_str());
    ImGui::PopTextWrapPos();
}
void Ui::textColored(float r, float g, float b, const std::string& s)
{
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(r, g, b, 1.0f));
    ImGui::TextUnformatted(s.c_str());
    ImGui::PopStyleColor();
}
void Ui::separator() { ImGui::Separator(); }
void Ui::sameLine() { ImGui::SameLine(); }
bool Ui::collapsingHeader(const std::string& label)
{
    return ImGui::CollapsingHeader(label.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
}

bool Ui::checkbox(const std::string& label, bool& value) { return ImGui::Checkbox(label.c_str(), &value); }
bool Ui::slider(const std::string& label, float& value, float min, float max, const char* format)
{
    ImGui::SetNextItemWidth(-FLT_MIN);
    return ImGui::SliderFloat(label.c_str(), &value, min, max, format);
}
bool Ui::sliderInt(const std::string& label, int& value, int min, int max)
{
    ImGui::SetNextItemWidth(-FLT_MIN);
    return ImGui::SliderInt(label.c_str(), &value, min, max);
}
bool Ui::rangeSlider(const std::string& label, float& lo, float& hi, float min, float max, const char* format)
{
    ImGui::SetNextItemWidth(-FLT_MIN);
    const bool changed = ImGui::DragFloatRange2(label.c_str(), &lo, &hi, (max - min) * 0.002f, min, max, format, format);
    if (changed && lo > hi)
        std::swap(lo, hi);
    return changed;
}
bool Ui::combo(const std::string& label, int& index, const std::vector<std::string>& items)
{
    bool changed = false;
    ImGui::SetNextItemWidth(-FLT_MIN);
    const char* preview = index >= 0 && index < int(items.size()) ? items[std::size_t(index)].c_str() : "";
    if (ImGui::BeginCombo(label.c_str(), preview)) {
        for (int i = 0; i < int(items.size()); ++i) {
            const bool selected = i == index;
            if (ImGui::Selectable(items[std::size_t(i)].c_str(), selected) && !selected) {
                index = i;
                changed = true;
            }
            if (selected)
                ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    return changed;
}
bool Ui::listBox(const std::string& label, int& index, const std::vector<std::string>& items, int visibleRows)
{
    bool changed = false;
    const float h = ImGui::GetTextLineHeightWithSpacing() * float(std::min<int>(visibleRows, int(items.size()) + 1)) +
                    ImGui::GetStyle().FramePadding.y * 2.0f;
    if (ImGui::BeginListBox(label.c_str(), ImVec2(-FLT_MIN, h))) {
        for (int i = 0; i < int(items.size()); ++i) {
            const bool selected = i == index;
            if (ImGui::Selectable((items[std::size_t(i)] + "##row" + std::to_string(i)).c_str(), selected) && !selected) {
                index = i;
                changed = true;
            }
        }
        ImGui::EndListBox();
    }
    return changed;
}
bool Ui::button(const std::string& label) { return ImGui::Button(label.c_str()); }
bool Ui::radioButton(const std::string& label, int& value, int thisValue)
{
    return ImGui::RadioButton(label.c_str(), &value, thisValue);
}
bool Ui::colorEdit3(const std::string& label, std::array<float, 3>& rgb)
{
    return ImGui::ColorEdit3(label.c_str(), rgb.data(), ImGuiColorEditFlags_NoInputs);
}
bool Ui::inputText(const std::string& label, std::string& value)
{
    std::string buffer = value;
    buffer.resize(std::max<std::size_t>(buffer.size() + 256, 512));
    if (!ImGui::InputText(label.c_str(), buffer.data(), buffer.size()))
        return false;
    value = buffer.c_str();
    return true;
}
void Ui::beginDisabled(bool disabled) { ImGui::BeginDisabled(disabled); }
void Ui::endDisabled() { ImGui::EndDisabled(); }

} // namespace mvx::examples

#else   // GLFW-only: every widget is a no-op and leaves its value alone

namespace mvx::examples {

bool Ui::begin(const std::string&) { return false; }
void Ui::end() {}
void Ui::text(const std::string&) {}
void Ui::textWrapped(const std::string&) {}
void Ui::textColored(float, float, float, const std::string&) {}
void Ui::separator() {}
void Ui::sameLine() {}
bool Ui::collapsingHeader(const std::string&) { return false; }
bool Ui::checkbox(const std::string&, bool&) { return false; }
bool Ui::slider(const std::string&, float&, float, float, const char*) { return false; }
bool Ui::sliderInt(const std::string&, int&, int, int) { return false; }
bool Ui::rangeSlider(const std::string&, float&, float&, float, float, const char*) { return false; }
bool Ui::combo(const std::string&, int&, const std::vector<std::string>&) { return false; }
bool Ui::listBox(const std::string&, int&, const std::vector<std::string>&, int) { return false; }
bool Ui::button(const std::string&) { return false; }
bool Ui::radioButton(const std::string&, int&, int) { return false; }
bool Ui::colorEdit3(const std::string&, std::array<float, 3>&) { return false; }
bool Ui::inputText(const std::string&, std::string&) { return false; }
void Ui::beginDisabled(bool) {}
void Ui::endDisabled() {}

} // namespace mvx::examples

#endif
