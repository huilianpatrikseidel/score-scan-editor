cmake_minimum_required(VERSION 3.24)

project(ScoreScanEditor VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(SSS_BUILD_SHARED "Build domain libraries and guik as shared libraries / DLLs" ON)
option(SSS_BUILD_TESTS "Build ScoreScanEditorTests (Catch2 v3 + engine + UI offscreen)" ON)

set(SSS_GUIK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../gauderio-ui-kit" CACHE PATH
    "Path to local gauderio-ui-kit repository")

if(NOT EXISTS "${SSS_GUIK_DIR}/CMakeLists.txt")
    message(FATAL_ERROR
        "Gauderio UI Kit not found at SSS_GUIK_DIR='${SSS_GUIK_DIR}'.\n"
        "Set -DSSS_GUIK_DIR=/path/to/gauderio-ui-kit when configuring CMake.")
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

if(SSS_BUILD_SHARED)
    set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)
    set(SSS_LIB_TYPE SHARED)
    if(WIN32)
        set(CMAKE_SHARED_LIBRARY_PREFIX "")
    endif()
else()
    set(SSS_LIB_TYPE STATIC)
endif()

# Gauderio UI Kit (selective link: widgets_std + platform_extras + render_sdf)
set(GUIK_BUILD_SHARED ${SSS_BUILD_SHARED} CACHE BOOL "" FORCE)
set(GUIK_BUILD_MUSIC_WIDGETS OFF CACHE BOOL "" FORCE)
set(GUIK_BUILD_SHOWCASE OFF CACHE BOOL "" FORCE)
set(GUIK_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("${SSS_GUIK_DIR}" "${CMAKE_BINARY_DIR}/_deps/guik" EXCLUDE_FROM_ALL)

include("${SSS_GUIK_DIR}/cmake/GuikBuildNumber.cmake")
guik_setup_app_build_number(
    TARGET sss_version
    NAMESPACE sss
    SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}"
    PROJECT_VERSION "${PROJECT_VERSION}"
)

function(sss_configure_library target_name)
    if(SSS_BUILD_SHARED AND WIN32 AND MINGW)
        target_link_options(${target_name} PRIVATE
            -Wl,--export-all-symbols
            -Wl,--enable-auto-import
            $<$<CONFIG:Release>:-Wl,--gc-sections -s>
        )
    elseif(WIN32 AND MINGW)
        target_link_options(${target_name} PRIVATE $<$<CONFIG:Release>:-Wl,--gc-sections -s>)
    endif()
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(${target_name} PRIVATE
            -Wall -Wextra -Wpedantic -Wno-unused-parameter
            $<$<CONFIG:Release>:-ffunction-sections -fdata-sections>
        )
    endif()
    if(NOT SSS_BUILD_SHARED)
        target_compile_definitions(${target_name} PUBLIC SSS_STATIC)
    endif()
endfunction()

