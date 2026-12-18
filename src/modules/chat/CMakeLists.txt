find_package(Qt5 COMPONENTS Network REQUIRED)
add_library(modulechat STATIC openai_client.cpp)
target_link_libraries(modulechat PUBLIC application_core Qt5::Network)
