#pragma once

#include <rhi/qshader.h>

#include <QString>

#include <mvx/core/Result.hpp>
#include <mvx/graphics/Export.hpp>

namespace mvx {

/// Loads a pre-compiled .qsb (from the file system or a Qt resource path such
/// as ":/mvx/shaders/mesh.vert.qsb"). Applications use the same function for
/// their own shaders.
[[nodiscard]] MVX_GRAPHICS_EXPORT Result<QShader> loadShader(const QString& path);

} // namespace mvx
