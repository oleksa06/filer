# Folder model, sorting, file types. No QML here; covered by tests/.
add_library(filer_core STATIC
  entry.cpp entry.h
  naturalsort.cpp naturalsort.h
  filetypes.cpp filetypes.h
  dirreader.cpp dirreader.h
  foldersizer.cpp foldersizer.h
  dirmodel.cpp dirmodel.h
  places.cpp places.h)
target_include_directories(filer_core PUBLIC ${PROJECT_SOURCE_DIR} ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(filer_core PUBLIC Qt6::Core Qt6::Concurrent PRIVATE filer_flags)
