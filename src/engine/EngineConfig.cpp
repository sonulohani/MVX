// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/engine/EngineConfig.hpp>

namespace mvx {

Result<void> EngineConfig::validate() const
{
    if (graphics.backend != Backend::Vulkan)
        return makeError(ErrorCode::InvalidConfiguration, "graphics.backend: only Vulkan is supported");
    if (graphics.adapterIndex < -1)
        return makeError(ErrorCode::InvalidConfiguration, "graphics.adapterIndex must be -1 (auto) or an index >= 0");
    if (rendering.sampleCount != 1)
        return makeError(ErrorCode::InvalidConfiguration,
                         "rendering.sampleCount: only 1 is supported until the MSAA resolve path is implemented");
    if (resources.gpuMemoryBudget == 0)
        return makeError(ErrorCode::InvalidConfiguration, "resources.gpuMemoryBudget must be greater than 0");
    if (resources.meshEvictionFrames == 0)
        return makeError(ErrorCode::InvalidConfiguration, "resources.meshEvictionFrames must be greater than 0");
    return {};
}

} // namespace mvx
