#pragma once

#include <memory>

#include <rhi/qrhi.h>

namespace mvx {

/// RAII owner of a QRhi resource. Destruction goes through
/// QRhiResource::deleteLater(), which QRhi defers until frames that may still
/// reference the resource have completed.
struct RhiDeleter {
    void operator()(QRhiResource* r) const noexcept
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
