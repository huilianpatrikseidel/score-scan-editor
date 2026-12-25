#include "ui/AsyncThumbnailCache.h"
#include "core/BatchRunner.h"
#include "io/ImageBuffer.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace sss {

AsyncThumbnailCache::AsyncThumbnailCache(guik::ApplicationContext& app)
    : m_app(app) {
    m_worker = std::thread([this]() { workerLoop(); });
}

AsyncThumbnailCache::~AsyncThumbnailCache() {
    m_stop.store(true);
    m_cv.notify_all();
    if (m_worker.joinable()) m_worker.join();
    clear();
}

guik::TextureHandle AsyncThumbnailCache::getTexture(uint64_t pageId) const {
    std::lock_guard lock(m_cacheMutex);
    auto it = m_textures.find(pageId);
    return (it != m_textures.end()) ? it->second : 0;
}

guik::Vec2I AsyncThumbnailCache::getSize(uint64_t pageId) const {
    std::lock_guard lock(m_cacheMutex);
    auto it = m_sizes.find(pageId);
    return (it != m_sizes.end()) ? it->second : guik::Vec2I{0, 0};
}

void AsyncThumbnailCache::requestThumbnail(uint64_t pageId, const SourceItem& src, int halfIndex) {
    if (pageId == 0) return;
    {
        std::lock_guard lock(m_cacheMutex);
        if (m_textures.contains(pageId) || m_inFlight.contains(pageId)) return;
        m_inFlight.insert(pageId);
    }
    {
        std::lock_guard lock(m_queueMutex);
        m_queue.push_back({pageId, src, halfIndex, m_generation.load()});
    }
    m_cv.notify_one();
}

void AsyncThumbnailCache::invalidate(uint64_t pageId) {
    guik::TextureHandle tex = 0;
    {
        std::lock_guard lock(m_cacheMutex);
        if (auto it = m_textures.find(pageId); it != m_textures.end()) {
            tex = it->second;
            m_textures.erase(it);
        }
        m_sizes.erase(pageId);
        m_inFlight.erase(pageId);
    }
    if (tex != 0 && m_app.renderer()) {
        m_app.renderer()->destroyTexture(tex);
    }
}

void AsyncThumbnailCache::clear() {
    ++m_generation;
    std::vector<guik::TextureHandle> toDestroy;
    {
        std::lock_guard lock(m_cacheMutex);
        for (const auto& [_, tex] : m_textures) {
            if (tex != 0) toDestroy.push_back(tex);
        }
        m_textures.clear();
        m_sizes.clear();
        m_inFlight.clear();
    }
    {
        std::lock_guard lock(m_queueMutex);
        m_queue.clear();
    }
    if (auto* r = m_app.renderer()) {
        for (auto tex : toDestroy) r->destroyTexture(tex);
    }
}

void AsyncThumbnailCache::workerLoop() {
    for (;;) {
        Job job;
        {
            std::unique_lock lock(m_queueMutex);
            m_cv.wait(lock, [this]() { return m_stop.load() || !m_queue.empty(); });
            if (m_stop.load() && m_queue.empty()) return;
            job = std::move(m_queue.front());
            m_queue.pop_front();
        }
        if (m_stop.load() || job.generation != m_generation.load()) continue;

        const ImageBuffer upright = loadUprightPageSource(job.src, job.halfIndex);
        if (upright.empty()) {
            std::lock_guard lock(m_cacheMutex);
            m_inFlight.erase(job.pageId);
            continue;
        }
        constexpr int32_t kMaxThumb = 256;
        const float scale = static_cast<float>(kMaxThumb) / static_cast<float>(std::max(upright.width, upright.height));
        const int32_t tw = (scale < 1.0f) ? std::max(16, static_cast<int32_t>(std::lround(upright.width * scale))) : upright.width;
        const int32_t th = (scale < 1.0f) ? std::max(16, static_cast<int32_t>(std::lround(upright.height * scale))) : upright.height;
        const ImageBuffer rgba = upright.resizeArea(tw, th).toRgba8();

        const uint64_t gen = job.generation;
        const uint64_t pid = job.pageId;
        m_app.post([this, pid, gen, rgba = std::move(rgba)]() {
            if (m_stop.load() || gen != m_generation.load()) return;
            auto* r = m_app.renderer();
            if (!r) return;
            const guik::TextureHandle tex = r->createTextureRgba8(
                rgba.width, rgba.height,
                std::span<const uint8_t>(rgba.pixels.data(), rgba.pixels.size()));
            guik::Vec2I sz{rgba.width, rgba.height};
            {
                std::lock_guard lock(m_cacheMutex);
                if (auto old = m_textures.find(pid); old != m_textures.end() && old->second != 0) {
                    r->destroyTexture(old->second);
                }
                m_textures[pid] = tex;
                m_sizes[pid] = sz;
                m_inFlight.erase(pid);
            }
            onThumbnailReady.emit(pid, tex, sz);
        });
    }
}

} // namespace sss
