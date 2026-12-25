#include "common/Utf8.h"
#include "core/BatchRunner.h"
#include "core/Presets.h"
#include "core/ProjectSession.h"

#include <iostream>
#include <string>
#include <vector>

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <shellapi.h>
#endif

namespace {

std::vector<std::string> getArgsUtf8(int argc, char** argv) {
    std::vector<std::string> out;
#if defined(_WIN32)
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (wargv) {
        for (int i = 1; i < wargc; ++i) out.push_back(sss::fromWide(wargv[i]));
        LocalFree(wargv);
        return out;
    }
#endif
    for (int i = 1; i < argc; ++i) out.emplace_back(argv[i]);
    return out;
}

void printUsage() {
    std::cout
        << "ScoreScanEditorCli - Headless Sheet Music & Book Scanner\n"
        << "Usage:\n"
        << "  ScoreScanEditorCli [--input <path> ...] [--project <file.sse>]\n"
        << "                     [--profile score|manuscript|book]\n"
        << "                     [--mode gray|bw|mixed] [--dpi 300|600]\n"
        << "                     [--export-dir <dir>]\n"
        << "                     [--export-mode single-pdf|per-work-pdf|images|both]\n"
        << "                     [--image-format png|jpg|tiff]\n"
        << "                     [--manifest-out <manifest.json>]\n";
}

} // namespace

int main(int argc, char** argv) {
    const auto args = getArgsUtf8(argc, argv);
    if (args.empty()) {
        printUsage();
        return 1;
    }

    std::vector<std::string> inputs;
    std::string projectPath;
    std::string exportDir;
    std::string manifestPath;
    sss::DocumentProfile profile = sss::DocumentProfile::MusicScore;
    bool hasProfileOverride = false;
    sss::OutputColorMode mode = sss::OutputColorMode::NormalizedGrayscale;
    bool hasModeOverride = false;
    int32_t dpi = 600;
    bool hasDpiOverride = false;
    sss::ExportGroupingMode exportMode = sss::ExportGroupingMode::SinglePdf;
    bool hasExportModeOverride = false;
    sss::ExportImageFormat imageFmt = sss::ExportImageFormat::Png;
    bool hasImageFmtOverride = false;

    for (size_t i = 0; i < args.size(); ++i) {
        const auto& a = args[i];
        auto needNext = [&](const char* flag) -> std::string {
            if (i + 1 >= args.size()) {
                std::cerr << "Missing value for " << flag << "\n";
                std::exit(2);
            }
            return args[++i];
        };
        if (a == "-h" || a == "--help") { printUsage(); return 0; }
        else if (a == "--input") {
            while (i + 1 < args.size() && !args[i + 1].starts_with("--")) {
                inputs.push_back(args[++i]);
            }
        }
        else if (a == "--project") projectPath = needNext("--project");
        else if (a == "--export-dir") exportDir = needNext("--export-dir");
        else if (a == "--manifest-out") manifestPath = needNext("--manifest-out");
        else if (a == "--profile") {
            const std::string v = sss::toLowerAscii(needNext("--profile"));
            if (v == "manuscript") profile = sss::DocumentProfile::Manuscript;
            else if (v == "book") profile = sss::DocumentProfile::BookText;
            else profile = sss::DocumentProfile::MusicScore;
            hasProfileOverride = true;
        }
        else if (a == "--mode") {
            const std::string v = sss::toLowerAscii(needNext("--mode"));
            if (v == "bw") mode = sss::OutputColorMode::BlackAndWhite;
            else if (v == "mixed") mode = sss::OutputColorMode::Mixed;
            else mode = sss::OutputColorMode::NormalizedGrayscale;
            hasModeOverride = true;
        }
        else if (a == "--dpi") {
            const int parsed = std::stoi(needNext("--dpi"));
            dpi = (parsed >= 450) ? 600 : 300;
            hasDpiOverride = true;
        }
        else if (a == "--export-mode") {
            const std::string v = sss::toLowerAscii(needNext("--export-mode"));
            if (v == "per-work-pdf") exportMode = sss::ExportGroupingMode::PdfPerWork;
            else if (v == "images") exportMode = sss::ExportGroupingMode::ImagesOnly;
            else if (v == "both") exportMode = sss::ExportGroupingMode::PdfAndImages;
            else exportMode = sss::ExportGroupingMode::SinglePdf;
            hasExportModeOverride = true;
        }
        else if (a == "--image-format") {
            const std::string v = sss::toLowerAscii(needNext("--image-format"));
            if (v == "jpg" || v == "jpeg") imageFmt = sss::ExportImageFormat::Jpeg;
            else if (v == "tif" || v == "tiff") imageFmt = sss::ExportImageFormat::Tiff;
            else imageFmt = sss::ExportImageFormat::Png;
            hasImageFmtOverride = true;
        }
        else if (!a.starts_with("-")) {
            inputs.push_back(a);
        } else {
            std::cerr << "Unknown option: " << a << "\n";
            return 2;
        }
    }

    sss::ProjectSession session;
    if (!projectPath.empty() && inputs.empty()) {
        if (!session.loadFromFile(projectPath)) {
            std::cerr << "Failed to load project: " << projectPath << "\n";
            return 1;
        }
    } else if (!inputs.empty()) {
        if (!projectPath.empty()) session.loadFromFile(projectPath);
        auto preset = sss::presetForProfile(profile, dpi);
        if (hasModeOverride) preset.restoration.color_mode = mode;
        if (hasDpiOverride) preset.restoration.target_dpi = dpi;
        std::vector<std::string> warnings;
        const bool ok = sss::analyzeInputsIntoSession(
            session, inputs, profile, preset.restoration, nullptr,
            [](const sss::AnalysisProgress& prog) {
                std::cout << "[analyze " << prog.current << "/" << prog.total << "] " << prog.label << "\n";
            },
            &warnings);
        for (const auto& w : warnings) std::cerr << "[warn] " << w << "\n";
        if (!ok) {
            std::cerr << "Analysis failed or produced no readable inputs.\n";
            return 1;
        }
        if (!projectPath.empty()) {
            if (session.saveToFile(projectPath)) {
                std::cout << "[project] Saved " << projectPath << "\n";
            } else {
                std::cerr << "[warn] Failed to save project " << projectPath << "\n";
            }
        }
    } else {
        std::cerr << "Provide --input or --project.\n";
        return 2;
    }

    if (hasProfileOverride) session.profile = profile;
    if (hasModeOverride || hasDpiOverride) {
        for (auto& p : session.pages) {
            if (hasModeOverride) p.restoration.color_mode = mode;
            if (hasDpiOverride) p.restoration.target_dpi = dpi;
        }
    }
    if (!exportDir.empty()) session.export_config.output_dir = exportDir;
    if (hasExportModeOverride) session.export_config.grouping = exportMode;
    if (hasImageFmtOverride) session.export_config.image_format = imageFmt;

    if (!exportDir.empty() || !manifestPath.empty()) {
        const auto res = sss::executeBatchExport(
            session, nullptr,
            [](const sss::AnalysisProgress& prog) {
                std::cout << "[export " << prog.current << "/" << prog.total << "] " << prog.label << "\n";
            },
            manifestPath);
        std::cout << "[done] exported=" << res.exported_files
                  << " failed=" << res.failed_files
                  << " pages=" << session.pages.size() << "\n";
        for (const auto& err : res.errors) std::cerr << "[error] " << err << "\n";
        return res.failed_files == 0 ? 0 : 1;
    }

    std::cout << "[done] sources=" << session.sources.size()
              << " pages=" << session.pages.size() << "\n";
    return 0;
}
