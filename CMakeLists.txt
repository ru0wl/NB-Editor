cmake_minimum_required(VERSION 3.21)
project(NBEditor VERSION 0.4.1 LANGUAGES CXX)

include(CTest)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets OpenGL OpenGLWidgets Concurrent)
find_package(assimp CONFIG REQUIRED)
find_package(ZLIB REQUIRED)

set(NBEDITOR_CORE_SOURCES
    src/core/TruckDocument.cpp
    src/core/TruckDocument.h
    src/core/TruckParser.cpp
    src/core/TruckParser.h
)

# Rigs of Rods knowledge (section schema, linter, masses, break analysis, groups,
# calculators). Plain C++, no Qt.
add_library(nbeditor_ror STATIC
    src/ror/RorText.cpp
    src/ror/RorText.hpp
    src/ror/RorSchema.cpp
    src/ror/RorSchema.hpp
    src/ror/RorAnalysis.cpp
    src/ror/RorAnalysis.hpp
    src/ror/RorScan.cpp
    src/ror/RorScan.hpp
    src/ror/RorEdit.cpp
    src/ror/RorEdit.hpp
    src/ror/RorCalc.cpp
    src/ror/RorCalc.hpp
)
target_include_directories(nbeditor_ror PUBLIC src)
set_target_properties(nbeditor_ror PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)

add_executable(nb-editor
    src/app/main.cpp
    src/core/ZipArchive.cpp
    src/core/ZipArchive.h
    src/app/MainWindow.cpp
    src/app/MainWindow.h
    src/app/AnalysisPanel.cpp
    src/app/AnalysisPanel.h
    src/app/CodeEditor.cpp
    src/app/CodeEditor.h
    src/app/DropdownPanel.cpp
    src/app/DropdownPanel.h
    src/app/GroupsPanel.cpp
    src/app/Logging.cpp
    src/app/Logging.h
    src/app/KeybindDialog.cpp
    src/app/KeybindDialog.h
    src/app/AppearanceDialog.cpp
    src/app/AppearanceDialog.h
    src/app/GroupsPanel.h
    src/app/PartsPanel.cpp
    src/app/PartsPanel.h
    src/app/RorHighlighter.cpp
    src/app/RorHighlighter.h
    src/app/RorUi.cpp
    src/app/RorUi.h
    src/view/Viewport3D.cpp
    src/view/Viewport3D_Tools.cpp
    src/view/Viewport3D.h
    src/view/DashboardRenderer.cpp
    src/view/DashboardRenderer.h
    src/view/GameTextures.cpp
    src/view/GameTextures.h
    resources/gametextures.qrc
    src/view/MeshAssetLoader.cpp
    src/view/MeshAssetLoader.h
    src/view/OgreBinaryMesh.cpp
    src/view/OgreBinaryMesh.h
    src/view/TextureLoader.cpp
    src/view/TextureLoader.h
    src/editor/NodePositionCommand.cpp
    src/editor/NodePositionCommand.h
    src/editor/NodePositionsCommand.cpp
    src/editor/NodePositionsCommand.h
    src/editor/SourceTextCommand.cpp
    src/editor/SourceTextCommand.h
    src/editor/NodeDeletion.cpp
    src/editor/NodeDeletion.h
    ${NBEDITOR_CORE_SOURCES}
)

if(TARGET assimp::assimp)
    set(NBEDITOR_ASSIMP_TARGET assimp::assimp)
elseif(TARGET assimp)
    set(NBEDITOR_ASSIMP_TARGET assimp)
else()
    message(FATAL_ERROR "Assimp package found but no known CMake target was exported")
endif()

target_link_libraries(nb-editor PRIVATE nbeditor_ror ZLIB::ZLIB Qt6::Core Qt6::Gui Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets Qt6::Concurrent ${NBEDITOR_ASSIMP_TARGET})
target_include_directories(nb-editor PRIVATE src)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(nb-editor PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TESTING)
    add_executable(nbeditor_zip_tests tests/zip_tests.cpp src/core/ZipArchive.cpp)
    target_link_libraries(nbeditor_zip_tests PRIVATE ZLIB::ZLIB)
    add_test(NAME zip_tests COMMAND nbeditor_zip_tests)

    add_executable(nbeditor_ror_tests tests/ror_tests.cpp)
    target_link_libraries(nbeditor_ror_tests PRIVATE nbeditor_ror)
    target_compile_definitions(nbeditor_ror_tests PRIVATE NBEDITOR_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME ror_tests COMMAND nbeditor_ror_tests)

    add_executable(nbeditor_parser_tests
        tests/parser_tests.cpp
        ${NBEDITOR_CORE_SOURCES}
    )
    target_link_libraries(nbeditor_parser_tests PRIVATE Qt6::Core)
    target_include_directories(nbeditor_parser_tests PRIVATE src)
    add_test(NAME parser_tests COMMAND nbeditor_parser_tests)

    add_executable(nbeditor_texture_tests
        tests/texture_loader_tests.cpp
        src/view/TextureLoader.cpp
        src/view/TextureLoader.h
    )
    target_link_libraries(nbeditor_texture_tests PRIVATE Qt6::Core Qt6::Gui)
    add_test(NAME texture_loader_tests COMMAND nbeditor_texture_tests)

    add_executable(nbeditor_editor_tests
        tests/editor_tests.cpp
        src/editor/NodePositionCommand.cpp
        src/editor/NodePositionCommand.h
        src/editor/NodePositionsCommand.cpp
        src/editor/NodePositionsCommand.h
        src/editor/SourceTextCommand.cpp
        src/editor/SourceTextCommand.h
        src/editor/NodeDeletion.cpp
        src/editor/NodeDeletion.h
        ${NBEDITOR_CORE_SOURCES}
    )
    target_link_libraries(nbeditor_editor_tests PRIVATE Qt6::Core Qt6::Widgets)
    target_include_directories(nbeditor_editor_tests PRIVATE src)
    add_test(NAME editor_tests COMMAND nbeditor_editor_tests)

    add_executable(nbeditor_mesh_import_tests
        tests/mesh_asset_loader_tests.cpp
        src/view/MeshAssetLoader.cpp
        src/view/MeshAssetLoader.h
        src/view/OgreBinaryMesh.cpp
        src/view/OgreBinaryMesh.h
    )
    target_link_libraries(nbeditor_mesh_import_tests PRIVATE Qt6::Core Qt6::Gui ${NBEDITOR_ASSIMP_TARGET})
    target_include_directories(nbeditor_mesh_import_tests PRIVATE src)
    target_compile_definitions(nbeditor_mesh_import_tests PRIVATE NBEDITOR_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME mesh_import_tests COMMAND nbeditor_mesh_import_tests)

    add_executable(nbeditor_ogre_binary_tests
        tests/ogre_binary_mesh_tests.cpp
        src/view/OgreBinaryMesh.cpp
        src/view/OgreBinaryMesh.h
    )
    target_include_directories(nbeditor_ogre_binary_tests PRIVATE src)
    add_test(NAME ogre_binary_mesh_tests COMMAND nbeditor_ogre_binary_tests)
endif()

install(TARGETS nb-editor RUNTIME DESTINATION bin)
