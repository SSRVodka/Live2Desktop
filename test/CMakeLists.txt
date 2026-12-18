find_package(Qt5 COMPONENTS Test REQUIRED)

add_executable(test_chatclient modules/test_chatclient.cpp)
target_link_libraries(test_chatclient PRIVATE modulechat Qt5::Test)
add_test(NAME chat_transport COMMAND test_chatclient)
set_tests_properties(chat_transport PROPERTIES TIMEOUT 15)

add_executable(test_moduleconfig modules/test_moduleconfig.cpp)
target_link_libraries(test_moduleconfig PRIVATE settings)
add_test(NAME settings COMMAND test_moduleconfig)

# These two tests require user input or a local recognition model.
add_executable(test_hotkey modules/test_hotkey.cpp)
target_link_libraries(test_hotkey PRIVATE modulehotkey Qt5::Widgets)

qt5_wrap_cpp(stt_test_moc modules/test_stt.h)
add_executable(test_stt modules/test_stt.cpp ${stt_test_moc})
target_link_libraries(test_stt PRIVATE moduleaudio Qt5::Test)
add_custom_command(TARGET test_stt POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/data" "$<TARGET_FILE_DIR:test_stt>/test_data")
