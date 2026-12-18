cmake_minimum_required(VERSION 3.16)

# -------------- Prebuilt-configurations --------------

# Set app name.
set(APP_NAME Live2Desktop)
# Set directory paths.
set(ROOT_PATH ${CMAKE_CURRENT_SOURCE_DIR})
set(CORE_PATH ${ROOT_PATH}/Core)
set(FRAMEWORK_PATH ${ROOT_PATH}/Framework)
set(THIRD_PARTY_PATH ${ROOT_PATH}/thirdParty)
set(RES_PATH ${ROOT_PATH}/Resources CACHE PATH "Model resources to stage")

# Set project.
project(${APP_NAME} VERSION 0.2)

# Define output directory
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/lib CACHE STRING "")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/lib CACHE STRING "")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/bin CACHE STRING "")

# Specify version of compiler.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(CTest)
option(CORE_ONLY "Build the application logic without desktop dependencies" OFF)
if(NOT CORE_ONLY)
  option(BUILD_SHARED_LIBS "Build shared libraries" ON)
endif()
add_subdirectory(libraries/interaction)
add_library(application_core STATIC src/drivers/wavFileHandler.cpp)
target_link_libraries(application_core PUBLIC interaction)
target_include_directories(application_core PUBLIC ${PROJECT_SOURCE_DIR}/src)
set_target_properties(application_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(BUILD_TESTING)
  add_executable(test_session test/test_session.cpp)
  target_link_libraries(test_session PRIVATE application_core)
  add_test(NAME session COMMAND test_session)
  add_executable(test_wavfilehandler test/drivers/test_wavfilehandler.cpp)
  target_link_libraries(test_wavfilehandler PRIVATE application_core)
  add_test(NAME wav COMMAND test_wavfilehandler "${PROJECT_SOURCE_DIR}/test/data/test_format.wav")
endif()
if(CORE_ONLY)
  return()
endif()

if(${CMAKE_HOST_SYSTEM_PROCESSOR} MATCHES "i386")
  set(ARCH "x86" CACHE STRING "" FORCE)
elseif(${CMAKE_HOST_SYSTEM_PROCESSOR} MATCHES "x86_64")
  set(ARCH "x86_64" CACHE STRING "" FORCE)
elseif(${CMAKE_HOST_SYSTEM_PROCESSOR} MATCHES "AMD64")
  set(ARCH "x86_64" CACHE STRING "" FORCE)
elseif(${CMAKE_HOST_SYSTEM_PROCESSOR} MATCHES "aarch64")
  set(ARCH "arm64" CACHE STRING "" FORCE)
else()
  message(WARNING "Untested architecture detected (${CMAKE_HOST_SYSTEM_PROCESSOR}). Use x86_64 libraries instead.")
  set(ARCH "x86_64" CACHE STRING "" FORCE)
endif()

message(STATUS "Target architecture: ${ARCH}")

if(${CMAKE_SYSTEM_NAME} MATCHES "Linux")
  set(OS "linux" CACHE STRING "" FORCE)
elseif(${CMAKE_SYSTEM_NAME} MATCHES "Windows")
  set(OS "windows" CACHE STRING "" FORCE)
else()
  set(OS "macos" CACHE STRING "" FORCE)
endif()

message(STATUS "Target OS: ${OS}")

if(DEBUG)
 set(CMAKE_BUILD_TYPE "Debug" CACHE STRING "" FORCE)
else()
  set(CMAKE_BUILD_TYPE "Release" CACHE STRING "" FORCE)
endif()

message(STATUS "Target build type: ${CMAKE_BUILD_TYPE}")

# Use shared libraries or static libraries
# default: shared


if(BUILD_SHARED_LIBS)
  message(STATUS "Target libraries type: shared")
else()
  message(STATUS "Target libraries type: static")
endif()

set(FRAMEWORK_SOURCE "OpenGL")
# NOTE: PROJECT_SHADER not used up to now
set(PROJECT_SHADER_PATH ${PROJECT_SOURCE_DIR}/src/shaders/OpenGL/Standard)
set(FRAMEWORK_SHADER_PATH ${FRAMEWORK_PATH}/Rendering/OpenGL/Shaders/Standard)
# Note: You need to set glad source & header manually if you switch this option ON !
option(FRAMEWORK_USE_GLAD_GLLOADER "Live2Desktop Project Uses GLAD OpenGL Function Loader" OFF)
if(FRAMEWORK_USE_GLAD_GLLOADER)
  add_compile_definitions(USE_GLAD_GLLOADER)
endif()

# Find Qt libraries
find_package(Qt5 5.15 COMPONENTS Core Gui Widgets Concurrent Network Multimedia REQUIRED)
if(NOT INTERACTION_AUDIO OR NOT INTERACTION_OPENAI)
  message(FATAL_ERROR "The desktop needs INTERACTION_AUDIO and INTERACTION_OPENAI. Use CORE_ONLY to omit them.")
endif()

# Make executable app.
add_executable(${APP_NAME} src/main.cpp icon.rc)
add_library(desktop STATIC)


# ----------- Build Modules -------------

add_subdirectory(${PROJECT_SOURCE_DIR}/src/utils)
add_subdirectory(${PROJECT_SOURCE_DIR}/src/modules/audio)
add_subdirectory(${PROJECT_SOURCE_DIR}/src/modules/hotkey)
add_subdirectory(${PROJECT_SOURCE_DIR}/src/modules/chat)

# MCP library (libname: mcp)
add_subdirectory(${PROJECT_SOURCE_DIR}/thirdParty/mcp.cpp)

# -------------- Build App --------------

# Add source files.
set(FORM_SRC
  ui/mainWindow.ui
  ui/configDialog.ui
  ui/chatBox.ui
  ui/popup.ui
)

set(QCC_QRC
  resources.qrc
)
set(MOC_HEADERS
  src/modules/sessionAdapter.h
  src/gui/animeWidget.h
  src/gui/configDialog.h
  src/gui/mainWindow.h
  src/gui/chatBox.h
  src/gui/messagebubble.h
)

set(MAIN_SRC
  src/config/settings.cpp
  src/modules/chat/mcpRuntime.cpp
  src/modules/chat/builtinAgent.cpp
  src/modules/sessionAdapter.cpp


  src/drivers/allocator.cpp
  src/drivers/cubismEngine.cpp
  src/drivers/model.cpp
  src/drivers/textureManager.cpp
  src/drivers/tools.cpp
  src/gui/animeWidget.cpp
  src/gui/configDialog.cpp
  src/gui/mainWindow.cpp
  src/gui/chatBox.cpp
  src/gui/messagebubble.cpp
  src/gui/popup.cpp
)
set(MAIN_HEADERS
  src/drivers/allocator.h
  src/drivers/cubismEngine.h
  src/drivers/model.h
  src/drivers/modelParameters.h
  src/drivers/resourceLoader.h
  src/drivers/textureManager.h
  src/drivers/wavFileHandler.h
  src/drivers/tools.h

  src/gui/popup.h
)

set_target_properties(desktop PROPERTIES AUTOMOC ON AUTOUIC ON
    AUTOUIC_SEARCH_PATHS "${PROJECT_SOURCE_DIR}/ui")
set_property(TARGET ${APP_NAME} PROPERTY AUTORCC ON)
target_include_directories(desktop PUBLIC ${PROJECT_SOURCE_DIR}/src)
if(CMAKE_CONFIGURATION_TYPES)
  target_include_directories(desktop PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/desktop_autogen/include_$<CONFIG>")
else()
  target_include_directories(desktop PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/desktop_autogen/include")
endif()

target_sources(${APP_NAME} PRIVATE ${QCC_QRC})
target_sources(desktop
  PRIVATE
    ${MAIN_SRC}
    ${FORM_SRC}
    ${MOC_HEADERS}
    ${MAIN_HEADERS}
)

target_link_libraries(${APP_NAME} desktop)

# Link Qt libraries
target_link_libraries(desktop PUBLIC
  Qt5::Core
  Qt5::Gui
  Qt5::Widgets
  Qt5::Concurrent
  Qt5::Network
)

# Link Modules
target_link_libraries(desktop PUBLIC
  application_core
  utils
  modulechat
  moduleaudio
  modulehotkey
  mcp
)

# Copy resource directory to build directory.
add_custom_command(
  TARGET ${APP_NAME}
  POST_BUILD
  COMMAND ${CMAKE_COMMAND} "-Ddestination=$<TARGET_FILE_DIR:${APP_NAME}>"
      "-Dtemplate=${PROJECT_SOURCE_DIR}/config/settings.json" "-Dresources=${RES_PATH}"
      -P "${PROJECT_SOURCE_DIR}/cmake/stage.cmake"
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SHADER_PATH} $<TARGET_FILE_DIR:${APP_NAME}>/ProjectShaders
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${FRAMEWORK_SHADER_PATH} $<TARGET_FILE_DIR:${APP_NAME}>/FrameworkShaders
  COMMENT "Copying resources (Live2D assets, framework shaders, project shaders) to destination"
)

# Build Framework & Core at specific platform AND link.
if(${OS} STREQUAL "windows")
  include(cmake/win.cmake)
  win_build()
else()
  include(cmake/unix.cmake)
  unix_build()
endif()

add_library(settings STATIC src/config/module_config.cpp src/drivers/resourceLoader.cpp)
target_include_directories(settings PUBLIC src ${THIRD_PARTY_PATH})
target_link_libraries(settings PUBLIC Qt5::Core)
target_link_libraries(desktop PUBLIC settings Framework)

if(BUILD_TESTING)
  add_subdirectory(test)
endif()

# Only install current targets and source defaults. A reused build may hold stale binaries.
install(TARGETS Live2Desktop RUNTIME DESTINATION bin COMPONENT Desktop)
install(DIRECTORY "${RES_PATH}/" DESTINATION bin/Resources COMPONENT Desktop)
install(DIRECTORY "${FRAMEWORK_SHADER_PATH}/" DESTINATION bin/FrameworkShaders COMPONENT Desktop)
install(DIRECTORY "${PROJECT_SHADER_PATH}/" DESTINATION bin/ProjectShaders COMPONENT Desktop)
install(FILES config/settings.json DESTINATION bin/config COMPONENT Desktop)
if(UNIX AND BUILD_SHARED_LIBS)
  set_target_properties(Live2Desktop PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "$ORIGIN/../lib")
  foreach(dep IN ITEMS utils modulehotkey mcp interaction)
    set_target_properties(${dep} PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "$ORIGIN")
    install(TARGETS ${dep} LIBRARY DESTINATION lib COMPONENT Desktop)
  endforeach()
  install(FILES "$<TARGET_FILE:Live2DCubismCore>" DESTINATION lib COMPONENT Desktop)
endif()
