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
option(CORE_ONLY "Build the application logic without desktop dependencies" OFF)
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
option(BUILD_SHARED_LIBS "Live2Desktop Project Build Type" ON)

if(BUILD_SHARED_LIBS)
  message(STATUS "Target libraries type: shared")
else()
  message(STATUS "Taregt libraries type: static")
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
find_package(Qt5 COMPONENTS Core Gui Widgets Concurrent REQUIRED)

# Define Qt5 Process Functions for UIC (specific output headers)
# Output[output_form_headers]: Headers file list
# Input[form_src]: Form source list
# Input[output_dir]: Compiled output directory
function(QT5_WRAP_UI_SPEC output_form_headers form_src output_dir)
  QT5_WRAP_UI(COMPILED_FORMS ${form_src})
  # Override the output directory for the generated files
  foreach(GENERATED_FORM ${COMPILED_FORMS})
    # Get the file name of the generated header
    get_filename_component(FORM_FILENAME ${GENERATED_FORM} NAME)
    # Create the target path in the custom directory
    set(FORM_NEW_PATH ${output_dir}/${FORM_FILENAME})
    # Add a custom command to move the generated file to the custom directory
    add_custom_command(
        OUTPUT ${FORM_NEW_PATH}
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${GENERATED_FORM} ${FORM_NEW_PATH}
        DEPENDS ${GENERATED_FORM}
        COMMENT "Moving ${GENERATED_FORM} to ${FORM_NEW_PATH}"
    )
    # Add the new path to the list of final generated headers
    list(APPEND FINAL_UICd_FORMS ${FORM_NEW_PATH})
  endforeach()

  # > CMake 3.25
  # return(PROPAGATE ${output_form_headers})
  set(${output_form_headers} ${FINAL_UICd_FORMS} PARENT_SCOPE)
endfunction(QT5_WRAP_UI_SPEC)


# Make executable app.
add_executable(${APP_NAME} src/main.cpp icon.rc)
add_library(desktop STATIC)


# ----------- Build Modules -------------

add_subdirectory(${PROJECT_SOURCE_DIR}/src/utils)
add_subdirectory(${PROJECT_SOURCE_DIR}/src/modules/audio)
add_subdirectory(${PROJECT_SOURCE_DIR}/src/modules/hotkey)
# dependencies for module[stt]
# USE_QT is an option (default OFF) in sv.cpp
set(USE_QT ON CACHE BOOL "Enable Qt support in thirdParty/sv.cpp")
add_subdirectory(${PROJECT_SOURCE_DIR}/thirdParty/sv.cpp)
add_subdirectory(${PROJECT_SOURCE_DIR}/src/modules/stt)

add_subdirectory(${PROJECT_SOURCE_DIR}/src/modules/tts)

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
  src/modules/chat/mcpRuntime.cpp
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

QT5_WRAP_CPP(MOCd_HEADERS ${MOC_HEADERS})
set(GENERATED_UI_FILES_DIR ${CMAKE_BINARY_DIR}/uic)
# set UICd_FORMS
QT5_WRAP_UI_SPEC(UICd_FORMS "${FORM_SRC}" ${GENERATED_UI_FILES_DIR})
QT5_ADD_RESOURCES(RCCd_SRC ${QCC_QRC})

# Include the intermediate headers.
target_include_directories(desktop PUBLIC ${GENERATED_UI_FILES_DIR})
target_include_directories(desktop PUBLIC ${PROJECT_SOURCE_DIR}/src)

target_sources(${APP_NAME} PRIVATE ${RCCd_SRC})
target_sources(desktop
  PRIVATE
    ${MAIN_SRC}
    ${MOCd_HEADERS}
    ${UICd_FORMS}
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
      "-Dtemplate=${PROJECT_SOURCE_DIR}/config/module_config.json" "-Dresources=${RES_PATH}"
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
