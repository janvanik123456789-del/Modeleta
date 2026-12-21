# modeleta-ui.exe: Modeleta's new GUI, built step by step beside the inherited one (docs/PROHLIZEC.md).
# It takes from app/ only what is no GUI: the kernel's document (NgDocument), STEP names and the running log.

set(modeleta_ui_shared
  ../app/NgDocument.hpp ../app/NgDocument.cpp
  ../app/NgStepNames.hpp ../app/NgStepNames.cpp
  # CADCAT's specification tree: its rules, and the kernel's answers gathered without a window
  ../app/NgTreeModel.hpp ../app/NgTreeModel.cpp
  ../app/NgTreeAnswers.hpp ../app/NgTreeAnswers.cpp
  # a neutral file read as CADCAT reads it (surfaces and wireframe into a Geometrical Set)
  ../app/NgImport.hpp ../app/NgImport.cpp
  ../app/NgFilePoints.hpp ../app/NgFilePoints.cpp ../app/NgFileCurves.cpp)

qt_add_executable(modeleta_ui WIN32
  main.cpp
  ../app/modeleta.rc
  ../app/NgLog.hpp ../app/NgLog.cpp
  MainWindow.hpp MainWindow.cpp
  View3d.hpp View3d.cpp
  ModelTree.hpp ModelTree.cpp
  Layout.hpp Layout.cpp
  Commands.hpp Commands.cpp
  Measure.hpp Measure.cpp
  Envelope.hpp Envelope.cpp
  Materials.hpp Materials.cpp
  Analysis.hpp Analysis.cpp
  mitcad/SurfaceQuality.hpp mitcad/SurfaceQuality.cpp
  Section.hpp Section.cpp
  SectionPanel.hpp SectionPanel.cpp
  MeasurePanel.hpp MeasurePanel.cpp
  SettingsDialog.hpp SettingsDialog.cpp
  # the tree's classic look: CADCAT's tree over the view, and the icons it draws
  ../app/NgTreeOverlay.hpp ../app/NgTreeOverlay.cpp
  ../app/NgIcons.hpp ../app/NgIcons.cpp
  ${modeleta_ui_shared})
set_target_properties(modeleta_ui PROPERTIES OUTPUT_NAME modeleta-ui)
# 2026-12-14: the main program (modeleta.exe) took over what was built here (the Measure panel and analyses), so this
# experimental viewer is no longer built with everything: started by mistake it read STEP files its old way.
set_target_properties(modeleta_ui PROPERTIES EXCLUDE_FROM_ALL TRUE)
mitcad_utf8_code_page(modeleta_ui)
target_include_directories(modeleta_ui PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../app")
target_link_libraries(modeleta_ui PRIVATE
  dbghelp
  Qt6::Widgets
  mitcad_ffi mitcad_geometry mitcad_geometry_io
  TKService TKV3d TKOpenGl TKMesh
  mitcad_warnings)

qt_add_resources(modeleta_ui "ui_brand"
  PREFIX "/brand"
  BASE "${CMAKE_CURRENT_SOURCE_DIR}/../resources/brand/png"
  FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/../resources/brand/png/modeleta-16.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/../resources/brand/png/modeleta-24.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/../resources/brand/png/modeleta-32.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/../resources/brand/png/modeleta-48.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/../resources/brand/png/modeleta-64.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/../resources/brand/png/modeleta-128.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/../resources/brand/png/modeleta-256.png")

# Czech texts (the source is English): translations/ui_cs.ts, built in as :/i18n/ui_cs.qm.
qt_add_translations(modeleta_ui
  TS_FILES "${CMAKE_CURRENT_SOURCE_DIR}/translations/ui_cs.ts"
  RESOURCE_PREFIX "/i18n"
  LUPDATE_OPTIONS -no-obsolete)

# The tree a file shows, built from real kernel documents without a window: ctest `ui.tree`.
add_executable(modeleta-ui-tests tests/UiTests.cpp ModelTree.cpp Layout.cpp Commands.cpp Measure.cpp Analysis.cpp mitcad/SurfaceQuality.cpp Section.cpp ../app/NgTreeOverlay.cpp ../app/NgIcons.cpp ${modeleta_ui_shared})
target_include_directories(modeleta-ui-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../app")
target_link_libraries(modeleta-ui-tests PRIVATE Qt6::Widgets mitcad_ffi mitcad_geometry mitcad_geometry_io mitcad_warnings)
mitcad_utf8_code_page(modeleta-ui-tests)
add_test(NAME ui.tree COMMAND modeleta-ui-tests)
