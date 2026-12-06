# src/ -- core library objects (util/font layers; grows each phase).
set(PGPLOT_FONT_GENC "${CMAKE_BINARY_DIR}/fonts/grfont_data.c")
set_source_files_properties("${PGPLOT_FONT_GENC}" PROPERTIES GENERATED TRUE)

set(PGPLOT_CORE_SOURCES
  pgstr.c
  pgsys.c
  font/pgfont.c
  "${PGPLOT_FONT_GENC}"
  drivers/registry.c
)

add_library(pgplot_core OBJECT ${PGPLOT_CORE_SOURCES})
set_target_properties(pgplot_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_dependencies(pgplot_core pgplot_font_data)
target_include_directories(pgplot_core
  PUBLIC "${PROJECT_SOURCE_DIR}/include"
         "${PROJECT_BINARY_DIR}/include"
  PRIVATE "${PROJECT_SOURCE_DIR}/src"
          "${PROJECT_SOURCE_DIR}/include/pgplot")
target_link_libraries(pgplot_core PUBLIC m)
target_compile_options(pgplot_core PRIVATE -Wall -W -Wno-unused-parameter)

set(PGPLOT_CORE_OBJECTS "$<TARGET_OBJECTS:pgplot_core>")

if(PGPLOT_BUILD_SHARED)
  add_library(pgplot SHARED ${PGPLOT_CORE_OBJECTS})
  set_target_properties(pgplot PROPERTIES
    OUTPUT_NAME pgplot
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PGPLOT_SOVERSION})
  install(TARGETS pgplot LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}")
endif()

if(PGPLOT_BUILD_STATIC)
  add_library(pgplot_static STATIC ${PGPLOT_CORE_OBJECTS})
  set_target_properties(pgplot_static PROPERTIES
    OUTPUT_NAME pgplot
    CLEAN_DIRECT_OUTPUT 1)
  install(TARGETS pgplot_static ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
endif()

# Public headers only (internal state headers live alongside in
# include/pgplot/ but are NOT installed).
install(FILES "${PROJECT_SOURCE_DIR}/include/pgplot/driver.h"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/pgplot")
