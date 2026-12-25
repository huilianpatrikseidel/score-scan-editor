#include "core/Presets.h"

namespace sss {

std::vector<ScanPreset> builtInPresets() {
    ScanPreset score;
    score.id = "score";
    score.name = "Hinário / Partitura Impressa";
    score.profile = DocumentProfile::MusicScore;
    score.restoration.color_mode = OutputColorMode::NormalizedGrayscale;
    score.restoration.target_dpi = 600;
    score.restoration.intensity = 0.52f;
    score.restoration.auto_margin_clean = true;
    score.restoration.auto_intersystem_clean = true;
    score.restoration.auto_despeckle = true;
    score.margin_mm = 7.0f;

    ScanPreset manuscript;
    manuscript.id = "manuscript";
    manuscript.name = "Manuscrito Musical (Musica Brasilis)";
    manuscript.profile = DocumentProfile::Manuscript;
    manuscript.restoration.color_mode = OutputColorMode::NormalizedGrayscale;
    manuscript.restoration.target_dpi = 600;
    manuscript.restoration.intensity = 0.65f;
    manuscript.restoration.auto_margin_clean = true;
    manuscript.restoration.auto_intersystem_clean = true;
    manuscript.restoration.auto_despeckle = true;
    manuscript.margin_mm = 8.0f;

    ScanPreset book;
    book.id = "book";
    book.name = "Livro / Texto & Índices";
    book.profile = DocumentProfile::BookText;
    book.restoration.color_mode = OutputColorMode::Mixed;
    book.restoration.bw_algo = BwAlgorithm::Sauvola;
    book.restoration.target_dpi = 600;
    book.restoration.intensity = 0.50f;
    book.restoration.auto_margin_clean = true;
    book.restoration.auto_intersystem_clean = false;
    book.restoration.auto_despeckle = true;
    book.margin_mm = 9.0f;

    return {score, manuscript, book};
}

ScanPreset presetForProfile(DocumentProfile profile, int32_t defaultDpi) {
    const auto all = builtInPresets();
    for (auto p : all) {
        if (p.profile == profile) {
            p.restoration.target_dpi = (defaultDpi >= 450) ? 600 : 300;
            return p;
        }
    }
    ScanPreset p = all.front();
    p.restoration.target_dpi = (defaultDpi >= 450) ? 600 : 300;
    return p;
}

} // namespace sss
