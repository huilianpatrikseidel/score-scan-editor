#pragma once

#include <functional>
#include <memory>

#include <guik/guik.hpp>

#include "io/ImageBuffer.h"
#include "ui/AppExport.h"
#include "ui/PageThumbnailProvider.h"
#include "ui/views/InteractiveScanCanvas.h"

namespace sss {

class AppController;

class SSSAPP_EXPORT OutputCleanWorkspaceView {
public:
    OutputCleanWorkspaceView(guik::ApplicationContext& app,
                             guik::Widget* parent,
                             AppController& controller,
                             guik::AsyncThumbnailCache& sharedCache,
                             std::shared_ptr<PageThumbnailProvider> provider,
                             std::function<void()> onNextWorkspace);
    ~OutputCleanWorkspaceView();

    [[nodiscard]] guik::Widget* root() const noexcept { return m_root; }
    void setActive(bool active);
    void toggleCheckLayerXRay();
    [[nodiscard]] bool isCheckLayerActive() const noexcept { return m_checkLayer; }
    void adjustBrushRadius(float delta);
    void refreshTexts();
    void syncFilmstrip();
    void syncFromController();

private:
    void rebuildPreviewTexture(bool forceRecompute);
    void releasePreviewTexture();
    void pushRestorationFromControls();

    guik::ApplicationContext& m_app;
    AppController& m_ctrl;
    guik::AsyncThumbnailCache& m_thumbCache;
    std::shared_ptr<PageThumbnailProvider> m_thumbProvider;
    std::function<void()> m_onNext;
    bool m_active{false};
    bool m_syncing{false};
    bool m_checkLayer{false};

    uint64_t m_cachedPageId{0};
    uint64_t m_cachedGeomRev{0};
    uint64_t m_cachedRestRev{0};
    ImageBuffer m_cachedDewarped;
    ImageBuffer m_cachedNormalized;
    ImageBuffer m_cachedCleanGray;
    guik::TextureHandle m_previewTex{0};

    guik::Widget* m_root{nullptr};
    guik::Button* m_xrayBtn{nullptr};
    guik::Label* m_toolHintLbl{nullptr};
    guik::InputStepper* m_brushSizeStep{nullptr};
    guik::Button* m_clearRetouchBtn{nullptr};
    guik::Button* m_resetZoomBtn{nullptr};
    InteractiveScanCanvas* m_canvas{nullptr};
    guik::ThumbnailGrid* m_filmstrip{nullptr};

    // Inspector
    guik::Label* m_modeLbl{nullptr};
    guik::SegmentedButton* m_modeSeg{nullptr};
    guik::Label* m_algoLbl{nullptr};
    guik::SegmentedButton* m_algoSeg{nullptr};
    guik::Label* m_dpiLbl{nullptr};
    guik::SegmentedButton* m_dpiSeg{nullptr};
    guik::Slider* m_intensitySlider{nullptr};
    guik::Label* m_masksLbl{nullptr};
    guik::Checkbox* m_marginMaskChk{nullptr};
    guik::Checkbox* m_intersysMaskChk{nullptr};
    guik::Checkbox* m_despeckleChk{nullptr};
    guik::Button* m_applyBatchBtn{nullptr};
    guik::Button* m_nextBtn{nullptr};
};

} // namespace sss