# Embedded Locales (en-US.json + pt-BR.json -> compiled into sssCommon)
set(SSS_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
set(SSS_EMBEDDED_LOC_HPP "${SSS_GENERATED_DIR}/sss_embedded_locales.hpp")
set(SSS_EMBEDDED_LOC_CPP "${SSS_GENERATED_DIR}/sss_embedded_locales.cpp")
add_custom_command(
    OUTPUT "${SSS_EMBEDDED_LOC_HPP}" "${SSS_EMBEDDED_LOC_CPP}"
    COMMAND "${CMAKE_COMMAND}"
        "-DLOCALES_DIR=${CMAKE_CURRENT_SOURCE_DIR}/assets/locales"
        "-DOUT_DIR=${SSS_GENERATED_DIR}"
        "-DOUT_HPP=${SSS_EMBEDDED_LOC_HPP}"
        "-DOUT_CPP=${SSS_EMBEDDED_LOC_CPP}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_assets.cmake"
    DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/locales/en-US.json"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/locales/pt-BR.json"
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_assets.cmake"
    COMMENT "Embedding en-US and pt-BR locale JSONs into sssCommon"
    VERBATIM
)

# ---------------------------------------------------------------------------
# Layer 0: sssCommon
# ---------------------------------------------------------------------------
add_library(sssCommon ${SSS_LIB_TYPE}
    src/common/CommonExport.h
    src/common/Utf8.h
    src/common/Utf8.cpp
    src/common/PlatformPaths.h
    src/common/PlatformPaths.cpp
    src/common/Sha256.h
    src/common/Sha256.cpp
    src/common/I18n.h
    src/common/I18n.cpp
    "${SSS_EMBEDDED_LOC_CPP}"
    "${SSS_EMBEDDED_LOC_HPP}"
)
target_compile_definitions(sssCommon PRIVATE SSSCOMMON_BUILD)
target_include_directories(sssCommon PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${SSS_GENERATED_DIR}"
)
target_link_libraries(sssCommon PUBLIC nlohmann_json::nlohmann_json)
set_target_properties(sssCommon PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(WIN32)
    target_link_libraries(sssCommon PRIVATE shell32 ole32 advapi32)
endif()
sss_configure_library(sssCommon)
guik_add_win32_version_resource(sssCommon
    PRODUCT_NAME "Score Scan Editor"
    DESCRIPTION "Common Platform, UTF-8, SHA-256 & Localization Runtime"
    VERSION_BUILD "AUTO"
)

# ---------------------------------------------------------------------------
# Layer 1: sssDocumentIo (ImageCodec + dynamic PDFium PdfReader + native PDF 1.7 PdfWriter)
# ---------------------------------------------------------------------------
add_library(sssDocumentIo ${SSS_LIB_TYPE}
    src/io/IoExport.h
    src/io/ImageBuffer.h
    src/io/ImageBuffer.cpp
    src/io/ImageCodec.h
    src/io/ImageCodec.cpp
    src/io/PdfReader.h
    src/io/PdfReader.cpp
    src/io/PdfWriter.h
    src/io/PdfWriter.cpp
)
target_compile_definitions(sssDocumentIo PRIVATE SSSIO_BUILD)
target_include_directories(sssDocumentIo PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb")
target_link_libraries(sssDocumentIo PUBLIC sssCommon)
if(UNIX AND NOT APPLE)
    target_link_libraries(sssDocumentIo PRIVATE ${CMAKE_DL_LIBS})
endif()
sss_configure_library(sssDocumentIo)
guik_add_win32_version_resource(sssDocumentIo
    PRODUCT_NAME "Score Scan Editor"
    DESCRIPTION "Image Codec & Native PDF 1.7 / PDFium I/O"
    VERSION_BUILD "AUTO"
)

# ---------------------------------------------------------------------------
# Layer 2: sssScanEngine (Orientation/Split + 4-Corner Staff Cylindrical Dewarp + Auto-Masks)
# ---------------------------------------------------------------------------
add_library(sssScanEngine ${SSS_LIB_TYPE}
    src/engine/EngineExport.h
    src/engine/ScanTypes.h
    src/engine/OrientationSplit.h
    src/engine/OrientationSplit.cpp
    src/engine/StaffCylindricalDewarp.h
    src/engine/StaffCylindricalDewarp.cpp
    src/engine/GpuComputeEngine.h
    src/engine/GpuComputeEngine.cpp
    src/engine/RestoreAutoMasks.h
    src/engine/RestoreAutoMasks.cpp
)
target_compile_definitions(sssScanEngine PRIVATE SSSENGINE_BUILD)
target_link_libraries(sssScanEngine PUBLIC sssDocumentIo sssCommon)
if(WIN32)
    target_link_libraries(sssScanEngine PRIVATE d3d11 dxgi d3dcompiler)
endif()
sss_configure_library(sssScanEngine)
guik_add_win32_version_resource(sssScanEngine
    PRODUCT_NAME "Score Scan Editor"
    DESCRIPTION "Clean-Room Sheet Music Geometry & Restoration Engine"
    VERSION_BUILD "AUTO"
)

# ---------------------------------------------------------------------------
# Layer 3: sssCore (ProjectSession .sss, AppSettings, Presets, UndoCommands, BatchRunner)
# ---------------------------------------------------------------------------
add_library(sssCore ${SSS_LIB_TYPE}
    src/core/CoreExport.h
    src/core/AppSettings.h
    src/core/AppSettings.cpp
    src/core/ProjectSession.h
    src/core/ProjectSession.cpp
    src/core/Presets.h
    src/core/Presets.cpp
    src/core/UndoCommands.h
    src/core/UndoCommands.cpp
    src/core/BatchRunner.h
    src/core/BatchRunner.cpp
)
target_compile_definitions(sssCore PRIVATE SSSCORE_BUILD)
target_link_libraries(sssCore PUBLIC sssScanEngine sssDocumentIo sssCommon)
sss_configure_library(sssCore)
guik_add_win32_version_resource(sssCore
    PRODUCT_NAME "Score Scan Editor"
    DESCRIPTION "Project Session, Undo History & Multithreaded Batch Engine"
    VERSION_BUILD "AUTO"
)

# ---------------------------------------------------------------------------
# Layer 4: sssApp (Native Gauderio UI Kit 4-Workspace Desktop UI)
# ---------------------------------------------------------------------------
add_library(sssApp ${SSS_LIB_TYPE}
    src/ui/AppExport.h
    src/ui/UiDispatcher.h
    src/ui/PageThumbnailProvider.h
    src/ui/PageThumbnailProvider.cpp
    src/ui/AppController.h
    src/ui/AppController.cpp
    src/ui/views/UiConstants.h
    src/ui/views/EmptyDropView.h
    src/ui/views/EmptyDropView.cpp
    src/ui/views/InteractiveScanCanvas.h
    src/ui/views/InteractiveScanCanvas.cpp
    src/ui/views/ImportWorkspaceView.h
    src/ui/views/ImportWorkspaceView.cpp
    src/ui/views/GeometryWorkspaceView.h
    src/ui/views/GeometryWorkspaceView.cpp
    src/ui/views/OutputCleanWorkspaceView.h
    src/ui/views/OutputCleanWorkspaceView.cpp
    src/ui/views/ExportWorkspaceView.h
    src/ui/views/ExportWorkspaceView.cpp
    src/ui/views/DialogsView.h
    src/ui/views/DialogsView.cpp
    src/ui/views/MainWindow.h
    src/ui/views/MainWindow.cpp
)
target_compile_definitions(sssApp PRIVATE
    SSSAPP_BUILD
)
target_link_libraries(sssApp PUBLIC
    sssCore
    guik::widgets_std
    guik::platform_extras
    guik::render_sdf
)
target_link_libraries(sssApp PRIVATE sss_version)
if(WIN32)
    target_link_libraries(sssApp PRIVATE ole32 shell32)
endif()
sss_configure_library(sssApp)
guik_add_win32_version_resource(sssApp
    PRODUCT_NAME "Score Scan Editor"
    DESCRIPTION "Application Controllers & Four-Workspace Views"
    VERSION_BUILD "AUTO"
)

# ---------------------------------------------------------------------------
# Layer 5a: ScoreScanEditor GUI Executable
# ---------------------------------------------------------------------------
add_executable(ScoreScanEditor src/main.cpp)
guik_add_win32_version_resource(ScoreScanEditor
    PRODUCT_NAME "Score Scan Editor"
    DESCRIPTION "Score Scan Editor"
    ICON_PATH "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/app-icon.ico"
    VERSION_BUILD "AUTO"
)
target_link_libraries(ScoreScanEditor PRIVATE sssApp)
if(WIN32)
    target_link_libraries(ScoreScanEditor PRIVATE shell32)
    if(MSVC)
        target_link_options(ScoreScanEditor PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
    else()
        target_link_options(ScoreScanEditor PRIVATE -mwindows $<$<CONFIG:Release>:-Wl,--gc-sections -s>)
    endif()
endif()

# ---------------------------------------------------------------------------
# Layer 5b: ScoreScanEditorCli Headless Console Executable
# ---------------------------------------------------------------------------
add_executable(ScoreScanEditorCli src/cli_main.cpp)
guik_add_win32_version_resource(ScoreScanEditorCli
    PRODUCT_NAME "Score Scan Editor CLI"
    DESCRIPTION "Score Scan Editor Headless Batch Processor"
    ICON_PATH "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/app-icon.ico"
    VERSION_BUILD "AUTO"
)
target_link_libraries(ScoreScanEditorCli PRIVATE sssCore)
if(WIN32)
    target_link_libraries(ScoreScanEditorCli PRIVATE shell32)
    if(MINGW)
        target_link_options(ScoreScanEditorCli PRIVATE $<$<CONFIG:Release>:-Wl,--gc-sections -s>)
    endif()
endif()

# Stage vendored PDFium DLL beside built EXEs if present
set(SSS_VENDORED_PDFIUM_DLL "${CMAKE_CURRENT_SOURCE_DIR}/vendor/pdfium/bin/pdfium.dll")
if(EXISTS "${SSS_VENDORED_PDFIUM_DLL}")
    add_custom_command(TARGET ScoreScanEditor POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${SSS_VENDORED_PDFIUM_DLL}"
            "${CMAKE_BINARY_DIR}/pdfium.dll"
        COMMENT "Staging PDFium DLL into build output"
    )
    add_custom_command(TARGET ScoreScanEditorCli POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${SSS_VENDORED_PDFIUM_DLL}"
            "${CMAKE_BINARY_DIR}/pdfium.dll"
        COMMENT "Staging PDFium DLL for CLI"
    )
endif()

# ---------------------------------------------------------------------------
# Install / Release Bundle Staging
# ---------------------------------------------------------------------------
install(TARGETS ScoreScanEditor ScoreScanEditorCli RUNTIME DESTINATION ".")
if(SSS_BUILD_SHARED)
    install(TARGETS sssCommon sssDocumentIo sssScanEngine sssCore sssApp
        RUNTIME DESTINATION "."
        LIBRARY DESTINATION "."
    )
    install(TARGETS guik_core guik_render_sdf guik_platform_extras guik_widgets_std
        RUNTIME DESTINATION "."
        LIBRARY DESTINATION "."
    )
    if(TARGET guik_yoga)
        install(TARGETS guik_yoga RUNTIME DESTINATION "." LIBRARY DESTINATION ".")
    endif()
    if(TARGET SDL3-shared)
        install(TARGETS SDL3-shared RUNTIME DESTINATION "." LIBRARY DESTINATION ".")
    endif()
    if(TARGET freetype)
        install(TARGETS freetype RUNTIME DESTINATION "." LIBRARY DESTINATION ".")
    endif()
    if(TARGET harfbuzz)
        install(TARGETS harfbuzz RUNTIME DESTINATION "." LIBRARY DESTINATION ".")
    endif()
    if(WIN32 AND MINGW)
        get_filename_component(SSS_COMPILER_BIN_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
        foreach(rt_dll IN ITEMS libc++.dll libunwind.dll libwinpthread-1.dll)
            if(EXISTS "${SSS_COMPILER_BIN_DIR}/${rt_dll}")
                install(FILES "${SSS_COMPILER_BIN_DIR}/${rt_dll}" DESTINATION ".")
            endif()
        endforeach()
    endif()
endif()
if(EXISTS "${SSS_VENDORED_PDFIUM_DLL}")
    install(FILES "${SSS_VENDORED_PDFIUM_DLL}" DESTINATION ".")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/vendor/pdfium/LICENSE")
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/vendor/pdfium/LICENSE" DESTINATION "." RENAME "LICENSE-PDFIUM.txt")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE.txt")
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE.txt" DESTINATION ".")
endif()

# ---------------------------------------------------------------------------
# Tests (Catch2 v3)
# ---------------------------------------------------------------------------
if(SSS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
