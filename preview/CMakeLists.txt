# Viewers, thumbnails and the shared look (Theme, icons, small controls).
# A library of its own: the future Preview application takes it as it is.

set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set(PREVIEW_QML
  Theme Icon IconButton TextButton CheckRow Slider ScrollThumb FileIcon
  PreviewPanel ImageView PdfView MediaView TextView TextEditor ArchiveView InfoView)
set(PREVIEW_QML_FILES)
foreach(name ${PREVIEW_QML})
  set_source_files_properties(qml/${name}.qml PROPERTIES QT_RESOURCE_ALIAS ${name}.qml)
  list(APPEND PREVIEW_QML_FILES qml/${name}.qml)
endforeach()

qt_add_library(filer_preview STATIC)
qt_add_qml_module(filer_preview
  URI Filer.Preview
  VERSION 1.0
  OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml/Filer/Preview
  QML_FILES ${PREVIEW_QML_FILES}
  SOURCES
    palette.cpp palette.h
    stopfile.cpp stopfile.h
    imagedecode.cpp imagedecode.h
    rawdecode.cpp rawdecode.h
    movie.cpp movie.h
    imageitem.cpp imageitem.h
    pdfdocument.cpp pdfdocument.h
    previewloader.cpp previewloader.h
    textlines.cpp textlines.h
    textdraft.cpp textdraft.h
    archiverows.cpp archiverows.h
    thumbnails.cpp thumbnails.h
    providers.cpp providers.h)
target_include_directories(filer_preview PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(filer_preview
  PUBLIC filer_core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Svg
  PRIVATE ZLIB::ZLIB PkgConfig::HEIF PkgConfig::RAW PkgConfig::POPPLER filer_flags)
