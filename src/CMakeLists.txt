add_subdirectory(analysis/dsp)
add_library(CceReviewCore STATIC
    document/ChartDelta.cpp
    document/DocumentModel.cpp
    document/ProjectStorage.cpp
    identity/LocalIdentityStore.cpp
    review/ReviewCore.cpp
    review/CommentModel.cpp
)
target_include_directories(CceReviewCore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(CceReviewCore PUBLIC Qt6::Core)
if(MSVC)
    target_compile_options(CceReviewCore PRIVATE /utf-8)
endif()
set(SOURCES
    app/Application.cpp
    app/SessionPathUtils.cpp
    app/PlaybackBenchmarkRunner.cpp
    app/MainWindow.cpp
    app/MainWindowLayout.cpp
    app/MainWindowClassicSidebar.cpp
    app/MainWindowDialogs.cpp
    app/MainWindowSkinAudio.cpp
    review/ReviewWorkspace.cpp
    review/ReviewResources.cpp
    review/ReviewWorkspaceUi.cpp
    review/ReviewWorkspaceToolbar.cpp
    review/ReviewWorkspaceClassic.cpp
    review/ReviewWorkspaceRender.cpp
    ui/review/IdentityDialog.cpp
    ui/review/NoteInspector.cpp
    document/ExportPipeline.cpp
    model/Note.cpp
    model/BpmEntry.cpp
    model/MetaData.cpp
    model/Chart.cpp
    model/Skin.cpp
    model/ChartStatistics.cpp
    utils/MathUtils.cpp
    utils/FileUtils.cpp
    utils/ImageConverter.cpp
    utils/Settings.cpp
    utils/NativeWindowTheme.cpp
    utils/Logger.cpp
    utils/Translator.cpp
    utils/PerformanceTimer.cpp
    utils/PlaybackStutterProbe.cpp
    utils/DiagnosticCollector.cpp
    utils/CalcHash.cpp
    file/ChartIO.cpp
    file/SkinIO.cpp
    file/ProjectIO.cpp
    file/PluginLoader.cpp
    file/ChartFileSystem.cpp
    analysis/catch/CatchAnalysis.cpp
    analysis/catch/CatchAnalysisService.cpp
    analysis/catch/RainPath.cpp
    analysis/catch/MalodyMotion.cpp
    analysis/catch/OrderedContacts.cpp
    ui/CustomWidgets/ChartCanvas/ChartToleranceOverlay.cpp
    ui/CustomWidgets/ChartCanvas/CatchOverlayGeometry.cpp
    ui/CustomWidgets/ChartCanvas/PeApGeometry.cpp
    ui/dialogs/CatchAnalysisDialog.cpp
    analysis/TransientAnalysis.cpp
    analysis/TransientNoteDraft.cpp
    analysis/TimingMeasurement.cpp
    analysis/TimingInterpolation.cpp
    analysis/AutoTimingDiagnostics.cpp
    analysis/AnalysisConfig.cpp
    analysis/AnalysisSession.cpp
    analysis/AnalysisTracks.cpp
    analysis/SpectrumRaster.cpp
    analysis/MusicalTimeTransform.cpp
    audio/SpectrumService.cpp
    audio/SpectrumTileCache.cpp
    ui/analysis/AnalysisCanvas.cpp
    ui/analysis/AnalysisEditor.cpp
    ui/analysis/AnalysisConfigPanel.cpp
    ui/analysis/AnalysisTrackScene.cpp
    ui/analysis/SpectrumViewport.cpp
    ui/analysis/AnalysisWorkbench.cpp
    ui/analysis/AudioOverview.cpp
    ui/analysis/TimingProposal.cpp
    ui/analysis/TransientPanel.cpp
    ui/analysis/NoteGenerationPanel.cpp
    ui/analysis/TimingToolsPanel.cpp
    ui/analysis/TimingInterpolationPanel.cpp
    ui/analysis/TimingEditorCanvas.h
    ui/analysis/TimingPreviewJobs.cpp
    ui/analysis/TimingInterpolationPreview.cpp
    ui/bpm/BpmCurveCanvas.cpp
    ui/bpm/BpmAdvancedEditor.cpp
    audio/AudioPlayer.cpp
    audio/NoteSoundPlayer.cpp
    audio/BpmDetector.cpp
    audio/AutoTiming2Bridge.cpp
    audio/AudioConverter.cpp
    merge/ChartMerger.cpp
    merge/MergeAudio.cpp
    merge/MergeExport.cpp
    ui/dialogs/ChartMergeDialog.cpp
    controller/CommandRouter.cpp
    controller/ChartController.cpp
    controller/SelectionController.cpp
    controller/DisplayFrameScheduler.cpp
    controller/PlaybackController.cpp
    render/NoteRenderer.cpp
    render/RainRewardGenerator.cpp
    render/BeatDivisionColor.cpp
    render/GridRenderer.cpp
    render/BackgroundRenderer.cpp
    render/HyperfruitDetector.cpp
    plugin/ExternalProcessPlugin.cpp
    plugin/PluginManager.cpp
    ui/CustomWidgets/RightPanel.cpp
    ui/CustomWidgets/RealtimePreviewWidget.cpp
    ui/LongRangeSelector.cpp
    ui/PlaybackSpeedPanel.cpp
    ui/DockLayoutPolicy.cpp
    ui/PaneContainer.cpp
    ui/WorkbenchLayout.cpp
    ui/ChartStatsPanel.cpp
    ui/PluginActionPanel.cpp
    ui/NoteEditPanel.cpp
    ui/BpmMeasureUtils.cpp
    ui/BPMTimePanel.cpp
    ui/MetaEditPanel.cpp
    ui/SpeedPopup.cpp
    ui/LeftPanel.cpp
    ui/TimelineWidget.cpp
    ui/DensityCurve.cpp
    ui/NoteItem.cpp
    ui/CustomWidgets/ChartCanvas/ChartCanvas.cpp
    ui/CustomWidgets/ChartCanvas/ChartSpectrumOverlay.cpp
    ui/CustomWidgets/ChartCanvas/ChartCanvasPlayback.cpp
    ui/CustomWidgets/ChartCanvas/ChartCanvasPaste.cpp
    ui/CustomWidgets/ChartCanvas/ChartCanvasRender.cpp
    ui/CustomWidgets/ChartCanvas/ChartCanvasInteraction.cpp
    ui/CustomWidgets/ChartCanvas/ChartCanvasMouse.cpp
    ui/CustomWidgets/ChartCanvas/ChartCanvasNoteChain.cpp
    ui/dialogs/LogSettingsDialog.cpp
    ui/dialogs/PluginManagerDialog.cpp
    ui/dialogs/BpmMeasureDialog.cpp
    ui/dialogs/DetailedStatsDialog.cpp
    ui/dialogs/SettingsTransferDialog.cpp
    editor/NoteChain/NoteChainEditor.cpp
    editor/NoteChain/NoteChainState.cpp
    editor/NoteChain/NoteChainPersistence.cpp
)

# Explicit UTF-8 for bridge error messages and Analysis Editor labels.
# AutoTimingBridgeTests applies the same encoding to its shared bridge sources
# at target level in the root CMakeLists.txt.
if(MSVC)
    set_source_files_properties(
        audio/BpmDetector.cpp
        audio/AutoTiming2Bridge.cpp
        ui/analysis/AnalysisCanvas.cpp
        ui/analysis/AnalysisEditor.cpp
        ui/analysis/TransientPanel.cpp
        ui/analysis/TimingToolsPanel.cpp
        ui/analysis/TimingInterpolationPanel.cpp
        PROPERTIES COMPILE_OPTIONS "/utf-8"
    )
endif()

add_library(CatchChartEditorRuntime STATIC ${SOURCES})
execute_process(COMMAND git rev-parse HEAD WORKING_DIRECTORY "${AUTOTIMINGCORE_SOURCE_DIR}"
    OUTPUT_VARIABLE CCE_CORE_REVISION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process(COMMAND git diff HEAD -- . ":(exclude)tests" ":(exclude)docs" WORKING_DIRECTORY "${AUTOTIMINGCORE_SOURCE_DIR}"
    OUTPUT_VARIABLE CCE_CORE_DIFF ERROR_QUIET)
if(NOT CCE_CORE_REVISION)
    set(CCE_CORE_REVISION "unverified-build")
endif()
file(GLOB_RECURSE CCE_CORE_INPUTS CONFIGURE_DEPENDS
    "${AUTOTIMINGCORE_SOURCE_DIR}/src/*.cpp" "${AUTOTIMINGCORE_SOURCE_DIR}/src/*.h"
    "${AUTOTIMINGCORE_SOURCE_DIR}/include/*.h")
list(APPEND CCE_CORE_INPUTS "${AUTOTIMINGCORE_SOURCE_DIR}/CMakeLists.txt")
set(CCE_CORE_CONTENT "")
foreach(CCE_CORE_INPUT IN LISTS CCE_CORE_INPUTS)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CCE_CORE_INPUT}")
    file(SHA256 "${CCE_CORE_INPUT}" CCE_CORE_INPUT_HASH)
    file(RELATIVE_PATH CCE_CORE_INPUT_NAME "${AUTOTIMINGCORE_SOURCE_DIR}" "${CCE_CORE_INPUT}")
    string(APPEND CCE_CORE_CONTENT "${CCE_CORE_INPUT_NAME}:${CCE_CORE_INPUT_HASH}\n")
endforeach()
execute_process(COMMAND git ls-files --others --exclude-standard -- src include CMakeLists.txt
    WORKING_DIRECTORY "${AUTOTIMINGCORE_SOURCE_DIR}" OUTPUT_VARIABLE CCE_CORE_UNTRACKED ERROR_QUIET)
if(CCE_CORE_DIFF OR CCE_CORE_UNTRACKED)
    string(SHA256 CCE_CORE_DIFF_HASH "${CCE_CORE_DIFF}\n${CCE_CORE_CONTENT}")
    string(SUBSTRING "${CCE_CORE_DIFF_HASH}" 0 12 CCE_CORE_DIFF_HASH)
    string(APPEND CCE_CORE_REVISION "+modified-${CCE_CORE_DIFF_HASH}")
endif()
target_compile_definitions(CatchChartEditorRuntime PRIVATE CCE_AUTOTIMING_CORE_VERSION="${CCE_CORE_REVISION}")
execute_process(COMMAND git rev-parse HEAD WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    OUTPUT_VARIABLE CCE_HOST_REVISION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process(COMMAND git status --porcelain --untracked-files=normal WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    OUTPUT_VARIABLE CCE_HOST_STATUS ERROR_QUIET)
if(NOT CCE_HOST_REVISION)
    set(CCE_HOST_REVISION "unverified-build")
elseif(CCE_HOST_STATUS)
    string(APPEND CCE_HOST_REVISION "+working-tree")
endif()
target_compile_definitions(CatchChartEditorRuntime PRIVATE CCE_HOST_SOURCE_VERSION="${CCE_HOST_REVISION}")
if(MSVC)
    target_compile_options(CatchChartEditorRuntime PRIVATE /utf-8)
endif()
qt_add_executable(CatchChartEditor MANUAL_FINALIZATION main.cpp)
target_link_libraries(CatchChartEditor PRIVATE CatchChartEditorRuntime)

target_link_libraries(CatchChartEditorRuntime
    PUBLIC
    CatchSpectrumDsp
    CceReviewCore
    Qt6::Core
    Qt6::Widgets
    Qt6::Multimedia
    Qt6::Concurrent
    ads::qtadvanceddocking-qt6
    Vorbis::vorbis
    AutoTimingCore::core
    AutoTimingCore::legacy
)

if(WIN32)
    target_sources(CatchChartEditorRuntime PRIVATE audio/WindowsAudioOutput.cpp)
    target_link_libraries(CatchChartEditorRuntime PUBLIC dwmapi ole32 uuid avrt)
endif()

if(COMMAND qt_finalize_executable)
    qt_finalize_executable(CatchChartEditor)
endif()

target_include_directories(CatchChartEditorRuntime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# Translation files.
set(TRANSLATION_TS_FILES
    ${CMAKE_SOURCE_DIR}/resources/translations/catch_editor_en_US.ts
    ${CMAKE_SOURCE_DIR}/resources/translations/catch_editor_zh_CN.ts
    ${CMAKE_SOURCE_DIR}/resources/translations/catch_editor_ja_JP.ts
)

qt6_add_translations(CatchChartEditor
    RESOURCE_PREFIX /translations
    TS_FILES ${TRANSLATION_TS_FILES}
    SOURCES main.cpp ${SOURCES}
)

# ---- Auto-update translation source files ----
# Run: cmake --build . --target CatchChartEditor_lupdate
# This scans source code for tr() calls and updates .ts files.
# qt6_add_translations already creates CatchChartEditor_lupdate. Registering it
# a second time makes CMake configuration fail (including with Qt 6.4).


# ---- windeployqt ----
set(_default_enable_windeployqt ON)
if(DEFINED ENV{CI} AND "$ENV{CI}" STREQUAL "true")
    set(_default_enable_windeployqt OFF)
endif()
option(CATCHEDITOR_ENABLE_WINDEPLOYQT "Deploy Qt runtime with windeployqt after build (Windows only)." ${_default_enable_windeployqt})

if(WIN32 AND CATCHEDITOR_ENABLE_WINDEPLOYQT)
    get_target_property(QT_QMAKE_EXECUTABLE Qt6::qmake IMPORTED_LOCATION)
    if(QT_QMAKE_EXECUTABLE)
        get_filename_component(QT_BIN_DIR "${QT_QMAKE_EXECUTABLE}" DIRECTORY)
        set(WINDEPLOYQT_EXECUTABLE "${QT_BIN_DIR}/windeployqt.exe")
        if(EXISTS "${WINDEPLOYQT_EXECUTABLE}")
            set(_deploy_args --no-translations)
            if(MSVC)
                list(APPEND _deploy_args --no-compiler-runtime)
            endif()
            add_custom_command(TARGET CatchChartEditor POST_BUILD
                COMMAND "${WINDEPLOYQT_EXECUTABLE}" ${_deploy_args}
                    "$<TARGET_FILE:CatchChartEditor>"
                COMMENT "Deploying Qt runtime dependencies with windeployqt"
            )
            if(MSVC)
                set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
                include(InstallRequiredSystemLibraries)
                if(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
                    add_custom_command(TARGET CatchChartEditor POST_BUILD
                        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                            ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} "$<TARGET_FILE_DIR:CatchChartEditor>"
                        COMMENT "Deploying the Visual C++ runtime beside the editor"
                        VERBATIM
                    )
                endif()
            endif()
        endif()
    endif()
endif()

# ---- Copy resources after build ----
add_custom_command(TARGET CatchChartEditor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/resources/default_skin
        $<TARGET_FILE_DIR:CatchChartEditor>/skins/default
    COMMAND ${CMAKE_COMMAND} -E make_directory
        $<TARGET_FILE_DIR:CatchChartEditor>/licenses/QtAdvancedDockingSystem
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_SOURCE_DIR}/third_party/QtAdvancedDockingSystem/LICENSE
        ${CMAKE_SOURCE_DIR}/third_party/QtAdvancedDockingSystem/gnu-lgpl-v2.1.md
        $<TARGET_FILE_DIR:CatchChartEditor>/licenses/QtAdvancedDockingSystem
    COMMAND ${CMAKE_COMMAND} -E make_directory
        $<TARGET_FILE_DIR:CatchChartEditor>/licenses/libogg
        $<TARGET_FILE_DIR:CatchChartEditor>/licenses/libvorbis
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_SOURCE_DIR}/third_party/libogg/COPYING
        $<TARGET_FILE_DIR:CatchChartEditor>/licenses/libogg
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_SOURCE_DIR}/third_party/libvorbis/COPYING
        $<TARGET_FILE_DIR:CatchChartEditor>/licenses/libvorbis
    COMMAND ${CMAKE_COMMAND} -E make_directory
        $<TARGET_FILE_DIR:CatchChartEditor>/notices/AutoTimingCore
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${AUTOTIMINGCORE_SOURCE_DIR}/ATTRIBUTION.md
        $<TARGET_FILE_DIR:CatchChartEditor>/notices/AutoTimingCore
)

if(EXISTS "${CMAKE_SOURCE_DIR}/resources/note_sounds")
    add_custom_command(TARGET CatchChartEditor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/resources/note_sounds
            $<TARGET_FILE_DIR:CatchChartEditor>/resources/note_sounds
    )
endif()

if(EXISTS "${CMAKE_SOURCE_DIR}/plugins")
    add_custom_command(TARGET CatchChartEditor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/plugins
            $<TARGET_FILE_DIR:CatchChartEditor>/plugins
    )
endif()

if(EXISTS "${CMAKE_SOURCE_DIR}/docs")
    add_custom_command(TARGET CatchChartEditor POST_BUILD
        # Prune the destination first: copy_directory does not delete files that
        # no longer exist in the source tree, which used to leak removed docs
        # (e.g. NOTE_CHAIN_ASSIST_*.md, PLUGIN_BUG_TRACKER.md) into packaged builds.
        COMMAND ${CMAKE_COMMAND} -E remove_directory
            $<TARGET_FILE_DIR:CatchChartEditor>/docs
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/docs
            $<TARGET_FILE_DIR:CatchChartEditor>/docs
    )
endif()
