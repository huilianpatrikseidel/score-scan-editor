#pragma once

#include <guik/guik.hpp>

#include "ui/AppExport.h"

namespace sss {

class AppController;

class SSSAPP_EXPORT EmptyDropView {
public:
    EmptyDropView(guik::ApplicationContext& app, guik::Window* win,
                  guik::Widget* parent, AppController& controller);

    [[nodiscard]] guik::Widget* root() const noexcept { return m_emptyState; }
    void refreshTexts();

private:
    void promptOpenFolder();
    void promptOpenFiles();
    void promptOpenProject();

    guik::ApplicationContext& m_app;
    guik::Window* m_win{nullptr};
    AppController& m_ctrl;

    guik::EmptyState* m_emptyState{nullptr};
};

} // namespace sss
