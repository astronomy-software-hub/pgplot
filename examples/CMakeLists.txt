# examples/ -- runnable examples for both the C and Fortran APIs.
set(PGPLOT_EXAMPLE_INCLUDES "${PROJECT_SOURCE_DIR}/include/pgplot")

# --- C examples (cpg* API) ---
foreach(ex line_plot contour image histogram formulas multilang fonts showcase window input)
  add_executable(example_${ex} c/${ex}.c)
  target_include_directories(example_${ex} PRIVATE ${PGPLOT_EXAMPLE_INCLUDES})
  target_link_libraries(example_${ex} PRIVATE ${PGPLOT_LINK_TARGET} m)
endforeach()

# --- Fortran examples (pg* Fortran ABI, built when gfortran exists) ---
include(CheckLanguage)
check_language(Fortran)
if(CMAKE_Fortran_COMPILER)
  enable_language(Fortran)
  foreach(ex line_plot scatter)
    add_executable(example_f_${ex} f/${ex}.f)
    target_link_libraries(example_f_${ex} PRIVATE ${PGPLOT_LINK_TARGET})
  endforeach()
  message(STATUS "Examples: Fortran examples enabled")
else()
  message(STATUS "Examples: no Fortran compiler, Fortran examples skipped")
endif()

# --- LaTeX demo (optional target; needs pdflatex) ---
add_subdirectory(latex)

# Keep the example sources warning-clean like the library.
add_compile_options(-Wall -W)
