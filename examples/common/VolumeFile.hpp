// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Example helper: loads a volume from whatever the user points at. The library's loaders are format specific
// on purpose; choosing one from a path is application policy, so it lives here and not in MVX::Imaging.
//
//   *.nrrd, *.nhdr        NRRD
//   *.nii, *.nii.gz       NIfTI
//   a directory           the DICOM series inside it (the largest one when there are several)
//   *.dcm, *.dicom, *.ima a DICOM file: the series of the directory it is in
#pragma once

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <memory>
#include <string>

#include <mvx/core/Result.hpp>
#include <mvx/imaging/ImageVolume.hpp>
#include <mvx/imaging/NrrdIo.hpp>
#if MVX_EXAMPLE_HAS_NIFTI
#include <mvx/imaging/NiftiIo.hpp>
#endif
#if MVX_EXAMPLE_HAS_DICOM
#include <mvx/imaging/DicomIo.hpp>
#endif

namespace mvx::examples {

struct LoadedVolume {
    std::shared_ptr<const ImageVolume> volume;
    std::string format;  ///< "NRRD", "NIfTI" or "DICOM"
    std::string note;    ///< something the user should know (e.g. other series were ignored); may be empty
};

namespace detail {

inline std::string lowerCase(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

inline bool endsWith(const std::string& s, const char* suffix)
{
    const std::string x(suffix);
    return s.size() >= x.size() && s.compare(s.size() - x.size(), x.size(), x) == 0;
}

inline std::filesystem::path utf8Path(const std::string& s)
{
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

inline std::string utf8String(const std::filesystem::path& p)
{
    const std::u8string s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}

#if MVX_EXAMPLE_HAS_DICOM
inline Result<LoadedVolume> loadDicomFolder(const std::string& directory)
{
    auto series = listDicomSeries(directory);
    if (!series)
        return series.error();
    if (series.value().empty())
        return makeError(ErrorCode::InvalidArgument, "no DICOM images found in " + directory);
    const auto best = std::max_element(series.value().begin(), series.value().end(),
                                       [](const DicomSeriesInfo& a, const DicomSeriesInfo& b) {
                                           return a.imageCount < b.imageCount;
                                       });
    DicomLoadOptions options;
    options.seriesInstanceUid = best->seriesInstanceUid;
    auto loaded = loadDicomSeries(directory, options);
    if (!loaded)
        return loaded.error();

    LoadedVolume out;
    out.volume = loaded.value().volume;
    out.format = "DICOM";
    if (series.value().size() > 1)
        out.note = "using the largest of " + std::to_string(series.value().size()) + " series (" +
                   std::to_string(best->imageCount) + " images, " + best->modality + " " + best->seriesDescription + ")";
    return out;
}
#endif

} // namespace detail

[[nodiscard]] inline Result<LoadedVolume> loadVolumeFile(const std::string& path)
{
    namespace fs = std::filesystem;
    const std::string lower = detail::lowerCase(path);
    std::error_code ec;
    const fs::path p = detail::utf8Path(path);

    auto wrap = [](Result<std::shared_ptr<const ImageVolume>> r, const char* format) -> Result<LoadedVolume> {
        if (!r)
            return r.error();
        return LoadedVolume{std::move(r).value(), format, {}};
    };

    if (detail::endsWith(lower, ".nrrd") || detail::endsWith(lower, ".nhdr"))
        return wrap(loadNrrd(path), "NRRD");

    if (detail::endsWith(lower, ".nii") || detail::endsWith(lower, ".nii.gz")) {
#if MVX_EXAMPLE_HAS_NIFTI
        return wrap(loadNifti(path), "NIfTI");
#else
        return makeError(ErrorCode::Unsupported, "this build has no NIfTI support (MVX_ENABLE_NIFTI is OFF)");
#endif
    }

    const bool isDir = fs::is_directory(p, ec);
    const bool dicomFile = detail::endsWith(lower, ".dcm") || detail::endsWith(lower, ".dicom") ||
                           detail::endsWith(lower, ".ima");
    if (isDir || dicomFile) {
#if MVX_EXAMPLE_HAS_DICOM
        return detail::loadDicomFolder(isDir ? path : detail::utf8String(p.parent_path().empty() ? fs::path(".")
                                                                                              : p.parent_path()));
#else
        return makeError(ErrorCode::Unsupported, "this build has no DICOM support (MVX_ENABLE_DICOM is OFF)");
#endif
    }
    return makeError(ErrorCode::InvalidArgument,
                     path + ": unknown volume format (use .nrrd, .nii, .nii.gz or a DICOM directory)");
}

} // namespace mvx::examples
