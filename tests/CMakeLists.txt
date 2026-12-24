find_package(Qt6 REQUIRED COMPONENTS Test Quick)

function(filer_test name)
  qt_add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE Qt6::Test filer_flags ${ARGN})
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

filer_test(tst_core filer_core)
filer_test(tst_dirmodel filer_core)
filer_test(tst_launcher filer_core)
filer_test(tst_window filer_app filer_appplugin)

# Renders the real window to PNG files; see README.
qt_add_executable(filer-shot shot.cpp)
target_link_libraries(filer-shot PRIVATE filer_app filer_appplugin filer_flags)
