qt_policy(SET QTP0001 NEW) # QML modules live under :/qt/qml/<URI>
qt_policy(SET QTP0004 NEW) # each QML subdirectory gets its own qmldir

qt_add_library(DocklyApp SHARED
    ${LH_MAIN}/app_main.cpp
    ${LH_MAIN}/dropdiag.h ${LH_MAIN}/dropdiag.cpp
    ${LH_INCLUDE}/itemimageprovider.h ${LH_SRC}/itemimageprovider.cpp
    ${LH_INCLUDE}/iconimageprovider.h ${LH_SRC}/iconimageprovider.cpp
    ${LH_INCLUDE}/screenimageprovider.h ${LH_SRC}/screenimageprovider.cpp
)

set_source_files_properties(components/Fx.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(DocklyApp
    URI DocklyUI
    NO_PLUGIN
    VERSION 1.0
    QML_FILES
        Main.qml
        DockWindow.qml
        QuickLauncher.qml
        dialogs/ArgsDialog.qml
        dialogs/InspectDialog.qml
        components/Fx.qml
        components/Nebula.qml
        components/Tile.qml
        components/MenuList.qml
        components/ItemSpace.qml
        components/Ring.qml
        components/Glass.qml
        components/OrbButton.qml
        components/HudField.qml
        components/AppButton.qml
        dialogs/AppDialog.qml
        dialogs/DeckTabDialog.qml
        dialogs/DeckPickDialog.qml
        pages/DeckTabsPage.qml
        dialogs/ItemDialog.qml
        EditWindow.qml
        dialogs/PickDialog.qml
        dialogs/ChoiceDialog.qml
        components/Card.qml
        components/Icon.qml
        components/SiteIcon.qml
        components/ViewToolbar.qml
        components/DetailPanel.qml
        dialogs/PickSoftwareDialog.qml
        components/ItemGrid.qml
        pages/HomePage.qml
        pages/CategoryPage.qml
        pages/CollectionsPage.qml
        pages/SitesPage.qml
        dialogs/SiteDialog.qml
        dialogs/SiteIconPromptDialog.qml
        dialogs/WebCleanupDialog.qml
        pages/ConnectorsPage.qml
        dialogs/ConnectorPicker.qml
        pages/SettingsPage.qml
        components/SettingGroup.qml
        components/SettingRow.qml
        components/SettingSpin.qml
        components/SettingHint.qml
        components/SettingCheck.qml
        components/SettingCombo.qml
        components/StatusMark.qml
        components/EdgeSweep.qml
        components/LaunchPulse.qml
        components/fx/DrainLine.qml
        components/fx/DropBrackets.qml
        components/fx/ScanLine.qml
        components/fx/HexLattice.qml
)

# GPU effects: compiled to .qsb for every graphics API at build time.
qt_add_shaders(DocklyApp "dockly_shaders"
    PREFIX "/qt/qml/DocklyUI"
    FILES shaders/aurora.frag
)

target_link_libraries(DocklyApp PRIVATE lhcore Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::GuiPrivate)

# Sound cues (scripts/Sounds/make_sounds.py), read as qrc:/dockly/sounds/<name>.wav
qt_add_resources(DocklyApp "dockly_sounds"
    PREFIX "/dockly/sounds"
    BASE ${CMAKE_SOURCE_DIR}/scripts/Sounds
    FILES
        ${CMAKE_SOURCE_DIR}/scripts/Sounds/tick.wav
        ${CMAKE_SOURCE_DIR}/scripts/Sounds/success.wav
        ${CMAKE_SOURCE_DIR}/scripts/Sounds/done.wav
        ${CMAKE_SOURCE_DIR}/scripts/Sounds/attention.wav
        ${CMAKE_SOURCE_DIR}/scripts/Sounds/error.wav
)

# Browser extension (Chrome / Edge) ships next to the executable.
add_custom_command(TARGET DocklyApp POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/scripts/Connectors $<TARGET_FILE_DIR:DocklyApp>/connectors)
# Conflict check for shortcuts: the hotkey_guard package sits beside the helper scripts (dockly_hotkey.py).
add_custom_command(TARGET DocklyApp POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/components/hotkey_guard/hotkey_guard $<TARGET_FILE_DIR:DocklyApp>/connectors/python/hotkey_guard)
