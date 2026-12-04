# Installation and packages: Linux .deb (CPack), macOS app bundle, Windows folder (+ Inno Setup in CI).
include(GNUInstallDirs)

if(LIBRESORB_GUI)
  set_target_properties(libresorb-gui PROPERTIES
    MACOSX_BUNDLE_GUI_IDENTIFIER io.github.ohlincha.libresorb
    MACOSX_BUNDLE_BUNDLE_NAME LibreSorb
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_ICON_FILE LibreSorb.icns)
  if(APPLE)
    configure_file(resources/icon.icns ${CMAKE_CURRENT_BINARY_DIR}/LibreSorb.icns COPYONLY)
    target_sources(libresorb-gui PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/LibreSorb.icns)
    set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/LibreSorb.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  elseif(WIN32)
    set(ICON_FILE ${CMAKE_CURRENT_SOURCE_DIR}/resources/icon.ico)
    configure_file(packaging/windows/libresorb.rc ${CMAKE_CURRENT_BINARY_DIR}/libresorb.rc @ONLY)
    target_sources(libresorb-gui PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/libresorb.rc)
  endif()
endif()

if(WIN32)
  install(TARGETS libresorb-cli RUNTIME DESTINATION .)
  if(LIBRESORB_GUI)
    install(TARGETS libresorb-gui RUNTIME DESTINATION .)
  endif()
  install(FILES LICENSE DESTINATION . RENAME LICENSE.txt)
  install(FILES AGENTS.md README.md DESTINATION .)
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
  set(CMAKE_INSTALL_UCRT_LIBRARIES OFF)
  include(InstallRequiredSystemLibraries)
elseif(APPLE)
  if(LIBRESORB_GUI)
    install(TARGETS libresorb-gui BUNDLE DESTINATION .)
    install(TARGETS libresorb-cli RUNTIME DESTINATION LibreSorb.app/Contents/MacOS)
  else()
    install(TARGETS libresorb-cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  endif()
else()
  install(TARGETS libresorb-cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  if(LIBRESORB_GUI)
    install(TARGETS libresorb-gui RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES packaging/linux/io.github.ohlincha.libresorb.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES resources/icon.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps
            RENAME io.github.ohlincha.libresorb.png)
    install(FILES resources/icon.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
            RENAME io.github.ohlincha.libresorb.svg)
  endif()

  install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/libresorb RENAME copyright)
  install(FILES AGENTS.md README.md DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/libresorb)

  set(CPACK_GENERATOR DEB)
  set(CPACK_PACKAGE_NAME libresorb)
  set(CPACK_PACKAGE_VENDOR "LibreSorb contributors")
  set(CPACK_PACKAGE_CONTACT "LibreSorb contributors <https://github.com/ohlincha/libresorb/issues>")
  set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Gas sorption: surface area and pore size")
  set(CPACK_PACKAGE_DESCRIPTION "Degas stations and analysis ports of a gas sorption analyser and its degasser over\n"
      " their serial links (TriStar 3000, SmartPrep), shared by many users. BET, Langmuir, t-plot and BJH with the fit\n"
      " ranges on the plots; reads the analyser's sample files. A built-in simulator runs everything without an instrument.")
  string(REPLACE ";" "" CPACK_PACKAGE_DESCRIPTION "${CPACK_PACKAGE_DESCRIPTION}")
  set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/ohlincha/libresorb")
  set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
  set(CPACK_STRIP_FILES ON)
  set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
  set(CPACK_DEBIAN_PACKAGE_SECTION science)
  set(CPACK_DEBIAN_PACKAGE_MAINTAINER "${CPACK_PACKAGE_CONTACT}")
  set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
  set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "qt6-wayland")
  include(CPack)
endif()
