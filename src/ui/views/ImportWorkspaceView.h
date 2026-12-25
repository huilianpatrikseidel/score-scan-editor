#pragma once

#include <functional>

#include <guik/guik.hpp>

#include "ui/AppExport.h"
#include "ui/AsyncThumbnailCache.h"

namespace sss {

class AppController;

class SSSAPP_EXPORT ImportWorkspaceView {
public:
    ImportWorkspaceView(guik::ApplicationContext& app,
                        guik::Widget* parent,
                        AppController& controller,
                        AsyncThumbnailCache& sharedCache,
                        std::function<void()> onNextWorkspace);

    [[nodiscard]] guik::Widget* root() const noexcept { return m_root; }
    void refreshTexts();
    void syncGridItems();
    void syncInspector();

private:
    void requestVisibleThumbs(size_t first, size_t last);

    AppController& m_ctrl;
    AsyncThumbnailCache& m_thumbCache;
    std::function<void()> m_onNext;
    bool m_syncing{false};

    guik::Widget* m_root{nullptr};
    guik::Textbox* m_searchBox{nullptr};
    guik::SegmentedButton* m_filterSeg{nullptr};
    guik::Label* m_countLbl{nullptr};
    guik::ThumbnailGrid* m_grid{nullptr};

    // Inspector
    guik::Label* m_profileLbl{nullptr};
    guik::DropdownList* m_profileDrop{nullptr};
    guik::Label* m_rotLbl{nullptr};
    guik::SegmentedButton* m_rotSeg{nullptr};
    guik::Label* m_splitLbl{nullptr};
    guik::SegmentedButton* m_splitSeg{nullptr};
    guik::InputStepper* m_spineStep{nullptr};
    guik::Label* m_workLbl{nullptr};
    guik::Checkbox* m_startsNewWorkChk{nullptr};
    guik::Checkbox* m_excludeChk{nullptr};
    guik::Textbox* m_workSlugBox{nullptr};
    guik::Button* m_applyProfileBtn{nullptr};
    guik::Button* m_nextBtn{nullptr};
};

} // namespace sss
