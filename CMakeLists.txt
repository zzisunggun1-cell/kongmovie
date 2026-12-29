cmake_minimum_required(VERSION 3.21)
project(kongmovie VERSION 1.0.0 LANGUAGES CXX)

if(APPLE)
  enable_language(OBJCXX)
  set(CMAKE_OBJCXX_STANDARD 17)
  set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(KONGMOVIE_QT_COMPONENTS Core Gui Network Qml Quick QuickControls2 Test)
if(UNIX AND NOT APPLE)
  list(APPEND KONGMOVIE_QT_COMPONENTS DBus)
endif()
find_package(Qt6 REQUIRED COMPONENTS ${KONGMOVIE_QT_COMPONENTS})

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB kongmovie_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM kongmovie_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
if(APPLE)
  list(REMOVE_ITEM kongmovie_sources
    ${CMAKE_SOURCE_DIR}/src/portalfilepicker.cpp
    ${CMAKE_SOURCE_DIR}/src/portalfilepicker.h)
  list(APPEND kongmovie_sources ${CMAKE_SOURCE_DIR}/src/macosfilepicker.mm)
  set_source_files_properties(${CMAKE_SOURCE_DIR}/src/macosfilepicker.mm PROPERTIES
    COMPILE_OPTIONS "-fobjc-arc")
else()
  list(REMOVE_ITEM kongmovie_sources ${CMAKE_SOURCE_DIR}/src/macosfilepicker.h)
endif()

add_library(kongmovie_core STATIC ${kongmovie_sources})
target_include_directories(kongmovie_core PUBLIC src)
target_link_libraries(kongmovie_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2)
if(UNIX AND NOT APPLE)
  target_link_libraries(kongmovie_core PUBLIC Qt6::DBus)
elseif(APPLE)
  target_link_libraries(kongmovie_core PUBLIC "-framework AppKit" "-framework UniformTypeIdentifiers")
endif()

if(UNIX AND NOT APPLE)
  find_library(WAYLAND_CLIENT_LIB wayland-client)
  if(WAYLAND_CLIENT_LIB)
    target_link_libraries(kongmovie_core PUBLIC ${WAYLAND_CLIENT_LIB})
    target_compile_definitions(kongmovie_core PRIVATE KONGMOVIE_HAVE_WAYLAND_CLIENT=1)
  endif()
endif()

find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(HUNSPELL QUIET IMPORTED_TARGET hunspell)
  if(HUNSPELL_FOUND)
    target_link_libraries(kongmovie_core PUBLIC PkgConfig::HUNSPELL)
    target_compile_definitions(kongmovie_core PRIVATE KONGMOVIE_HAVE_HUNSPELL=1)
  endif()
endif()
if(NOT HUNSPELL_FOUND)
  find_path(HUNSPELL_INCLUDE_DIR hunspell.hxx PATH_SUFFIXES hunspell)
  find_library(HUNSPELL_LIBRARY NAMES hunspell hunspell-1.7)
  if(HUNSPELL_INCLUDE_DIR AND HUNSPELL_LIBRARY)
    target_include_directories(kongmovie_core PUBLIC ${HUNSPELL_INCLUDE_DIR})
    target_link_libraries(kongmovie_core PUBLIC ${HUNSPELL_LIBRARY})
    target_compile_definitions(kongmovie_core PRIVATE KONGMOVIE_HAVE_HUNSPELL=1)
  endif()
endif()

find_package(ZLIB QUIET)
if(ZLIB_FOUND)
  target_link_libraries(kongmovie_core PUBLIC ZLIB::ZLIB)
  target_compile_definitions(kongmovie_core PRIVATE KONGMOVIE_HAVE_ZLIB=1)
endif()
target_compile_options(kongmovie_core PUBLIC -Wall -Wextra)

if(APPLE)
  set(KONGMOVIE_BUNDLE_SOURCES src/main.cpp src/resources.qrc)
  if(KONGMOVIE_MACOS_ICNS AND EXISTS "${KONGMOVIE_MACOS_ICNS}")
    set_source_files_properties("${KONGMOVIE_MACOS_ICNS}" PROPERTIES
      MACOSX_PACKAGE_LOCATION "Resources")
    list(APPEND KONGMOVIE_BUNDLE_SOURCES "${KONGMOVIE_MACOS_ICNS}")
  endif()
  add_executable(kongmovie MACOSX_BUNDLE ${KONGMOVIE_BUNDLE_SOURCES})
  set_target_properties(kongmovie PROPERTIES
    OUTPUT_NAME "KongMovie"
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/share/macos/Info.plist.in")
else()
  add_executable(kongmovie src/main.cpp src/resources.qrc)
endif()
target_link_libraries(kongmovie PRIVATE kongmovie_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(kongmovie_tests tests/kongmovie_tests.cpp src/resources.qrc)
target_link_libraries(kongmovie_tests PRIVATE kongmovie_core Qt6::Test)
add_test(NAME kongmovie_tests COMMAND kongmovie_tests)
set_tests_properties(kongmovie_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
if(APPLE)
  install(TARGETS kongmovie BUNDLE DESTINATION .)
else()
  install(TARGETS kongmovie RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES share/kongmovie.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES share/kongmovie.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
  install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/kongmovie)
endif()
