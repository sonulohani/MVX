// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/graphics/ShaderLoader.hpp>

#include <QFile>

namespace mvx {

Result<QShader> loadShader(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return makeError(ErrorCode::ShaderError, "cannot open shader '" + path.toStdString() + "'");
    const QShader s = QShader::fromSerialized(f.readAll());
    if (!s.isValid())
        return makeError(ErrorCode::ShaderError, "'" + path.toStdString() + "' is not a valid .qsb file");
    return s;
}

} // namespace mvx
