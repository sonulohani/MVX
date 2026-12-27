// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <mvx/core/Math.hpp>
#include <mvx/segmentation/Export.hpp>

namespace mvx {

/// How one label (an anatomical structure) is shown and picked. Id 0 is background and has no entry.
struct SegmentationLabel {
    std::uint32_t id = 0;
    std::string name{};
    Vec3f color{1.0f, 1.0f, 1.0f};
    float opacity = 1.0f;   ///< 0..1; a label with opacity 0 is not drawn and by default not picked
    bool visible = true;
    bool pickable = true;
    std::map<std::string, std::string> metadata{};
};

/// The colour of a label that has no table entry. Deterministic per id and identical in the shaders.
[[nodiscard]] MVX_SEGMENTATION_EXPORT Vec3f defaultLabelColor(std::uint32_t id) noexcept;

/// The labels of one label map, ordered by id. Ids found in the voxels but not listed here are visible, pickable,
/// opaque, unnamed and coloured by defaultLabelColor().
class MVX_SEGMENTATION_EXPORT LabelTable {
public:
    /// Adds or replaces the label with `label.id`. Id 0 is ignored.
    void set(SegmentationLabel label);
    bool remove(std::uint32_t id);
    [[nodiscard]] const SegmentationLabel* find(std::uint32_t id) const noexcept;
    /// The listed label, or the default one for an unlisted id.
    [[nodiscard]] SegmentationLabel resolve(std::uint32_t id) const;
    [[nodiscard]] const std::vector<SegmentationLabel>& labels() const noexcept { return m_labels; }
    [[nodiscard]] std::size_t size() const noexcept { return m_labels.size(); }

private:
    std::vector<SegmentationLabel> m_labels;
};

} // namespace mvx
