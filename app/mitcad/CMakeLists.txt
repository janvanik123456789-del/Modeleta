# The drawing environment taken from Mitcad 0.74.0 (MIT, see LICENSE): drawings/ as it is, with the small part of its
# framework/ and view/ it needs, and CADCAT's stand-ins for the rest (OcctViewer.hpp, browser/, framework/Stubs.cpp).
qt_add_library(cadcat_drawings STATIC
  drawings/DrawingBookDialog.cpp
  drawings/DrawingPreferences.cpp
  drawings/DrawingSheetView.cpp
  drawings/DrawingTemplates.cpp
  drawings/DrawingTools.cpp
  drawings/PartsTable.cpp
  drawings/DrawingWorkspace.cpp
  drawings/DrawingsPanel.cpp
  drawings/SheetSizeRows.cpp
  drawings/TitleBlockEditor.cpp
  framework/DialogFolders.cpp
  framework/Icons.cpp
  framework/NoticeLevel.cpp
  framework/Numbers.cpp
  framework/Stubs.cpp
  framework/Theme.cpp
  framework/UiSizes.cpp
  view/AnnotationDialogs.cpp
  view/VersionWatermark.hpp
  OcctViewer.hpp
  icons/icons.qrc
)
set_target_properties(cadcat_drawings PROPERTIES AUTOMOC ON AUTORCC ON)
target_include_directories(cadcat_drawings PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(cadcat_drawings PUBLIC Qt6::Widgets Qt6::PrintSupport Qt6::Svg)
