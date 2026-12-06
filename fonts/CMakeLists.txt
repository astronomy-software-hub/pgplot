# fonts/ -- Hershey font data packing (build-time generated data).
# Port of the original fonts/Makefile.am rules (pgpack -> grfont.dat);
# additionally generates a C source embedded into libpgplot.
add_executable(pgpack pgpack.c)

set(PGPLOT_FONT_TXT "${CMAKE_CURRENT_SOURCE_DIR}/grfont.txt")
set(PGPLOT_FONT_DAT "${CMAKE_CURRENT_BINARY_DIR}/grfont.dat")
set(PGPLOT_FONT_GENC "${CMAKE_CURRENT_BINARY_DIR}/grfont_data.c")

add_custom_command(
  OUTPUT "${PGPLOT_FONT_DAT}" "${PGPLOT_FONT_GENC}"
  COMMAND pgpack "${PGPLOT_FONT_TXT}" "${PGPLOT_FONT_DAT}" "${PGPLOT_FONT_GENC}"
  DEPENDS pgpack "${PGPLOT_FONT_TXT}"
  COMMENT "Packing Hershey font data"
  VERBATIM)

add_custom_target(pgplot_font_data DEPENDS "${PGPLOT_FONT_DAT}"
                                           "${PGPLOT_FONT_GENC}")

set(PGPLOT_FONT_DAT "${PGPLOT_FONT_DAT}" PARENT_SCOPE)
set(PGPLOT_FONT_GENC "${PGPLOT_FONT_GENC}" PARENT_SCOPE)

install(FILES "${PGPLOT_FONT_DAT}"
        DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/pgplot")
