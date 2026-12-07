# PGPLOT -- C11 rewrite of PGPLOT 5.2.2 (API compatible: cpg* + Fortran ABI).
# See DESIGN.md for the architecture and phase plan.
cmake_minimum_required(VERSION 3.16)

project(pgplot VERSION 5.2.2 LANGUAGES C)

include(GNUInstallDirs)
include(CTest)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(PGPLOT_SOVERSION 0)

option(PGPLOT_BUILD_SHARED "Build shared library" ON)
option(PGPLOT_BUILD_STATIC "Build static library" ON)
option(PGPLOT_FORTRAN_ABI  "Export pg*/gr* Fortran ABI symbols" ON)
option(PGPLOT_WITH_X11     "Build X11 drivers if available" ON)
option(PGPLOT_WITH_SDL     "Build unified SDL2 window driver if available" ON)
option(PGPLOT_WITH_PNG     "Build PNG driver if libpng is available" ON)
option(PGPLOT_BUILD_EXAMPLES "Build example programs" ON)

# Dependency probes (drivers attach in later phases; switches reflect
# availability in pgplot_config.h already).
set(PGPLOT_WITH_X11_VALUE 0)
set(PGPLOT_WITH_SDL_VALUE 0)
set(PGPLOT_WITH_PNG_VALUE 0)
if(PGPLOT_WITH_X11)
  find_package(X11 QUIET)
  if(X11_FOUND)
    set(PGPLOT_WITH_X11_VALUE 1)
    message(STATUS "X11 found: ${X11_X11_LIB}")
  else()
    message(STATUS "X11 not found: X11 drivers disabled")
  endif()
endif()
if(PGPLOT_WITH_SDL)
  find_package(SDL2 QUIET)
  if(SDL2_FOUND OR TARGET SDL2::SDL2)
    set(PGPLOT_WITH_SDL_VALUE 1)
    message(STATUS "SDL2 found")
  else()
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
      pkg_check_modules(SDL2PC QUIET sdl2)
      if(SDL2PC_FOUND)
        set(PGPLOT_WITH_SDL_VALUE 1)
        message(STATUS "SDL2 found via pkg-config: ${SDL2PC_VERSION}")
      endif()
    endif()
    message(STATUS "SDL2 not found: /SDL driver disabled")
  endif()
endif()
if(PGPLOT_WITH_PNG)
  find_package(PNG QUIET)
  if(PNG_FOUND)
    set(PGPLOT_WITH_PNG_VALUE 1)
    message(STATUS "libpng found: ${PNG_VERSION_STRING}")
  else()
    message(STATUS "libpng not found: PNG driver disabled")
  endif()
endif()

# Run-time data directory, mirroring the original DEFDIR
# ($(libexecdir)/pgplot, trailing slash included).
set(PGPLOT_DATA_DIR "${CMAKE_INSTALL_FULL_LIBEXECDIR}/pgplot/")

set(PGPLOT_WITH_X11 ${PGPLOT_WITH_X11_VALUE})
set(PGPLOT_WITH_SDL ${PGPLOT_WITH_SDL_VALUE})
set(PGPLOT_WITH_PNG ${PGPLOT_WITH_PNG_VALUE})
configure_file(cmake/pgplot_config.h.in
  "${PROJECT_BINARY_DIR}/include/pgplot/pgplot_config.h" @ONLY)

add_subdirectory(src)

# libcpgplot compatibility: the cpg* wrappers are compiled directly
# into libpgplot. A libcpgplot.so symlink keeps existing -lcpgplot
# build scripts working (two-library layout preserved at link time).
if(PGPLOT_BUILD_SHARED)
  install(CODE "
    set(LIBDIR \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}\")
    execute_process(COMMAND \"${CMAKE_COMMAND}\" -E create_symlink
      libpgplot.so.${PGPLOT_SOVERSION}
      \"\${LIBDIR}/libcpgplot.so.${PGPLOT_SOVERSION}\")
    execute_process(COMMAND \"${CMAKE_COMMAND}\" -E create_symlink
      libcpgplot.so.${PGPLOT_SOVERSION}
      \"\${LIBDIR}/libcpgplot.so\")
  ")
endif()

# Link target for internal consumers (tests, examples).
if(PGPLOT_BUILD_SHARED)
  set(PGPLOT_LINK_TARGET pgplot)
else()
  set(PGPLOT_LINK_TARGET pgplot_static)
endif()

if(PGPLOT_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()

if(BUILD_TESTING)
  add_subdirectory(tests)
endif()

# Data files (color-name database; grfont.dat is installed by src/).
install(FILES "${PROJECT_SOURCE_DIR}/data/rgb.txt"
        DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/pgplot")

# pkg-config (FLIBS-free -- one of the wins of the C rewrite).
configure_file(pkgconfig/pgplot.pc.in
  "${PROJECT_BINARY_DIR}/pgplot.pc" @ONLY)
configure_file(pkgconfig/cpgplot.pc.in
  "${PROJECT_BINARY_DIR}/cpgplot.pc" @ONLY)
install(FILES "${PROJECT_BINARY_DIR}/pgplot.pc" "${PROJECT_BINARY_DIR}/cpgplot.pc"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig")

message(STATUS "PGPLOT ${PROJECT_VERSION}")
message(STATUS "  data dir: ${PGPLOT_DATA_DIR}")
message(STATUS "  X11: ${PGPLOT_WITH_X11}  SDL2: ${PGPLOT_WITH_SDL}  PNG: ${PGPLOT_WITH_PNG}")
