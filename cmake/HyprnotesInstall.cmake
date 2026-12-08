# Install rules for everything except the executable (installed in src/app/CMakeLists.txt).
include(GNUInstallDirs)
set(_p ${PROJECT_SOURCE_DIR}/packaging)

install(FILES ${_p}/hyprnotes.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
foreach(s 16 32 48 128 256)
  install(FILES ${_p}/icons/hyprnotes-${s}.png
          DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${s}x${s}/apps RENAME hyprnotes.png)
endforeach()
install(FILES ${_p}/icons/hyprnotes.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)

set(_share ${CMAKE_INSTALL_DATADIR}/hyprnotes)
install(FILES ${_p}/share/themes/modernist-example.json DESTINATION ${_share}/themes)
install(FILES ${_p}/share/autostart/hyprnotes.desktop DESTINATION ${_share}/autostart)
install(DIRECTORY ${_p}/share/hyprland/ DESTINATION ${_share}/hyprland)
install(DIRECTORY ${PROJECT_SOURCE_DIR}/examples/mods/uppercase-selection DESTINATION ${_share}/examples/mods)
install(DIRECTORY ${PROJECT_SOURCE_DIR}/examples/plugins/ DESTINATION ${_share}/examples/plugins)
install(FILES ${PROJECT_SOURCE_DIR}/src/mods/include/hyprnotes/mod_api.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/hyprnotes)

set(_hyprnotes_doc_stage "${CMAKE_CURRENT_BINARY_DIR}/hyprnotes-install-docs")
file(MAKE_DIRECTORY "${_hyprnotes_doc_stage}")
function(_hyprnotes_install_public_guide _source)
  get_filename_component(_name "${_source}" NAME)
  file(READ "${PROJECT_SOURCE_DIR}/${_source}" _contents)
  # The source tree remains canonical; adapt only documented link destinations
  # in the generated install copy so the flat /usr/share/doc layout resolves.
  string(REPLACE "](docs/" "](" _contents "${_contents}")
  string(REPLACE "](LICENSE)" "](../../licenses/hyprnotes/LICENSE)" _contents "${_contents}")
  string(REPLACE "](src/theme/fonts/OFL.txt)" "](../../licenses/hyprnotes/DM-Sans-OFL.txt)" _contents "${_contents}")
  string(REPLACE "](src/theme/fonts/SOURCE.txt)" "](../../licenses/hyprnotes/DM-Sans-SOURCE.txt)" _contents "${_contents}")
  string(REPLACE "](../examples/plugins)" "](../../hyprnotes/examples/plugins)" _contents "${_contents}")
  file(WRITE "${_hyprnotes_doc_stage}/${_name}" "${_contents}")
  install(FILES "${_hyprnotes_doc_stage}/${_name}" DESTINATION ${CMAKE_INSTALL_DOCDIR})
endfunction()

foreach(_guide IN ITEMS
    CHANGELOG.md SECURITY.md README.md
    docs/install.md docs/beta.md docs/testing.md docs/settings.md docs/smart-formatting.md
    docs/assistants.md docs/mods.md docs/plugins.md docs/plugin-api.md docs/theme-reference.md
    docs/roadmap-to-1.0.md)
  _hyprnotes_install_public_guide("${_guide}")
endforeach()
install(FILES ${PROJECT_SOURCE_DIR}/docs/images/app-organizer-light.png
              ${PROJECT_SOURCE_DIR}/docs/images/settings-apply-discard-light.png
        DESTINATION ${CMAKE_INSTALL_DOCDIR}/images)
install(FILES ${PROJECT_SOURCE_DIR}/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/hyprnotes)
install(FILES ${PROJECT_SOURCE_DIR}/src/theme/fonts/OFL.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/hyprnotes RENAME DM-Sans-OFL.txt)
install(FILES ${PROJECT_SOURCE_DIR}/src/theme/fonts/SOURCE.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/hyprnotes RENAME DM-Sans-SOURCE.txt)
