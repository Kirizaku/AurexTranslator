cmake_minimum_required(VERSION 3.10)

project(aurextranslator VERSION 0.0.11 LANGUAGES C CXX)

find_package(Git QUIET)

if(GIT_FOUND)
    execute_process(
        COMMAND ${GIT_EXECUTABLE} rev-parse --short HEAD
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE GIT_COMMIT_HASH
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
        RESULT_VARIABLE GIT_HASH_RESULT
    )
endif()

if(NOT GIT_HASH_RESULT EQUAL 0 OR NOT GIT_COMMIT_HASH)
    set(GIT_COMMIT_HASH "unknown")
endif()

set(APP_NAME "AurexTranslator")
set(APP_VERSION "${PROJECT_VERSION} (alpha, ${GIT_COMMIT_HASH})")
set(CMAKE_AUTOUIC_SEARCH_PATHS "src/UI/forms")
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

string(TIMESTAMP CURRENT_YEAR "%Y")

configure_file(
    src/data.h.in
    src/data.h
)

find_package(Qt6 REQUIRED COMPONENTS Core Network Widgets LinguistTools Svg Multimedia WebSockets)
find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs)
find_package(PkgConfig)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(OpenGL REQUIRED COMPONENTS OpenGL EGL)
    find_package(Qt6 COMPONENTS DBus)
    find_package(Qt6 REQUIRED COMPONENTS Core)
    find_package(X11 REQUIRED)
    pkg_check_modules(LIBPIPIPEWIRE REQUIRED libpipewire-0.3)
    pkg_check_modules(WAYLAND_CLIENT wayland-client)
    find_program(WAYLAND_SCANNER wayland-scanner)
endif()

find_package(Tesseract CONFIG QUIET)
if(Tesseract_FOUND)
    set(TESSERACT_TARGET Tesseract::libtesseract)
else()
    pkg_check_modules(TESSERACT REQUIRED IMPORTED_TARGET tesseract)
    set(TESSERACT_TARGET PkgConfig::TESSERACT)
endif()

