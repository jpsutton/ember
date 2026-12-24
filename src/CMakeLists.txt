# Everything but main() lives in ember_lib, a QML module (URI Ember), so the
# tests can link the same code the app runs.
qt_add_library(ember_lib STATIC)

kconfig_add_kcfg_files(ember_lib GENERATE_MOC app/EmberSettings.kcfgc)

set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(ember_lib
  URI Ember
  VERSION 1.0
  QML_FILES
    qml/Main.qml
    qml/Theme.qml
    qml/components/AudioOffset.qml
    qml/components/Backdrop.qml
    qml/components/BadgeRow.qml
    qml/components/BigRow.qml
    qml/components/ChannelLogo.qml
    qml/components/DetailsPane.qml
    qml/components/FieldButton.qml
    qml/components/ItemRow.qml
    qml/components/Keyboard.qml
    qml/components/ListScrollBar.qml
    qml/components/MediaBadge.qml
    qml/components/MenuList.qml
    qml/components/NowPlaying.qml
    qml/components/PopupMenu.qml
    qml/components/SkipReadout.qml
    qml/components/Snow.qml
    qml/components/StatusIcon.qml
    qml/components/TextEntry.qml
    qml/pages/HomePage.qml
    qml/pages/InfoPage.qml
    qml/pages/LibraryPage.qml
    qml/pages/LibraryPickerPage.qml
    qml/pages/LiveTvPage.qml
    qml/pages/PlayerPage.qml
    qml/pages/SearchPage.qml
    qml/pages/ServerPage.qml
    qml/pages/SettingsPage.qml
    qml/pages/SignInPage.qml
  SOURCES
    app/Mpris.h app/Mpris.cpp
    app/RemoteKeys.h app/RemoteKeys.cpp
    app/SystemIntegration.h app/SystemIntegration.cpp
    jellyfin/ApiClient.h jellyfin/ApiClient.cpp
    jellyfin/Items.h jellyfin/Items.cpp
    jellyfin/EventSocket.h jellyfin/EventSocket.cpp
    jellyfin/Session.h jellyfin/Session.cpp
    models/ItemDetails.h models/ItemDetails.cpp
    models/ItemListModel.h models/ItemListModel.cpp
    playback/Playback.h playback/Playback.cpp
    playback/Shuffle.h playback/Shuffle.cpp
    playback/TrackLanguage.h playback/TrackLanguage.cpp
    livetv/GuideLogic.h livetv/GuideLogic.cpp
    livetv/LiveGuide.h livetv/LiveGuide.cpp
    visualizer/AudioTap.h visualizer/AudioTap.cpp
    visualizer/SpectrumAnalyzer.h visualizer/SpectrumAnalyzer.cpp
    visualizer/LoudnessMeter.h visualizer/LoudnessMeter.cpp
    visualizer/SpectrumItem.h visualizer/SpectrumItem.cpp
    visualizer/Snowflake.h visualizer/Snowflake.cpp
)

# GLSL ES 3.00 and GLSL 3.30 at least: the bars are drawn instanced.
qt_add_shaders(ember_lib "spectrum_shaders"
  PREFIX "/shaders"
  BASE visualizer/shaders
  GLSL "300es,330"
  FILES visualizer/shaders/spectrum.vert visualizer/shaders/spectrum.frag)

target_compile_definitions(ember_lib PUBLIC EMBER_VERSION="${PROJECT_VERSION}")
target_compile_options(ember_lib PRIVATE -Wall -Wextra)
# The QML type registrations include each header by its file name.
target_include_directories(ember_lib PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}"
  "${CMAKE_CURRENT_SOURCE_DIR}/app" "${CMAKE_CURRENT_SOURCE_DIR}/jellyfin" "${CMAKE_CURRENT_SOURCE_DIR}/models"
  "${CMAKE_CURRENT_SOURCE_DIR}/playback" "${CMAKE_CURRENT_SOURCE_DIR}/player"
  "${CMAKE_CURRENT_SOURCE_DIR}/livetv" "${CMAKE_CURRENT_SOURCE_DIR}/visualizer")
target_link_libraries(ember_lib PUBLIC
  Qt6::Core Qt6::Gui Qt6::GuiPrivate Qt6::Quick Qt6::Network Qt6::DBus Qt6::WebSockets
  KF6::ConfigCore KF6::ConfigGui KF6::CoreAddons KF6::DBusAddons
  QCoro6::Core QCoro6::Network
  PkgConfig::MPV PkgConfig::PIPEWIRE
  ember_player ember_playerplugin)

qt_add_executable(ember main.cpp)
target_link_libraries(ember PRIVATE ember_lib ember_libplugin KF6::WindowSystem)
# Amber's typefaces, so the look doesn't depend on installed fonts.
qt_add_resources(ember "fonts" PREFIX "/fonts" BASE ../fonts FILES
  ../fonts/UbuntuCondensed-Regular.ttf ../fonts/BebasNeue-Regular.ttf)

install(TARGETS ember RUNTIME DESTINATION bin)
install(FILES ../dist/org.couchbox.ember.desktop DESTINATION share/applications)
install(FILES ../dist/org.couchbox.ember.svg DESTINATION share/icons/hicolor/scalable/apps)
