#include "ui/PageThumbnailProvider.h"

#include "core/BatchRunner.h"
#include "io/ImageBuffer.h"

#include <algorithm>
#include <cmath>

namespace sss {

std::string PageThumbnailProvider::makeKey(uint64_t pageId) {
    return "page:" + std::to_string(pageId);
}

void PageThumbnailProvider::registerPage(uint64_t pageId, const SourceItem& src, int halfIndex) {
    if (pageId == 0) return;
    std::lock_guard lock(m_mutex);
    m_specs[makeKey(pageId)] = PageSpec{src, halfIndex};
}

void PageThumbnailProvider::clear() {
    std::lock_guard lock(m_mutex);
    m_specs.clear();
}

guik::ThumbnailDecodeResult PageThumbnailProvider::decode(
    const guik::ThumbnailRequest& req,
    const guik::CancellationToken& cancel) {
    guik::ThumbnailDecodeResult res{};
    if (cancel.isCancelled()) return res;

    PageSpec spec{};
    {
        std::lock_guard lock(m_mutex);
        const auto it = m_specs.find(req.key);
        if (it == m_specs.end()) return res;
        spec = it->second;
    }

    const ImageBuffer upright = loadUprightPageSource(spec.src, spec.halfIndex);
    if (upright.empty() || cancel.isCancelled()) return res;

    const int32_t maxDim = std::max(16, std::max(req.max_width, req.max_height));
    const float scale = static_cast<float>(maxDim) /
                        static_cast<float>(std::max(upright.width, upright.height));
    const int32_t tw = (scale < 1.0f)
        ? std::max(16, static_cast<int32_t>(std::lround(upright.width * scale)))
        : upright.width;
    const int32_t th = (scale < 1.0f)
        ? std::max(16, static_cast<int32_t>(std::lround(upright.height * scale)))
        : upright.height;

    ImageBuffer rgba = upright.resizeArea(tw, th).toRgba8();
    if (rgba.empty() || cancel.isCancelled()) return res;

    res.image.width = rgba.width;
    res.image.height = rgba.height;
    res.image.rgba = std::move(rgba.pixels);
    res.source = guik::ThumbnailSource::Decoded;
    return res;
}

} // namespace sss
