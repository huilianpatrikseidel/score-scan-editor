#pragma once

#include <functional>
#include <memory>

#include <guik/guik.hpp>

#include "ui/AppExport.h"
#include "ui/PageThumbnailProvider.h"
#include "ui/views/InteractiveScanCanvas.h"

namespace sss {

class AppController;

class SSSAPP_EXPORT GeometryWorkspaceView {
public:
    GeometryWorkspaceView(guik::ApplicationContext& app,
                          guik::Widget* parent,
                          AppController& controller,
                          guik::AsyncThumbnailCache& sharedCache,
                          std::shared_ptr<PageThumbnailProvider> provider,
                          std::function<void()> onNextWorkspace);
    ~GeometryWorkspaceView();

    [[nodiscard]] guik::Widget* root() const noexcept { return m_root; }
    void setActive(bool active);
    void refreshTexts();
    void syncFilmstrip();
    void syncFromController();

private:
    void reloadCanvasTexture();
    void releasePreviewTexture();

    guik::ApplicationContext& m_app;
    AppController& m_ctrl;
    guik::AsyncThumbnailCache& m_thumbCache;
    std::shared_ptr<PageThumbnailProvider> m_thumbProvider;
    std::function<void()> m_onNext;
    bool m_active{false};
    bool m_syncing{false};
    bool m_showDewarped{false};
    uint64_t m_loadedPageId{0};
    uint64_t m_loadedGeomRev{0};
    bool m_loadedDewarped{false};
    guik::TextureHandle m_previewTex{0};

    guik::Widget* m_root{nullptr};
    guik::Label* m_pageLbl{nullptr};
    guik::Button* m_toggleDewarpBtn{nullptr};
    guik::Button* m_resetZoomBtn{nullptr};
    InteractiveScanCanvas* m_canvas{nullptr};
    guik::ThumbnailGrid* m_filmstrip{nullptr};

    // Inspector
    guik::Label* m_hintLbl{nullptr};
    guik::Button* m_redetectBtn{nullptr};
    guik::Label* m_nodesLbl{nullptr};
    guik::Button* m_addNodeBtn{nullptr};
    guik::Button* m_subdivideBtn{nullptr};
    guik::Button* m_resetCurvesBtn{nullptr};
    guik::Label* m_marginLbl{nullptr};
    guik::InputStepper* m_topMm{nullptr};
    guik::InputStepper* m_rightMm{nullptr};
    guik::InputStepper* m_botMm{nullptr};
    guik::InputStepper* m_leftMm{nullptr};
    guik::Button* m_applyMarginsBtn{nullptr};
    guik::Label* m_splitsLbl{nullptr};
    guik::Button* m_addSplitBtn{nullptr};
    guik::Button* m_clearSplitsBtn{nullptr};
    guik::Button* m_nextBtn{nullptr};
};

} // namespace sss
