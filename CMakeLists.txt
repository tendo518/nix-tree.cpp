cmake_minimum_required(VERSION 3.18)
file(STRINGS VERSION NIX_TREE_VERSION LIMIT_COUNT 1)
project(nix-tree.cpp VERSION ${NIX_TREE_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

add_compile_options(-Wall -Wextra -Wpedantic)

# ---- Dependencies ----------------------------------------------------------

include(FetchContent)

set(CURSES_NEED_WIDE TRUE)
find_package(Curses REQUIRED)
find_package(Threads REQUIRED)
find_path(MICROHTTPD_INCLUDE_DIR microhttpd.h REQUIRED)
find_library(MICROHTTPD_LIBRARY microhttpd REQUIRED)

# Bundle the browser UI so the executable can run from any working directory.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  VERSION web/index.html web/style.css web/app.js)
file(READ web/index.html WEB_HTML)
file(READ web/style.css WEB_CSS)
file(READ web/app.js WEB_JS)
configure_file(web/Assets.h.in WebAssets.h @ONLY)

# Prefer system/provided packages; fall back to FetchContent so the build
# works both inside `nix-shell -p nlohmann_json catch2_3 ...` and standalone.
if(NOT nlohmann_json_FOUND)
  find_package(nlohmann_json CONFIG QUIET)
endif()
if(NOT nlohmann_json_FOUND)
  FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(nlohmann_json)
endif()

# ---- Library ---------------------------------------------------------------

add_library(nix-tree-lib STATIC
  src/StorePath.cpp
  src/PathStats.cpp
  src/TuiLayout.cpp
  src/Web.cpp
  src/InvertedIndex.cpp
  src/Clipboard.cpp)
target_include_directories(nix-tree-lib PUBLIC include PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(nix-tree-lib PUBLIC
  ${CURSES_LIBRARIES}
  nlohmann_json::nlohmann_json)
target_include_directories(nix-tree-lib PUBLIC ${CURSES_INCLUDE_DIRS})

# ---- Executable ------------------------------------------------------------

add_executable(nix-tree src/Main.cpp src/BrickApp.cpp src/WebServer.cpp)
target_include_directories(nix-tree PRIVATE ${CMAKE_CURRENT_BINARY_DIR} ${MICROHTTPD_INCLUDE_DIR})
target_link_libraries(nix-tree PRIVATE nix-tree-lib ${MICROHTTPD_LIBRARY} Threads::Threads)
install(TARGETS nix-tree RUNTIME DESTINATION bin)
install(FILES LICENSE DESTINATION share/doc/${PROJECT_NAME})
target_compile_definitions(nix-tree PRIVATE NIX_TREE_VERSION="${PROJECT_VERSION}")

# ---- Tests -----------------------------------------------------------------

include(CTest)
if(BUILD_TESTING)
  find_package(Catch2 3 CONFIG QUIET)
  if(NOT Catch2_FOUND)
    FetchContent_Declare(
      Catch2
      GIT_REPOSITORY https://github.com/catchorg/Catch2.git
      GIT_TAG v3.5.2
      GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(Catch2)
    list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
  endif()

  add_executable(nix-tree-tests
    test/InvertedIndexTest.cpp
    test/PathStatsTest.cpp
    test/TuiLayoutTest.cpp
    test/WebTest.cpp)
  target_link_libraries(nix-tree-tests PRIVATE nix-tree-lib Catch2::Catch2WithMain)
  include(Catch)
  catch_discover_tests(nix-tree-tests)

  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
    foreach(mode IN ITEMS web-cli web-server tui)
      add_test(NAME ${mode} COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/test/InterfaceSmokeTest.py $<TARGET_FILE:nix-tree> ${mode})
    endforeach()
    set_tests_properties(web-server PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 25)
  endif()
endif()
