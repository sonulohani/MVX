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
