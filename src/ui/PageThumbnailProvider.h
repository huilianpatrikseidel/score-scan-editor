#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>

#include <guik/platform/thumbnail_provider.hpp>

#include "core/ProjectSession.h"
#include "ui/AppExport.h"

namespace sss {

/// Pluggable guik::IThumbnailProvider for Score Scan Editor scanned pages
/// (supports split double-page spreads via halfIndex and CW rotation).
class SSSAPP_EXPORT PageThumbnailProvider final : public guik::IThumbnailProvider {
public:
    static std::string makeKey(uint64_t pageId);

    void registerPage(uint64_t pageId, const SourceItem& src, int halfIndex);
    void clear();

    [[nodiscard]] guik::ThumbnailDecodeResult decode(
        const guik::ThumbnailRequest& req,
        const guik::CancellationToken& cancel) override;

private:
    struct PageSpec {
        SourceItem src;
        int halfIndex{0};
    };

    std::mutex m_mutex;
    std::unordered_map<std::string, PageSpec> m_specs;
};

} // namespace sss
