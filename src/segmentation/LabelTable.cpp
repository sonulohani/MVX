// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/segmentation/LabelTable.hpp>

#include <algorithm>

namespace mvx {

Vec3f defaultLabelColor(std::uint32_t id) noexcept
{
    // keep in step with defaultColor() in shaders/segmentation/segmentation_common.glsl
    const std::uint32_t h = id * 2654435761u;
    return {0.25f + 0.75f * static_cast<float>((h >> 24) & 255u) / 255.0f,
            0.25f + 0.75f * static_cast<float>((h >> 16) & 255u) / 255.0f,
            0.25f + 0.75f * static_cast<float>((h >> 8) & 255u) / 255.0f};
}

namespace {
auto lower(const std::vector<SegmentationLabel>& v, std::uint32_t id)
{
    return std::lower_bound(v.begin(), v.end(), id, [](const SegmentationLabel& l, std::uint32_t i) { return l.id < i; });
}
} // namespace

void LabelTable::set(SegmentationLabel label)
{
    if (label.id == 0)
        return;
    label.opacity = std::clamp(label.opacity, 0.0f, 1.0f);
    const auto at = lower(m_labels, label.id) - m_labels.begin();
    if (at < static_cast<std::ptrdiff_t>(m_labels.size()) && m_labels[static_cast<std::size_t>(at)].id == label.id)
        m_labels[static_cast<std::size_t>(at)] = std::move(label);
    else
        m_labels.insert(m_labels.begin() + at, std::move(label));
}

bool LabelTable::remove(std::uint32_t id)
{
    const auto it = lower(m_labels, id);
    if (it == m_labels.end() || it->id != id)
        return false;
    m_labels.erase(it);
    return true;
}

const SegmentationLabel* LabelTable::find(std::uint32_t id) const noexcept
{
    const auto it = lower(m_labels, id);
    return it != m_labels.end() && it->id == id ? &*it : nullptr;
}

SegmentationLabel LabelTable::resolve(std::uint32_t id) const
{
    if (const SegmentationLabel* l = find(id))
        return *l;
    SegmentationLabel l;
    l.id = id;
    l.color = defaultLabelColor(id);
    return l;
}

} // namespace mvx
