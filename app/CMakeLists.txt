# cadcat.exe: CADCAT's GUI. It links the kernel only through mitcad_ffi
# (the generated mitcad_bridge/lib.h), mitcad_geometry (the OCCT facade,
# for the viewer's shapes and meshing) and the OCCT viewer toolkits.
# Nothing from Mitcad's app/ - the kernel-swap contract (docs/kernel-contract.md) -
# with one exception: the drawing environment in mitcad/, which goes up with the kernel.

# NgShell.cpp has grown past the object file's section limit.
if(MSVC)
  set_source_files_properties(NgShell.cpp PROPERTIES COMPILE_OPTIONS "/bigobj")
endif()

add_subdirectory(mitcad)

qt_add_executable(cadcat WIN32
  main.cpp
  # Modeleta's Measure tool, shared with the new GUI (ui/)
  ../ui/Measure.hpp ../ui/Measure.cpp
  ../ui/Envelope.hpp ../ui/Envelope.cpp
  ../ui/Materials.hpp ../ui/Materials.cpp
  ../ui/Analysis.hpp ../ui/Analysis.cpp
  ../ui/mitcad/SurfaceQuality.hpp ../ui/mitcad/SurfaceQuality.cpp
  ../ui/MeasurePanel.hpp ../ui/MeasurePanel.cpp
  modeleta.rc
  NgShell.hpp NgShellRoles.hpp NgShell.cpp NgShellDebug.cpp
  NgDocument.hpp NgDocument.cpp
  NgWorkbench.hpp NgWorkbench.cpp
  NgViewer.hpp NgViewer.cpp
  NgTreeModel.hpp NgTreeModel.cpp
  NgIcons.hpp NgIcons.cpp
  NgCommands.hpp NgCommands.cpp
  NgIconLibrary.hpp NgIconLibrary.cpp
  NgRibbon.hpp NgRibbon.cpp
  NgCommandInfo.hpp NgCommandInfo.cpp
  NgCommandSearch.hpp NgCommandSearch.cpp
  NgCommandIndex.hpp NgCommandIndex.cpp
  NgWindowTests.hpp NgWindowTests.cpp
  NgSaveManagement.hpp NgSaveManagement.cpp
  NgAppearancePanel.hpp NgAppearancePanel.cpp
  NgMovePanel.hpp NgMovePanel.cpp NgShellMove.cpp NgShellInsert.cpp
  NgStepNames.hpp NgStepNames.cpp
  NgFilePoints.hpp NgFilePoints.cpp
  NgFileCurves.cpp
  NgImport.hpp NgImport.cpp NgTreeAnswers.hpp NgTreeAnswers.cpp
  NgDialogPlace.hpp
  NgLog.hpp NgLog.cpp
  NgSketchSurface.hpp NgSketcher.hpp NgSketcher.cpp NgSketcherMore.cpp NgSketcherPreview.cpp
  NgSketchShape.hpp NgSketchShape.cpp
  NgPad.hpp NgPad.cpp
  NgShellRevolve.cpp
  NgShellHole.cpp NgShellDress.cpp NgShellMeasurePlane.cpp
  NgThreadDatabase.hpp NgThreadDatabase.cpp NgThreadDefaults.cpp
  NgShellRevolveSurface.cpp
 
 
  NgShellDraft.cpp
  NgShellHollow.cpp
  NgShellLine.cpp
  NgShellPoint.cpp
  NgShellPlane.cpp
  NgShellSpline.cpp
  NgShellCorner.cpp
  NgShellConnect.cpp
  NgShellTranslate.cpp
  NgShellPattern.cpp
  NgShellMirror.cpp
  NgShellUserPattern.cpp
  NgShellCurvePattern.cpp
  NgShellThick.cpp
  NgShellClose.cpp
  NgShellThickness.cpp
  NgShellRemoveFace.cpp
  NgShellBoolean.cpp
  NgShellWorkObject.cpp
  NgShellAxis.cpp
  NgShellClash.cpp
  NgShellSection.cpp
  NgSectionHatch.cpp
    NgPartDrawings.cpp
  NgShellConstraint.cpp
  NgShellDof.cpp
  NgShellPolyline.cpp
  NgShellAxisSystem.cpp
  NgShellSurface.cpp
  NgShellSweep.cpp
  NgShellCircle.cpp
  NgShellHelix.cpp
  NgShellSpiral.cpp
  NgShellRib.cpp
  NgShellSplit.cpp
  NgShellTrim.cpp
  NgShellJoin.cpp
  NgShellFill.cpp
  NgShellBlend.cpp
  NgShellBoundary.cpp
  NgShellHeal.cpp
  NgShellCheck.cpp
  NgShellExtract.cpp
  NgShellExtrapolate.cpp
  NgShellLoft.cpp
  NgShellProject.cpp
  NgShellIntersect.cpp
  NgShellOffset.cpp
  NgShellExport.cpp
  NgShellDesk.cpp
  NgShellDrawing.cpp
  NgDrawing.hpp NgDrawing.cpp
  NgDrawingStage.hpp NgDrawingStage.cpp NgDrawingStageExtras.cpp
  NgSheetSurface.hpp NgSheetSurface.cpp NgViewSketch.hpp NgViewSketch.cpp
  NgPropertiesTabs.hpp NgPropertiesTabs.cpp
  NgPropertiesDialog.hpp NgPropertiesDialog.cpp
  NgPadDialog.hpp NgPadDialog.cpp NgExtrudePanel.hpp NgExtrudePanel.cpp NgHolePanel.hpp NgHolePanel.cpp NgDressPanel.hpp NgDressPanel.cpp
  NgOptionsDialog.hpp NgOptionsDialog.cpp
  NgDimensionStyles.hpp NgDimensionStyles.cpp
  NgAiPanel.hpp NgAiPanel.cpp
  NgChatPanel.hpp NgChatPanel.cpp
  NgShellChat.cpp
  NgBodyCopy.hpp NgBodyCopy.cpp
  NgGraphics.hpp NgGraphics.cpp
  NgMeasure.hpp NgMeasure.cpp
  NgInertia.hpp NgInertia.cpp
  NgTreeOverlay.hpp NgTreeOverlay.cpp)

