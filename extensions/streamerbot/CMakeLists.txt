cmake_minimum_required(VERSION 3.28...3.30)
project(ovl-streamerbot LANGUAGES CXX)

# Standalone-capable: works as part of the obs-overlay build (add_subdirectory) or on its own with a Qt6 install.
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network)

add_library(ovl-streamerbot MODULE streamerbot.cpp ws_client.cpp ws_client.hpp)
target_include_directories(ovl-streamerbot PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../src/ext)
target_link_libraries(ovl-streamerbot PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network)
set_target_properties(
  ovl-streamerbot
  PROPERTIES
    AUTOMOC ON
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    PREFIX ""
    OUTPUT_NAME "streamerbot"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/extensions/$<CONFIG>"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/extensions/$<CONFIG>"
)

# When built together with obs-overlay, ship the DLL inside the plugin package: obs-overlay/data/extensions/
install(TARGETS ovl-streamerbot RUNTIME DESTINATION "obs-overlay/data/extensions" LIBRARY DESTINATION "obs-overlay/data/extensions")
