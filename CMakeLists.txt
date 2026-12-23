cmake_minimum_required(VERSION 3.16)

project(dwm VERSION 6.3 LANGUAGES C)

include(GNUInstallDirs)

# Export compile_commands.json for clangd/LSP.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_CURRENT_BINARY_DIR)
  if(IS_SYMLINK "${CMAKE_CURRENT_SOURCE_DIR}/compile_commands.json")
    file(REMOVE "${CMAKE_CURRENT_SOURCE_DIR}/compile_commands.json")
  endif()
  file(CREATE_LINK
    "${CMAKE_CURRENT_BINARY_DIR}/compile_commands.json"
    "${CMAKE_CURRENT_SOURCE_DIR}/compile_commands.json"
    SYMBOLIC
  )
endif()

option(DWM_XINERAMA "Enable Xinerama support" ON)

# Equivalent of the Makefile's "check" target.
set(_missing_required_files FALSE)
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/config.h")
  message(SEND_ERROR "config.h not found, please run 'cp DEF/config.h .'")
  set(_missing_required_files TRUE)
endif()
if(NOT IS_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/scripts")
  message(SEND_ERROR "autostart.sh not found, please run 'cp DEF/autostart.sh .'")
  set(_missing_required_files TRUE)
endif()
if(_missing_required_files)
  message(FATAL_ERROR "dwm configuration incomplete")
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(X11 REQUIRED IMPORTED_TARGET x11)
pkg_check_modules(XFT REQUIRED IMPORTED_TARGET xft)
pkg_check_modules(FONTCONFIG REQUIRED IMPORTED_TARGET fontconfig)
pkg_check_modules(XRENDER REQUIRED IMPORTED_TARGET xrender)
pkg_check_modules(ALSA REQUIRED IMPORTED_TARGET alsa)

if(DWM_XINERAMA)
  pkg_check_modules(XINERAMA REQUIRED IMPORTED_TARGET xinerama)
endif()

message(STATUS "dwm build options:")
message(STATUS "  VERSION  = ${PROJECT_VERSION}")
message(STATUS "  XINERAMA = ${DWM_XINERAMA}")
message(STATUS "  CC       = ${CMAKE_C_COMPILER}")
message(STATUS "  PREFIX   = ${CMAKE_INSTALL_PREFIX}")

# dwm
add_executable(dwm drw.c dwm.c util.c)

set_target_properties(dwm PROPERTIES
  C_STANDARD 99
  C_STANDARD_REQUIRED YES
  C_EXTENSIONS NO
)

target_compile_definitions(dwm PRIVATE
  _DEFAULT_SOURCE
  _BSD_SOURCE
  _POSIX_C_SOURCE=200809L
  VERSION="${PROJECT_VERSION}"
)

target_compile_options(dwm PRIVATE
  -Wall
  -pedantic
  -Wno-deprecated-declarations
  $<$<NOT:$<CONFIG:Debug>>:-O2>
)

if(DWM_XINERAMA)
  target_compile_definitions(dwm PRIVATE XINERAMA)
  target_link_libraries(dwm PRIVATE PkgConfig::XINERAMA)
endif()

target_link_libraries(dwm PRIVATE
  PkgConfig::X11
  PkgConfig::XFT
  PkgConfig::FONTCONFIG
  PkgConfig::XRENDER
)

# statusbar
add_executable(dwm_statusbar statusbar/statusbar.c)
target_link_libraries(dwm_statusbar PRIVATE
  PkgConfig::ALSA
  m
)

# man page (equivalent of sed "s/VERSION/${VERSION}/g")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/dwm.1" DWM_MAN_PAGE)
string(REPLACE "VERSION" "${PROJECT_VERSION}" DWM_MAN_PAGE "${DWM_MAN_PAGE}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/dwm.1" "${DWM_MAN_PAGE}")

install(TARGETS dwm dwm_statusbar
  RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/dwm.1"
  DESTINATION "${CMAKE_INSTALL_MANDIR}/man1"
)

# Equivalent of the Makefile's "uninstall" target.
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/cmake_uninstall.cmake" [=[
if(NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/install_manifest.txt")
  message(FATAL_ERROR "Cannot find install manifest: ${CMAKE_CURRENT_LIST_DIR}/install_manifest.txt")
endif()

file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/install_manifest.txt" _files)
foreach(_file ${_files})
  set(_path "$ENV{DESTDIR}${_file}")
  if(EXISTS "${_path}" OR IS_SYMLINK "${_path}")
    message(STATUS "Uninstalling: ${_path}")
    file(REMOVE "${_path}")
  else()
    message(WARNING "File does not exist: ${_path}")
  endif()
endforeach()
]=])

add_custom_target(uninstall
  COMMAND ${CMAKE_COMMAND} -P "${CMAKE_CURRENT_BINARY_DIR}/cmake_uninstall.cmake"
  COMMENT "Uninstalling dwm"
)
