# Plays a file through libmpv with the music visualization full screen, for
# working on the visualization without a Jellyfin server.
qt_add_executable(ember-visualizer-spike main.cpp)
target_link_libraries(ember-visualizer-spike PRIVATE Qt6::Gui Qt6::Quick ember_lib ember_libplugin PkgConfig::MPV)
