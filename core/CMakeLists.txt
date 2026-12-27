# Folder model, sorting, file types. No QML here; covered by tests/.
add_library(filer_core STATIC
  entry.cpp entry.h
  naturalsort.cpp naturalsort.h
  filetypes.cpp filetypes.h
  dirreader.cpp dirreader.h
  showonly.cpp showonly.h
  foldersizer.cpp foldersizer.h
  dirwatch.cpp dirwatch.h
  launcher.cpp launcher.h
  dirmodel.cpp dirmodel.h
  namesearch.cpp namesearch.h
  drives.cpp drives.h
  mounts.cpp mounts.h
  remotes.cpp remotes.h
  phones.cpp phones.h
  layout.cpp layout.h
  places.cpp places.h
  fsutil.cpp fsutil.h
  trash.cpp trash.h
  textfile.cpp textfile.h
  archive.cpp archive.h
  archiveindex.cpp archiveindex.h
  archivetool.cpp archivetool.h
  helper.cpp helper.h
  fileops.cpp fileops.h
  opqueue.cpp opqueue.h)
target_include_directories(filer_core PUBLIC ${PROJECT_SOURCE_DIR} ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(filer_core PUBLIC Qt6::Core Qt6::Concurrent Qt6::DBus PRIVATE Qt6::Network PkgConfig::GIO PkgConfig::ARCHIVE filer_flags)
# Lets the QML module describe the types of this library to tools.
qt_extract_metatypes(filer_core)
