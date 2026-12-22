cmake_minimum_required(VERSION 3.21)
project(LibreSorb VERSION 0.9.17 LANGUAGES CXX)

# LibreSorb: gas sorption (TriStar 3000 analyser, SmartPrep degasser).
# Layout:  src/core  library: calculations, samples and methods, .SMP import, the simulator, the serial drivers (Qt Core, SerialPort)
#          src/cli   LibreSorbCLI: calculations, import and a simulated run from the command line (JSON)
#          src/gui   Qt Widgets program
#          tests     QtTest unit tests (synthetic data only)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

option(LIBRESORB_GUI "Build the graphical program" ON)
option(LIBRESORB_TESTS "Build the tests" ON)

find_package(Qt6 6.2 REQUIRED COMPONENTS Core Network SerialPort)

add_compile_definitions(LIBRESORB_VERSION="${PROJECT_VERSION}")
if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8)
  add_compile_definitions(_USE_MATH_DEFINES NOMINMAX)
else()
  add_compile_options(-Wall -Wextra)
endif()

file(GLOB_RECURSE CORE_SOURCES CONFIGURE_DEPENDS src/core/*.cpp src/core/*.h)
add_library(libresorb_core STATIC ${CORE_SOURCES})
target_include_directories(libresorb_core PUBLIC src)
target_link_libraries(libresorb_core PUBLIC Qt6::Core Qt6::Network Qt6::SerialPort)
# NLDFT kernels (our own, tools/nldft): read at run time from the resources
file(GLOB KERNEL_FILES CONFIGURE_DEPENDS resources/kernels/*.csv)
qt_add_resources(libresorb_core kernels PREFIX "/" BASE resources FILES ${KERNEL_FILES})

add_executable(libresorb-cli src/cli/main.cpp)
target_link_libraries(libresorb-cli PRIVATE libresorb_core)
set_target_properties(libresorb-cli PROPERTIES OUTPUT_NAME LibreSorbCLI)

if(LIBRESORB_GUI)
  find_package(Qt6 REQUIRED COMPONENTS Gui Widgets)
  file(GLOB GUI_SOURCES CONFIGURE_DEPENDS src/gui/*.cpp src/gui/*.h)
  qt_add_executable(libresorb-gui WIN32 MACOSX_BUNDLE ${GUI_SOURCES})
  # the icon, the stylesheet, and the bundled fonts (Inter, JetBrains Mono: SIL Open Font License 1.1)
  # synthetic example samples (File ▸ Load example samples), written by tools/make_examples.py
  file(GLOB EXAMPLE_FILES CONFIGURE_DEPENDS resources/examples/*.json)
  qt_add_resources(libresorb-gui examples PREFIX "/" BASE resources FILES ${EXAMPLE_FILES})
  set(LOOK_FILES resources/icon.png resources/icon-small.png resources/theme.qss resources/chevron.png
                   resources/help/instructions.html resources/help/methods.html
                   resources/fonts/Inter-Regular.ttf resources/fonts/Inter-Medium.ttf resources/fonts/Inter-SemiBold.ttf
                   resources/fonts/Inter-Bold.ttf resources/fonts/JetBrainsMono-Regular.ttf
                   resources/fonts/JetBrainsMono-SemiBold.ttf resources/fonts/Inter-OFL.txt
                   resources/fonts/JetBrainsMono-OFL.txt)
  qt_add_resources(libresorb-gui icon PREFIX "/" BASE resources FILES ${LOOK_FILES})
  target_link_libraries(libresorb-gui PRIVATE libresorb_core Qt6::Gui Qt6::Widgets)
  set_target_properties(libresorb-gui PROPERTIES OUTPUT_NAME LibreSorb)
endif()

include(cmake/Install.cmake)

if(LIBRESORB_TESTS)
  enable_testing()
  find_package(Qt6 REQUIRED COMPONENTS Test)
  file(GLOB TEST_SOURCES CONFIGURE_DEPENDS tests/test_*.cpp)
  foreach(src ${TEST_SOURCES})
    get_filename_component(name ${src} NAME_WE)
    if(name STREQUAL "test_window" AND NOT LIBRESORB_GUI)
      continue()
    endif()
    add_executable(${name} ${src})
    target_link_libraries(${name} PRIVATE libresorb_core Qt6::Test)
    if(name STREQUAL "test_window")   # the whole window, without a screen
      set(WINDOW_SOURCES ${GUI_SOURCES})
      list(FILTER WINDOW_SOURCES EXCLUDE REGEX "/main\\.cpp$")
      target_sources(${name} PRIVATE ${WINDOW_SOURCES})
      target_link_libraries(${name} PRIVATE Qt6::Gui Qt6::Widgets)
      qt_add_resources(${name} testicon PREFIX "/" BASE resources FILES ${LOOK_FILES})
    endif()
    target_compile_definitions(${name} PRIVATE CLI_PATH="$<TARGET_FILE:libresorb-cli>")
    add_dependencies(${name} libresorb-cli)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  endforeach()
endif()
