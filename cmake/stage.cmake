function(desktop_asset_directory source name)
  set(filters
    PATTERN ".*" EXCLUDE PATTERN "*.lock" EXCLUDE PATTERN "*~" EXCLUDE
    PATTERN "settings.json" EXCLUDE
    PATTERN "*.cmo3" EXCLUDE PATTERN "*.can3" EXCLUDE PATTERN "*.psd" EXCLUDE)
  if(CMAKE_SCRIPT_MODE_FILE)
    file(COPY "${source}/" DESTINATION "${destination}/${name}" ${filters})
  else()
    install(DIRECTORY "${source}/" DESTINATION "${DESKTOP_DATA_DIR}/${name}" COMPONENT Desktop ${filters})
  endif()
endfunction()

desktop_asset_directory("${RES_PATH}" Resources)
desktop_asset_directory("${CMAKE_CURRENT_LIST_DIR}/../Framework/Rendering/OpenGL/Shaders/Standard" FrameworkShaders)
desktop_asset_directory("${CMAKE_CURRENT_LIST_DIR}/../src/shaders/OpenGL/Standard" ProjectShaders)