# The program's texts in other languages: tr() in the sources, the translations in translations/ (built into
# the program as :/i18n/cadcat_<name>.qm). `cmake --build . --target update_translations` collects new texts.
qt_add_translations(cadcat
  TS_FILES "${CMAKE_CURRENT_SOURCE_DIR}/../translations/cadcat_cs.ts"
          "${CMAKE_CURRENT_SOURCE_DIR}/../translations/cadcat_en.ts"
  RESOURCE_PREFIX "/i18n"
)

# Paths and arguments as UTF-8 on Windows too (cmake/Utf8CodePage.cmake).
mitcad_utf8_code_page(cadcat)

# Modeleta (2026-12-13): the program file is modeleta.exe (the target keeps its name). The logo, for the windows'
# icon, is built in as :/brand/modeleta-<N>.png.
set_target_properties(cadcat PROPERTIES OUTPUT_NAME modeleta)
# The icons taken over from other open projects (resources/icons/<source>/, with their licences), for the icon picker.
file(GLOB modeleta_mitcad_icons CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../resources/icons/mitcad/*.svg")
qt_add_resources(cadcat "mitcad_icons"
  PREFIX "/icons/mitcad"
  BASE "${CMAKE_CURRENT_SOURCE_DIR}/../resources/icons/mitcad"
  FILES ${modeleta_mitcad_icons})
file(GLOB modeleta_solidcraft_icons CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../resources/icons/solidcraft/*.svg")
qt_add_resources(cadcat "solidcraft_icons"
  PREFIX "/icons/solidcraft"
  BASE "${CMAKE_CURRENT_SOURCE_DIR}/../resources/icons/solidcraft"
  FILES ${modeleta_solidcraft_icons})
qt_add_resources(cadcat "brand"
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

target_include_directories(cadcat PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../ui")
# The texts of what comes from ui/ (context "ui"): ui/translations/ui_cs.ts, built in as :/i18n/ui_cs.qm.
qt_add_lrelease(cadcat TS_FILES "${CMAKE_CURRENT_SOURCE_DIR}/../ui/translations/ui_cs.ts" QM_FILES_OUTPUT_VARIABLE cadcat_ui_qm)
qt_add_resources(cadcat "ui_texts" PREFIX "/i18n" BASE "${CMAKE_CURRENT_BINARY_DIR}" FILES ${cadcat_ui_qm})

target_link_libraries(cadcat PRIVATE
  cadcat_drawings
  dbghelp
  Qt6::Widgets Qt6::Network Qt6::PrintSupport Qt6::Svg
  mitcad_ffi mitcad_geometry mitcad_geometry_io
  # The 3D view: V3d_View and the AIS interactive objects over the mesh
  # the kernel returns (docs/kernel-contract.md, the viewer exception).
  TKService TKV3d TKOpenGl TKMesh
  mitcad_warnings)

# The navigation chords as they were meant to be read: a pure function
# of the held buttons, tested without a window, a GPU or a kernel
# (NgChords.hpp, the state machine of P2).
add_executable(cadcat-chords-tests NgChordsTests.cpp)
target_include_directories(cadcat-chords-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-chords-tests PRIVATE Qt6::Core mitcad_warnings)
add_test(NAME viewer.chords COMMAND cadcat-chords-tests)

# Short display forms of persistent names (NgNames.hpp), display only.
add_executable(cadcat-names-tests NgNamesTests.cpp)
target_include_directories(cadcat-names-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-names-tests PRIVATE Qt6::Core mitcad_warnings)
add_test(NAME names.short COMMAND cadcat-names-tests)

# The specification tree's rules as a pure function of the kernel's answers
# (NgTreeModel.hpp): tested with literal JSON, no window and no kernel. Each
# rule of docs/STROM.md that becomes code gets its expected tree in the test
# first (ctest `tree.model`).
add_executable(cadcat-tree-tests NgTreeModelTests.cpp NgTreeModel.cpp)
target_include_directories(cadcat-tree-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-tree-tests PRIVATE Qt6::Core mitcad_warnings)
add_test(NAME tree.model COMMAND cadcat-tree-tests)

# The thread database of the Hole Definition (NgThreadDatabase.hpp): ctest `threads.csv`.
add_executable(cadcat-threads-tests NgThreadDatabaseTests.cpp NgThreadDatabase.cpp NgThreadDefaults.cpp)
target_include_directories(cadcat-threads-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-threads-tests PRIVATE Qt6::Core mitcad_warnings)
add_test(NAME threads.csv COMMAND cadcat-threads-tests)

# Which connector lines the tree draws (NgTreeLines.hpp): pure, tested without a window
# (ctest `tree.lines`).
add_executable(cadcat-treelines-tests NgTreeLinesTests.cpp)
target_include_directories(cadcat-treelines-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-treelines-tests PRIVATE Qt6::Core mitcad_warnings)
add_test(NAME tree.lines COMMAND cadcat-treelines-tests)

# Selecting rows of the tree with the mouse (NgTreeOverlay.cpp): ctest `tree.selection`.
add_executable(cadcat-treeselection-tests NgTreeSelectionTests.cpp NgTreeOverlay.cpp NgIcons.cpp)
target_include_directories(cadcat-treeselection-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-treeselection-tests PRIVATE Qt6::Widgets mitcad_warnings)
add_test(NAME tree.selection COMMAND cadcat-treeselection-tests)

# The icons drawn in code, laid out in one PNG (NgIconsSheet.cpp): `cadcat-icons-sheet out.png`.
add_executable(cadcat-icons-sheet NgIconsSheet.cpp NgIcons.cpp)
target_include_directories(cadcat-icons-sheet PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-icons-sheet PRIVATE Qt6::Gui mitcad_warnings)

# Save Management's rules without a window (NgSaveManagement.hpp): ctest `save.rules`.
add_executable(cadcat-save-tests NgSaveManagementTests.cpp NgSaveManagement.cpp)
target_include_directories(cadcat-save-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-save-tests PRIVATE Qt6::Widgets mitcad_warnings)
add_test(NAME save.rules COMMAND cadcat-save-tests)

# The names a STEP file gives its solids, read as text (NgStepNames.hpp): ctest `step.names`.
add_executable(cadcat-stepnames-tests NgStepNamesTests.cpp NgStepNames.cpp)
target_include_directories(cadcat-stepnames-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-stepnames-tests PRIVATE Qt6::Core mitcad_warnings)
add_test(NAME step.names COMMAND cadcat-stepnames-tests)

# The free points of IGES and STEP files, read as text (NgFilePoints.hpp): ctest `file.points`.
add_executable(cadcat-filepoints-tests NgFilePointsTests.cpp NgFilePoints.cpp NgFileCurves.cpp)
target_include_directories(cadcat-filepoints-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-filepoints-tests PRIVATE Qt6::Core mitcad_warnings)
add_test(NAME file.points COMMAND cadcat-filepoints-tests)

# The running log and the stack a crash leaves, without a window (NgLog.hpp): ctest `log.file`.
add_executable(cadcat-log-tests NgLogTests.cpp NgLog.cpp)
target_include_directories(cadcat-log-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-log-tests PRIVATE Qt6::Widgets mitcad_warnings $<$<PLATFORM_ID:Windows>:dbghelp>)
add_test(NAME log.file COMMAND cadcat-log-tests)

# A probe for the kernel's answers (NgProbe.cpp): `cadcat-probe script.txt`.
add_executable(cadcat-probe NgProbe.cpp NgDocument.cpp NgStepNames.cpp NgPartDrawings.cpp)
target_include_directories(cadcat-probe PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-probe PRIVATE Qt6::Core mitcad_ffi mitcad_geometry mitcad_geometry_io mitcad_warnings)

# The tools for an AI assistant without a window (NgMcp.cpp): `modeleta-mcp --workspace <folder>`.
# Options > AI on its own, for looking at it (not installed).
add_executable(cadcat-ai-shot NgAiShot.cpp NgAiPanel.hpp NgAiPanel.cpp)
set_target_properties(cadcat-ai-shot PROPERTIES AUTOMOC ON)
target_link_libraries(cadcat-ai-shot PRIVATE Qt6::Widgets Qt6::Network mitcad_warnings $<$<PLATFORM_ID:Windows>:advapi32>)

add_executable(modeleta-mcp NgMcp.cpp)
target_link_libraries(modeleta-mcp PRIVATE Qt6::Core mitcad_ffi mitcad_geometry mitcad_geometry_io mitcad_warnings)

# What a Pad Definition says and how the kernel is asked for it (NgPad.hpp): ctest `pad.extent`.
add_executable(cadcat-pad-tests NgPadTests.cpp NgPad.cpp)
target_include_directories(cadcat-pad-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-pad-tests PRIVATE Qt6::Core mitcad_warnings)
add_test(NAME pad.extent COMMAND cadcat-pad-tests)

# The Pad Definition dialog as a picture (NgPadDialogShot.cpp): `cadcat-pad-shot out.png [less]`.
add_executable(cadcat-pad-shot NgPadDialogShot.cpp NgPadDialog.cpp NgPad.cpp)
target_include_directories(cadcat-pad-shot PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-pad-shot PRIVATE Qt6::Widgets mitcad_warnings)

# The rows of the Properties tabs from the kernel's answers (NgPropertiesTabs.hpp): ctest `properties.tabs`.
add_executable(cadcat-properties-tests NgPropertiesTabsTests.cpp NgPropertiesTabs.cpp)
target_include_directories(cadcat-properties-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-properties-tests PRIVATE Qt6::Core mitcad_warnings)
add_test(NAME properties.tabs COMMAND cadcat-properties-tests)

# Which sketch elements are blue (shape defined, place free), on real kernel sketches without a window
# (NgSketchShape.hpp): ctest `sketch.states`.
add_executable(cadcat-sketchshape-tests NgSketchShapeTests.cpp NgSketchShape.cpp NgDocument.cpp NgStepNames.cpp)
target_include_directories(cadcat-sketchshape-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-sketchshape-tests PRIVATE Qt6::Core mitcad_ffi mitcad_geometry mitcad_geometry_io mitcad_warnings)
add_test(NAME sketch.states COMMAND cadcat-sketchshape-tests)

# Copy and paste of a body on real kernel parts, without a window (NgBodyCopy.hpp): ctest `body.copy`.
add_executable(cadcat-bodycopy-tests NgBodyCopyTests.cpp NgBodyCopy.cpp NgPad.cpp NgDocument.cpp NgStepNames.cpp)
target_include_directories(cadcat-bodycopy-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-bodycopy-tests PRIVATE Qt6::Core mitcad_ffi mitcad_geometry mitcad_geometry_io mitcad_warnings)
add_test(NAME body.copy COMMAND cadcat-bodycopy-tests)

# Drawings on real kernel parts, without a window (NgDrawing.hpp, docs/VYKRESY.md): ctest `drawing.basic`.
add_executable(cadcat-drawing-tests NgDrawingTests.cpp NgDrawing.cpp NgDocument.cpp NgStepNames.cpp)
target_include_directories(cadcat-drawing-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-drawing-tests PRIVATE Qt6::Core Qt6::Gui mitcad_ffi mitcad_geometry mitcad_geometry_io mitcad_warnings)
add_test(NAME drawing.basic COMMAND cadcat-drawing-tests)

# Designs of other CAD systems built again with their history (NgDocument::import_cad, File > Import): ctest `import.cad`.
add_executable(cadcat-importcad-tests NgImportCadTests.cpp NgDocument.cpp NgStepNames.cpp)
target_include_directories(cadcat-importcad-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(cadcat-importcad-tests PRIVATE MODELETA_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(cadcat-importcad-tests PRIVATE Qt6::Core mitcad_ffi mitcad_geometry mitcad_geometry_io mitcad_warnings)
add_test(NAME import.cad COMMAND cadcat-importcad-tests)

# The smallest box and cylinder around a turned part (ui/Envelope.hpp): ctest `envelope.best`.
add_executable(cadcat-envelope-tests NgEnvelopeTests.cpp ../ui/Envelope.hpp ../ui/Envelope.cpp ../ui/Measure.hpp ../ui/Measure.cpp)
target_include_directories(cadcat-envelope-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../ui")
target_link_libraries(cadcat-envelope-tests PRIVATE Qt6::Core mitcad_geometry mitcad_warnings)
add_test(NAME envelope.best COMMAND cadcat-envelope-tests)

# The graphic properties without a window (NgGraphics.hpp): ctest `graphics.model`.
add_executable(cadcat-graphics-tests NgGraphicsTests.cpp NgGraphics.cpp)
target_include_directories(cadcat-graphics-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-graphics-tests PRIVATE Qt6::Gui mitcad_warnings)
add_test(NAME graphics.model COMMAND cadcat-graphics-tests)

# The drawing environment over a CADCAT part by real mouse events (NgDrawingStage.hpp): ctest `drawing.stage`.
add_executable(cadcat-drawing-stage-tests NgDrawingStageTests.cpp NgDrawingStage.cpp NgDrawingStageExtras.cpp NgDrawing.cpp NgDocument.cpp NgStepNames.cpp NgThreadDatabase.cpp NgThreadDefaults.cpp   # the drawings' Thread Mark reads the thread tables
                )
target_include_directories(cadcat-drawing-stage-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat-drawing-stage-tests PRIVATE cadcat_drawings mitcad_ffi mitcad_geometry mitcad_geometry_io mitcad_warnings)
add_test(NAME drawing.stage COMMAND cadcat-drawing-stage-tests)
set_tests_properties(drawing.stage PROPERTIES ENVIRONMENT "QT_PLUGIN_PATH=${Qt6_DIR}/../../../plugins")

# The commands of the main window against NgCommandInfo.cpp: the table is sound, no entry is stale, and a command without a
# description stands in docs/prikazy-bez-popisu.txt (a list that can only shrink). The window is made with a demo part and
# the Drawing and Sketcher bars. It runs on the offscreen platform (build/dev/platforms/qoffscreen.dll, which deploy-cadcat.ps1
# copies): no window shows, so a run does not disturb the person at the computer.
add_test(NAME commands.info COMMAND cadcat --demo --check-commands "${CMAKE_SOURCE_DIR}/docs/prikazy-bez-popisu.txt")
set_tests_properties(commands.info PROPERTIES ENVIRONMENT "CADCAT_LANG=en;QT_QPA_PLATFORM=offscreen")
# docs/PRIKAZY.md is what the program says now (made with: CADCAT_LANG=cs modeleta --demo --write-commands-doc docs/PRIKAZY.md).
add_test(NAME commands.doc COMMAND cadcat --demo --check-commands-doc "${CMAKE_SOURCE_DIR}/docs/PRIKAZY.md")
set_tests_properties(commands.doc PROPERTIES ENVIRONMENT "CADCAT_LANG=cs;QT_QPA_PLATFORM=offscreen")
# The main window by itself: the search (Ctrl+K), the assistant's two tools, the tooltips and the move of old looks. The run keeps
# a settings store of its own (ModeletaTest, a temporary folder), so the person's settings are not touched.
add_test(NAME ui.window COMMAND cadcat --demo --window-tests)
set_tests_properties(ui.window PROPERTIES ENVIRONMENT "CADCAT_LANG=en;QT_QPA_PLATFORM=offscreen")
