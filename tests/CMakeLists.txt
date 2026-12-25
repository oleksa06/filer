find_package(Qt6 REQUIRED COMPONENTS Test Quick)

function(filer_test name)
  qt_add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE Qt6::Test filer_flags ${ARGN})
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/lsan.supp:print_suppressions=0")
endfunction()

filer_test(tst_core filer_core)
filer_test(tst_dirmodel filer_core)
filer_test(tst_search filer_core)
filer_test(tst_drives filer_core)
filer_test(tst_launcher filer_core)
filer_test(tst_remotes filer_core)
filer_test(tst_fileops filer_core)
filer_test(tst_textfile filer_core)
filer_test(tst_archive filer_core PkgConfig::ARCHIVE)
filer_test(tst_preview filer_preview)
filer_test(tst_readonly filer_app filer_appplugin)
filer_test(tst_chooser filer_app filer_appplugin)
filer_test(tst_window filer_app filer_appplugin PkgConfig::ARCHIVE)

# Renders the real window to PNG files; see README.
qt_add_executable(filer-shot shot.cpp)
qt_add_executable(filer-bench bench.cpp)
target_link_libraries(filer-bench PRIVATE filer_app filer_appplugin filer_flags)
target_link_libraries(filer-shot PRIVATE filer_app filer_appplugin filer_flags)
