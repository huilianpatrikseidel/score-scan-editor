#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include <guik/guik.hpp>

#include "core/ProjectSession.h"
#include "ui/AppExport.h"

namespace sss {

/// Asynchronous worker-thread thumbnail decoder + GPU texture cache.
class SSSAPP_EXPORT AsyncThumbnailCache {
public:
    explicit AsyncThumbnailCache(guik::ApplicationContext& app);
    ~AsyncThumbnailCache();

    AsyncThumbnailCache(const AsyncThumbnailCache&) = delete;
    AsyncThumbnailCache& operator=(const AsyncThumbnailCache&) = delete;

    [[nodiscard]] guik::TextureHandle getTexture(uint64_t pageId) const;
    [[nodiscard]] guik::Vec2I getSize(uint64_t pageId) const;

    void requestThumbnail(uint64_t pageId, const SourceItem& src, int halfIndex);
    void invalidate(uint64_t pageId);
    void clear();

    guik::Signal<uint64_t, guik::TextureHandle, guik::Vec2I> onThumbnailReady;

private:
    struct Job {
        uint64_t pageId{0};
        SourceItem src;
        int halfIndex{0};
        uint64_t generation{0};
    };

    void workerLoop();

    guik::ApplicationContext& m_app;
    mutable std::mutex m_cacheMutex;
    std::unordered_map<uint64_t, guik::TextureHandle> m_textures;
    std::unordered_map<uint64_t, guik::Vec2I> m_sizes;
    std::unordered_set<uint64_t> m_inFlight;

    std::mutex m_queueMutex;
    std::condition_variable m_cv;
    std::deque<Job> m_queue;
    std::atomic<bool> m_stop{false};
    std::atomic<uint64_t> m_generation{1};
    std::thread m_worker;
};

} // namespace sss