set(PROJECT_SOURCES
    src/main.cpp
    src/UI/mainwindow.cpp src/UI/mainwindow.h src/UI/forms/mainwindow.ui
    src/UI/overlay/overlaysettings.cpp
    src/UI/textprocessingdelegates.h
    src/UI/screencastwindow.h src/UI/screencastwindow.cpp src/UI/forms/screencastwindow.ui
    src/UI/textoutputwindow.h src/UI/textoutputwindow.cpp src/UI/forms/textoutputwindow.ui
    src/UI/regionselectorwindow.h src/UI/regionselectorwindow.cpp
    src/UI/hook/hooktextmodel.h src/UI/hook/hooktextmodel.cpp
    src/UI/hook/hookselectordialog.h src/UI/hook/hookselectordialog.cpp
    src/UI/hook/hooksettingsdialog.h src/UI/hook/hooksettingsdialog.cpp
    src/UI/hook/pluginsettingsdialog.h src/UI/hook/pluginsettingsdialog.cpp
    src/UI/overlay/overlaysettingsdialog.h src/UI/overlay/overlaysettingsdialog.cpp src/UI/forms/overlaysettingsdialog.ui
    src/UI/overlay/overlaygameswitcherdialog.h src/UI/overlay/overlaygameswitcherdialog.cpp
    src/UI/overlay/overlayprocesspickerdialog.h src/UI/overlay/overlayprocesspickerdialog.cpp
    src/UI/widgets/processpickerwidget.h src/UI/widgets/processpickerwidget.cpp
    src/UI/widgets/previewwindow.h src/UI/widgets/previewwindow.cpp
    src/UI/widgets/hoverlabel.h src/UI/widgets/hoverlabel.cpp
    src/UI/widgets/processlogwindow.h src/UI/widgets/processlogwindow.cpp
    src/UI/engines/ollamasettingsdialog.h src/UI/engines/ollamasettingsdialog.cpp
    src/UI/engines/tesseractsettingsdialog.h src/UI/engines/tesseractsettingsdialog.cpp src/UI/forms/tesseractsettingsdialog.ui
    src/UI/engines/languagepicker.h
    src/UI/engines/googlesettingsdialog.h src/UI/engines/googlesettingsdialog.cpp
    src/UI/engines/webtranslatorsettingsdialog.h src/UI/engines/webtranslatorsettingsdialog.cpp
    src/UI/engines/pipersettingsdialog.h src/UI/engines/pipersettingsdialog.cpp
    src/UI/engines/customsettingsdialog.h src/UI/engines/customsettingsdialog.cpp

    src/controllers/translationcontroller.h src/controllers/translationcontroller.cpp
    src/controllers/hotkeycontroller.h src/controllers/hotkeycontroller.cpp
    src/controllers/capturecontroller.h src/controllers/capturecontroller.cpp
    src/screencasts/overlay-capture/screencast-overlay.h src/screencasts/overlay-capture/screencast-overlay.cpp
    src/controllers/ocrcontroller.h src/controllers/ocrcontroller.cpp
    src/controllers/hookcontroller.h src/controllers/hookcontroller.cpp
    src/controllers/overlayappearance.h src/controllers/overlaycontroller.h src/controllers/overlaycontroller.cpp
    src/controllers/overlaycaptureserver.h src/controllers/overlaycaptureserver.cpp
    src/controllers/overlayhookbridge.h src/controllers/overlayhookbridge.cpp
    src/controllers/overlayicons.h src/controllers/overlayicons.cpp
    src/controllers/clipboardcontroller.h src/controllers/clipboardcontroller.cpp
    src/controllers/pythoncontroller.h src/controllers/pythoncontroller.cpp

    src/engines/opencv.cpp src/engines/opencv.h
    src/engines/tesseractocr.cpp src/engines/tesseractocr.h
    src/engines/ollama.cpp src/engines/ollama.h
    src/engines/clipboardqt.h src/engines/clipboardqt.cpp
    src/engines/ttsengine.h src/engines/ttsengine.cpp
    src/engines/pipertts.h src/engines/pipertts.cpp
    src/engines/pipervoicecatalog.h src/engines/pipervoicecatalog.cpp
    src/engines/edgetts.h src/engines/edgetts.cpp
    src/engines/customtts.h src/engines/customtts.cpp
    src/audio/audioplayer.h src/audio/audioplayer.cpp
    src/audio/notificationsound.cpp src/audio/notificationsound.h

    src/utils/config.cpp src/utils/config.h
    src/utils/logger.cpp src/utils/logger.h
    src/utils/hotkeys.cpp src/utils/hotkeys.h
    src/utils/fontcatalog.cpp src/utils/fontcatalog.h
    src/utils/pythonenv.cpp src/utils/pythonenv.h
    src/utils/plugininterface.h
    src/utils/pluginloader.cpp src/utils/pluginloader.h
    src/utils/metadatareader.cpp src/utils/metadatareader.h
    src/utils/dialogutils.h

    src/translations/web/browser/browserdetector.h src/translations/web/browser/browserdetector.cpp
    src/translations/web/browser/browsermode.h
    src/translations/web/browser/cdpbrowser.h src/translations/web/browser/cdpbrowser.cpp
    src/translations/web/browser/cdpbrowsertab.cpp src/translations/web/browser/cdpbrowsertab.h
    src/translations/web/webtranslatorregistry.h src/translations/web/webtranslatorlanguage.h
    src/translations/web/webtranslator.cpp src/translations/web/webtranslator.h
    src/translations/web/deeplweb.cpp src/translations/web/deeplweb.h src/translations/web/deeplweblanguages.h
    src/translations/web/bingweb.cpp src/translations/web/bingweb.h src/translations/web/bingweblanguages.h
    src/translations/web/yandexweb.cpp src/translations/web/yandexweb.h src/translations/web/yandexweblanguages.h
    src/translations/web/googleweb.cpp src/translations/web/googleweb.h src/translations/web/googleweblanguages.h
    src/translations/api/googletranslateendpoint.cpp src/translations/api/googletranslateendpoint.h
    src/translations/api/googleendpointlanguages.h src/translations/translationresult.h
)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(APPEND PROJECT_SOURCES
        src/screencasts/linux-capture-portal/screencast-pipewire.cpp src/screencasts/linux-capture-portal/screencast-pipewire.h
        src/screencasts/linux-capture-portal/screencast-portal.cpp src/screencasts/linux-capture-portal/screencast-portal.h
        src/screencasts/linux-capture-x11/screencast-x11.cpp src/screencasts/linux-capture-x11/screencast-x11.h
        src/utils/portal_hotkeys.h src/utils/portal_hotkeys.cpp
        src/engines/clipboardportal.h src/engines/clipboardportal.cpp
        src/audio/pipewiredefaultsinkwatcher.h src/audio/pipewiredefaultsinkwatcher.cpp
    )

    qt_add_dbus_interface(PROJECT_SOURCES 3rdparty/org.freedesktop.portal/org.freedesktop.portal.ScreenCast.xml screencast_portal_interface)
    qt_add_dbus_interface(PROJECT_SOURCES 3rdparty/org.freedesktop.portal/org.freedesktop.portal.GlobalShortcuts.xml globalshortcuts_portal_interface)
    qt_add_dbus_interface(PROJECT_SOURCES 3rdparty/org.freedesktop.portal/org.freedesktop.portal.RemoteDesktop.xml remotedesktop_portal_interface)
    qt_add_dbus_interface(PROJECT_SOURCES 3rdparty/org.freedesktop.portal/org.freedesktop.portal.Clipboard.xml clipboard_portal_interface)

    # Wayland clipboard: generate C bindings from bundled protocol XML
    if(WAYLAND_SCANNER AND WAYLAND_CLIENT_FOUND)
        # ext-data-control-v1
        set(WL_EXT_XML    ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/wayland-protocols/ext-data-control-v1.xml)
        set(WL_EXT_HEADER ${CMAKE_CURRENT_BINARY_DIR}/ext-data-control-v1-client-protocol.h)
        set(WL_EXT_CODE   ${CMAKE_CURRENT_BINARY_DIR}/ext-data-control-v1-client-protocol.c)

        add_custom_command(
            OUTPUT ${WL_EXT_HEADER}
            COMMAND ${WAYLAND_SCANNER} client-header ${WL_EXT_XML} ${WL_EXT_HEADER}
            DEPENDS ${WL_EXT_XML}
            COMMENT "Generating ext-data-control client header"
        )
        add_custom_command(
            OUTPUT ${WL_EXT_CODE}
            COMMAND ${WAYLAND_SCANNER} private-code ${WL_EXT_XML} ${WL_EXT_CODE}
            DEPENDS ${WL_EXT_XML}
            COMMENT "Generating ext-data-control client code"
        )

        # wlr-data-control-unstable-v1
        set(WL_ZWL_XML    ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/wayland-protocols/wlr-data-control-unstable-v1.xml)
        set(WL_ZWL_HEADER ${CMAKE_CURRENT_BINARY_DIR}/wlr-data-control-unstable-v1-client-protocol.h)
        set(WL_ZWL_CODE   ${CMAKE_CURRENT_BINARY_DIR}/wlr-data-control-unstable-v1-client-protocol.c)

        add_custom_command(
            OUTPUT ${WL_ZWL_HEADER}
            COMMAND ${WAYLAND_SCANNER} client-header ${WL_ZWL_XML} ${WL_ZWL_HEADER}
            DEPENDS ${WL_ZWL_XML}
            COMMENT "Generating wlr-data-control client header"
        )
        add_custom_command(
            OUTPUT ${WL_ZWL_CODE}
            COMMAND ${WAYLAND_SCANNER} private-code ${WL_ZWL_XML} ${WL_ZWL_CODE}
            DEPENDS ${WL_ZWL_XML}
            COMMENT "Generating wlr-data-control client code"
        )

        add_library(wlr_data_control_protocol STATIC
            ${WL_EXT_CODE}   ${WL_EXT_HEADER}
            ${WL_ZWL_CODE}   ${WL_ZWL_HEADER}
        )
        set_target_properties(wlr_data_control_protocol PROPERTIES LINKER_LANGUAGE C)
        target_include_directories(wlr_data_control_protocol PUBLIC
            ${CMAKE_CURRENT_BINARY_DIR}
            ${WAYLAND_CLIENT_INCLUDE_DIRS}
        )
        target_link_libraries(wlr_data_control_protocol PUBLIC ${WAYLAND_CLIENT_LIBRARIES})

        list(APPEND PROJECT_SOURCES
            src/engines/clipboardwayland.h src/engines/clipboardwayland.cpp
        )

        add_compile_definitions(AT_WAYLAND_DATA_CONTROL)
    else()
        message(WARNING "wayland-scanner or wayland-client not found – WaylandClipboardController disabled")
    endif()

elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    list(APPEND PROJECT_SOURCES
        src/screencasts/win-capture/screencast-win.h src/screencasts/win-capture/screencast-win.cpp
    )
endif()

add_subdirectory(3rdparty/QHotkey)

qt_add_resources(RESOURCES resources.qrc)

qt_add_executable(${PROJECT_NAME}
  WIN32
    ${PROJECT_SOURCES}
    ${RESOURCES}
)

if(WIN32)
    target_sources(${PROJECT_NAME} PRIVATE data/windows/aurextranslator.rc)
endif()

qt_add_translations(${CMAKE_PROJECT_NAME}
  TS_FILES
    translations/${PROJECT_NAME}_en_US.ts
    translations/${PROJECT_NAME}_ru_RU.ts
)

add_dependencies(${PROJECT_NAME} ${PROJECT_NAME}_lupdate)

include_directories(${CMAKE_CURRENT_SOURCE_DIR} src/UI)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(LINUX_LIBS
        Qt::DBus
        X11::X11
        X11::Xcomposite
        X11::Xfixes
        X11::Xrandr
        ${LIBPIPIPEWIRE_LIBRARIES}
        OpenGL::EGL
        OpenGL::GL
)
    if(WAYLAND_CLIENT_FOUND AND WAYLAND_SCANNER)
        list(APPEND LINUX_LIBS wlr_data_control_protocol)
    endif()
endif()

target_link_libraries(${PROJECT_NAME}
    PRIVATE
        Qt::Core
        Qt::Network
        Qt::WebSockets
        Qt::Widgets
        Qt::Svg
        Qt::Multimedia

        opencv_core
        opencv_imgproc
        opencv_imgcodecs
        QHotkey

        ${TESSERACT_TARGET}
        ${LINUX_LIBS}
)

if(WIN32)
    target_link_libraries(${PROJECT_NAME} PRIVATE version d3d11 dxgi)
endif()

target_include_directories(${PROJECT_NAME}
    PRIVATE
        ${LIBPIPIPEWIRE_INCLUDE_DIRS}
        ${OPENCV_INCLUDE_DIRS}
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}>"
)
