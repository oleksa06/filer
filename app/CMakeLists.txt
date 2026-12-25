# The UI lives in a static QML module so that tests can load it too.
set(FILER_QML
  Main Segmented PreviewOverlay
  Sidebar SidebarRow Toolbar Crumbs StatusBar
  FolderView GridPane ListPane CompactPane FileMouse RubberBand StateNote
  ChooserBar TabStrip PathField PopupMenu MenuRow Toast NameLabel SearchField
  Field ChipGrid ConnectPrompt PackPrompt Prompt PasswordPrompt AskPrompt ConflictPrompt JobCards RenameField)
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
  DEPENDENCIES TARGET filer_preview
  QML_FILES ${FILER_QML_FILES}
  SOURCES
    browser.cpp browser.h
    chooser.cpp chooser.h
    filemanagerbus.cpp filemanagerbus.h
    operations.cpp operations.h
    dropspot.cpp dropspot.h
    tabs.cpp tabs.h
    prefs.cpp prefs.h
    placesmodel.cpp placesmodel.h
    keyfilter.cpp keyfilter.h
    setup.cpp setup.h)
target_include_directories(filer_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(filer_app
  PUBLIC filer_preview filer_previewplugin Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg
  PRIVATE filer_flags)

qt_add_executable(filer main.cpp)
target_link_libraries(filer PRIVATE filer_app filer_appplugin filer_flags)
install(TARGETS filer RUNTIME DESTINATION bin)
install(FILES ${PROJECT_SOURCE_DIR}/packaging/${FILER_APP_ID}.desktop DESTINATION share/applications)
install(FILES ${PROJECT_SOURCE_DIR}/packaging/${FILER_APP_ID}.svg DESTINATION share/icons/hicolor/scalable/apps)
install(FILES ${PROJECT_SOURCE_DIR}/packaging/palette.json.tmpl ${PROJECT_SOURCE_DIR}/packaging/noctalia.toml
              ${PROJECT_SOURCE_DIR}/packaging/niri.kdl
              ${PROJECT_SOURCE_DIR}/packaging/org.freedesktop.FileManager1.service DESTINATION share/${FILER_NAME})
