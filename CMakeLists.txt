cmake_minimum_required(VERSION 3.22)

project(obs-multistream-dock VERSION 1.0.2 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# ---------------------------------------------------------------------------------
# OBS headers and libraries
#
# Option 1 (Windows CI): OBS_SDK_DIR points at a folder with
#   include/  - libobs headers, obs-frontend-api.h, obsconfig.h
#   lib/      - obs.lib, obs-frontend-api.lib (import libraries for OBS's DLLs)
# Option 2 (Linux/macOS with OBS development files installed): find_package.
# ---------------------------------------------------------------------------------
set(OBS_SDK_DIR "" CACHE PATH "Folder with include/ and lib/ for libobs + obs-frontend-api")
option(OBS_SDK_HEADERS_ONLY "Compile against headers only (leave OBS symbols unresolved; for CI syntax checks)" OFF)

add_library(${PROJECT_NAME} MODULE)

if(OBS_SDK_DIR)
  target_include_directories(${PROJECT_NAME} PRIVATE "${OBS_SDK_DIR}/include")
  if(NOT OBS_SDK_HEADERS_ONLY)
    find_library(OBS_LIB NAMES obs libobs PATHS "${OBS_SDK_DIR}/lib" NO_DEFAULT_PATH REQUIRED)
    find_library(OBS_FRONTEND_LIB NAMES obs-frontend-api PATHS "${OBS_SDK_DIR}/lib" NO_DEFAULT_PATH REQUIRED)
    target_link_libraries(${PROJECT_NAME} PRIVATE "${OBS_LIB}" "${OBS_FRONTEND_LIB}")
  endif()
else()
  find_package(libobs REQUIRED)
  find_package(obs-frontend-api REQUIRED)
  target_link_libraries(${PROJECT_NAME} PRIVATE OBS::libobs OBS::obs-frontend-api)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)
target_link_libraries(${PROJECT_NAME} PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)

if(WIN32)
  target_link_libraries(${PROJECT_NAME} PRIVATE winhttp)
  target_compile_definitions(${PROJECT_NAME} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
else()
  find_package(CURL REQUIRED)
  target_link_libraries(${PROJECT_NAME} PRIVATE CURL::libcurl)
endif()

if(MSVC)
  target_compile_options(${PROJECT_NAME} PRIVATE /utf-8 /W3 /MP)
else()
  target_compile_options(${PROJECT_NAME} PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
endif()

target_compile_definitions(${PROJECT_NAME} PRIVATE PLUGIN_VERSION="${PROJECT_VERSION}")

target_sources(
  ${PROJECT_NAME}
  PRIVATE
    src/advisor.cpp
    src/advisor.hpp
    src/config.cpp
    src/config.hpp
    src/destination-card.cpp
    src/destination-card.hpp
    src/destination-dialog.cpp
    src/destination-dialog.hpp
    src/destination.cpp
    src/destination.hpp
    src/dock.cpp
    src/dock.hpp
    src/platforms.cpp
    src/platforms.hpp
    src/plugin-main.cpp
    src/speed-test.cpp
    src/speed-test.hpp
    src/system-monitor.cpp
    src/system-monitor.hpp
    src/ui-common.hpp
)

set_target_properties(${PROJECT_NAME} PROPERTIES PREFIX "" OUTPUT_NAME "${PROJECT_NAME}")

if(WIN32)
  configure_file(src/version.rc.in "${CMAKE_CURRENT_BINARY_DIR}/version.rc" @ONLY)
  target_sources(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/version.rc")
endif()

# ---------------------------------------------------------------------------------
# Install: OBS Studio 33+ plugin layout
#   <prefix>/obs-multistream-dock/obs-multistream-dock.dll|.so
#   <prefix>/obs-multistream-dock/data/...
# Windows: extract into C:\ProgramData\obs-studio\plugins
# Linux:   extract into ~/.local/share/obs-studio/plugins
# ---------------------------------------------------------------------------------
configure_file(data/manifest.json.in "${CMAKE_CURRENT_BINARY_DIR}/manifest.json" @ONLY)
install(TARGETS ${PROJECT_NAME} LIBRARY DESTINATION "${PROJECT_NAME}" RUNTIME DESTINATION "${PROJECT_NAME}")
install(DIRECTORY data/locale DESTINATION "${PROJECT_NAME}/data")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/manifest.json" DESTINATION "${PROJECT_NAME}/data")
if(MSVC)
  install(FILES "$<TARGET_PDB_FILE:${PROJECT_NAME}>" DESTINATION "${PROJECT_NAME}" OPTIONAL)
endif()

# ---------------------------------------------------------------------------------
# Unit tests for the settings advisor (no OBS needed)
# ---------------------------------------------------------------------------------
option(BUILD_TESTS "Build advisor unit tests" ON)
if(BUILD_TESTS)
  enable_testing()
  add_executable(advisor_test tests/advisor_test.cpp src/advisor.cpp src/platforms.cpp)
  target_include_directories(advisor_test PRIVATE src)
  if(MSVC)
    target_compile_options(advisor_test PRIVATE /utf-8)
  endif()
  add_test(NAME advisor COMMAND advisor_test)
endif()
