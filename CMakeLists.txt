cmake_minimum_required(VERSION 3.21)
project(vinyl LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Sql Test)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBZIP REQUIRED IMPORTED_TARGET libzip)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB vinyl_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM vinyl_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(vinyl_core STATIC ${vinyl_sources})
target_include_directories(vinyl_core PUBLIC src)
target_link_libraries(vinyl_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus Qt6::Sql
  PkgConfig::LIBZIP)
target_compile_options(vinyl_core PUBLIC -Wall -Wextra)

add_executable(vinyl src/main.cpp src/resources.qrc)
target_link_libraries(vinyl PRIVATE vinyl_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(vinyl_tests tests/vinyl_tests.cpp src/resources.qrc)
target_link_libraries(vinyl_tests PRIVATE vinyl_core Qt6::Test)
add_test(NAME vinyl_tests COMMAND vinyl_tests)
set_tests_properties(vinyl_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS vinyl RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/vinyl.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/vinyl.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/vinyl)
