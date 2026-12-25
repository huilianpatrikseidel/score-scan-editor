include(FetchContent)

set(_saved_shared ${BUILD_SHARED_LIBS})
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    Catch2
    URL https://github.com/catchorg/Catch2/archive/refs/tags/v3.16.1.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(Catch2)
set(BUILD_SHARED_LIBS ${_saved_shared} CACHE BOOL "" FORCE)

add_executable(ScoreScanEditorTests
    test_helpers.h
    test_io.cpp
    test_engine.cpp
    test_core.cpp
    test_ui_golden.cpp
)

set_target_properties(ScoreScanEditorTests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)

target_link_libraries(ScoreScanEditorTests PRIVATE
    sssApp
    sssCore
    sssScanEngine
    sssDocumentIo
    sssCommon
    Catch2::Catch2WithMain
)

if(NOT MSVC)
    target_compile_options(ScoreScanEditorTests PRIVATE -Wall -Wextra -Wpedantic -Wno-unused-parameter)
endif()

add_test(NAME ScoreScanEditorTests COMMAND ScoreScanEditorTests)
add_test(NAME ScoreScanEditorTests_UI_WCAG COMMAND ScoreScanEditorTests "[ui]")
