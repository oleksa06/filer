# The UI lives in a static QML module so that tests can load it too.
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set(FILER_QML
  Main Theme Icon IconButton Segmented Slider ScrollThumb
  Sidebar SidebarRow Toolbar Crumbs StatusBar
  FolderView GridPane ListPane CompactPane FileIcon FileMouse StateNote
  TabStrip PathField PopupMenu MenuRow Toast)
set(FILER_QML_FILES)
foreach(name ${FILER_QML})
  # Everything sits at the module root, so types resolve without extra qmldir files.
  set_source_files_properties(qml/${name}.qml PROPERTIES QT_RESOURCE_ALIAS ${name}.qml)
  list(APPEND FILER_QML_FILES qml/${name}.qml)
endforeach()

qt_add_library(filer_app STATIC)
qt_add_qml_module(filer_app
  URI Filer
  VERSION 1.0
  OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml/Filer
  QML_FILES ${FILER_QML_FILES}
  SOURCES
    browser.cpp browser.h
    tabs.cpp tabs.h
    prefs.cpp prefs.h
    palette.cpp palette.h
    placesmodel.cpp placesmodel.h
    setup.cpp setup.h)
target_include_directories(filer_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(filer_app
  PUBLIC filer_core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg
  PRIVATE filer_flags)

qt_add_executable(filer main.cpp)
target_link_libraries(filer PRIVATE filer_app filer_appplugin filer_flags)
install(TARGETS filer RUNTIME DESTINATION bin)
