// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <memory>

#include <mvx/graphics/rhi/Rhi.hpp>

namespace mvx {

/// RAII owner of a GPU resource. Destruction is safe while the GPU may still use the resource:
/// the Vulkan objects are retired and freed once the frames that could reference them completed.
struct RhiDeleter {
    void operator()(rhi::Resource* r) const noexcept
    {
        if (r)
            r->deleteLater();
    }
};

template<class T>
using RhiPtr = std::unique_ptr<T, RhiDeleter>;

template<class T>
[[nodiscard]] RhiPtr<T> adopt(T* resource) noexcept { return RhiPtr<T>(resource); }

} // namespace mvx
