# tests/ -- unit tests (CTest).
add_executable(test_fstr test_fstr.c)
target_include_directories(test_fstr PRIVATE
  "${PROJECT_SOURCE_DIR}/include/pgplot")
target_link_libraries(test_fstr PRIVATE ${PGPLOT_LINK_TARGET} m)
add_test(NAME fstr COMMAND test_fstr)
set_tests_properties(fstr PROPERTIES ENVIRONMENT "PGPLOT_DIR=;PGPLOT_FONT=")

add_executable(test_latex test_latex.c)
target_include_directories(test_latex PRIVATE
  "${PROJECT_SOURCE_DIR}/include/pgplot")
target_link_libraries(test_latex PRIVATE ${PGPLOT_LINK_TARGET} m)
add_test(NAME latex COMMAND test_latex)
set_tests_properties(latex PROPERTIES ENVIRONMENT "PGPLOT_DIR=;PGPLOT_FONT=")

add_executable(test_clip test_clip.c)
target_include_directories(test_clip PRIVATE
  "${PROJECT_SOURCE_DIR}/include"
  "${PROJECT_SOURCE_DIR}/include/pgplot")
target_link_libraries(test_clip PRIVATE ${PGPLOT_LINK_TARGET} m)
add_test(NAME clip COMMAND test_clip)
set_tests_properties(clip PROPERTIES ENVIRONMENT "PGPLOT_DIR=;PGPLOT_FONT=")

add_executable(test_font test_font.c)
target_include_directories(test_font PRIVATE
  "${PROJECT_SOURCE_DIR}/include/pgplot")
target_link_libraries(test_font PRIVATE ${PGPLOT_LINK_TARGET} m)
add_test(NAME font COMMAND test_font)
set_tests_properties(font PROPERTIES ENVIRONMENT "PGPLOT_DIR=;PGPLOT_FONT=")

# P2 acceptance: scripted /null session, output diffed against the
# original Fortran library (tests/run_pg_match.sh).
add_executable(test_pg test_pg.c)
target_link_libraries(test_pg PRIVATE ${PGPLOT_LINK_TARGET} m)
set_target_properties(test_pg PROPERTIES OUTPUT_NAME test_pg_new)
add_test(NAME pgmatch
         COMMAND sh "${PROJECT_SOURCE_DIR}/tests/run_pg_match.sh")

# Optional native-text path: PDF/PostScript support and LaTeX fallback.
add_executable(test_native test_native.c)
target_include_directories(test_native PRIVATE
  "${PROJECT_SOURCE_DIR}/include/pgplot")
target_link_libraries(test_native PRIVATE ${PGPLOT_LINK_TARGET} m)
add_test(NAME native COMMAND test_native)
set_tests_properties(native PROPERTIES ENVIRONMENT "PGPLOT_DIR=;PGPLOT_FONT=")

# Keep the test sources warning-clean like the library.
add_compile_options(-Wall -W)
