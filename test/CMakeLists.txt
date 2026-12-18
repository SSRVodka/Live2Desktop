find_package(Qt5 COMPONENTS Test REQUIRED)

add_executable(test_chatclient modules/test_chatclient.cpp)
target_link_libraries(test_chatclient PRIVATE agent Qt5::Network Qt5::Test)
add_test(NAME chat_transport COMMAND test_chatclient)
set_tests_properties(chat_transport PROPERTIES TIMEOUT 15)

add_executable(test_moduleconfig modules/test_moduleconfig.cpp)
target_link_libraries(test_moduleconfig PRIVATE settings)
add_test(NAME settings COMMAND test_moduleconfig)

add_executable(test_hotkey modules/test_hotkey.cpp)
target_link_libraries(test_hotkey PRIVATE desktop)
add_test(NAME shortcuts COMMAND test_hotkey)
set_tests_properties(shortcuts PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 10)

add_executable(test_desktop gui/test_desktop.cpp)
target_link_libraries(test_desktop PRIVATE desktop Qt5::Test)
add_dependencies(test_desktop Live2Desktop)
add_test(NAME desktop COMMAND test_desktop)
set_tests_properties(desktop PROPERTIES
    WORKING_DIRECTORY "${build_assets}" SKIP_RETURN_CODE 77 TIMEOUT 30)

add_executable(test_speech modules/test_speech.cpp)
target_link_libraries(test_speech PRIVATE moduleaudio Qt5::Test)
add_test(NAME speech COMMAND test_speech)

add_executable(test_placement gui/test_placement.cpp)
target_link_libraries(test_placement PRIVATE utils Qt5::Test)
add_test(NAME placement COMMAND test_placement)
set_tests_properties(placement PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_chat gui/test_chat.cpp)
target_link_libraries(test_chat PRIVATE desktop Qt5::Test)
add_test(NAME chat_ui COMMAND test_chat)
set_tests_properties(chat_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1" TIMEOUT 20)

add_executable(test_conversations gui/test_conversations.cpp)
target_link_libraries(test_conversations PRIVATE desktop Qt5::Test)
add_test(NAME conversations COMMAND test_conversations)
set_tests_properties(conversations PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1" TIMEOUT 20)
