cmake_minimum_required(VERSION 3.21)
project(kongmovie VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB kongmovie_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM kongmovie_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(kongmovie_core STATIC ${kongmovie_sources})
target_include_directories(kongmovie_core PUBLIC src)
target_link_libraries(kongmovie_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
find_library(WAYLAND_CLIENT_LIB wayland-client)
if(WAYLAND_CLIENT_LIB)
  target_link_libraries(kongmovie_core PUBLIC ${WAYLAND_CLIENT_LIB})
  target_compile_definitions(kongmovie_core PRIVATE KONGMOVIE_HAVE_WAYLAND_CLIENT=1)
endif()
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(HUNSPELL QUIET IMPORTED_TARGET hunspell)
  if(HUNSPELL_FOUND)
    target_link_libraries(kongmovie_core PUBLIC PkgConfig::HUNSPELL)
    target_compile_definitions(kongmovie_core PRIVATE KONGMOVIE_HAVE_HUNSPELL=1)
  endif()
endif()
find_package(ZLIB QUIET)
if(ZLIB_FOUND)
  target_link_libraries(kongmovie_core PUBLIC ZLIB::ZLIB)
  target_compile_definitions(kongmovie_core PRIVATE KONGMOVIE_HAVE_ZLIB=1)
endif()
target_compile_options(kongmovie_core PUBLIC -Wall -Wextra)

add_executable(kongmovie src/main.cpp src/resources.qrc)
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
install(TARGETS kongmovie RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/kongmovie.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/kongmovie.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/kongmovie)
