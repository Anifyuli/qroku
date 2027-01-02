cmake_minimum_required(VERSION 3.21)
project(qroku-calmnote VERSION 0.5.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.9 REQUIRED COMPONENTS Quick QuickControls2 Network Sql Svg LinguistTools)
if(NOT ANDROID)
    find_package(Qt6 6.9 REQUIRED COMPONENTS Widgets) # the tray icon
    find_package(OpenSSL 3 REQUIRED COMPONENTS Crypto)
endif()
qt_standard_project_setup(REQUIRES 6.9)

# Spell checking with the system's own checker.
set(SPELLING src/spelling.cpp)
if(WIN32)
    list(APPEND SPELLING src/spelling_windows.cpp src/ocr_windows.cpp)
elseif(APPLE)
    enable_language(OBJCXX)
    list(APPEND SPELLING src/spelling_mac.mm src/ocr_mac.mm)
    set(SPELLING_LIB "-framework AppKit" "-framework Vision")
else()
    list(APPEND SPELLING src/spelling_hunspell.cpp src/ocr_tesseract.cpp)
endif()
qt_add_executable(qroku src/main.cpp src/shell.cpp src/store.cpp src/diff.cpp src/joplin.cpp src/foreign.cpp src/clipper.cpp src/mcp.cpp src/publish.cpp src/sync.cpp src/crypt.cpp src/http.cpp src/onedrive.cpp src/dropbox.cpp src/webdav.cpp src/joplinserver.cpp src/s3.cpp src/markdown.cpp src/lists.cpp src/render.cpp src/richtext.cpp src/vi.cpp src/diagram.cpp src/ocr.cpp ${SPELLING} src/board.cpp)
file(GLOB ICONS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS data/icons/*.svg data/emoji/*.png)
qt_add_qml_module(qroku URI Qroku QML_FILES Main.qml
    RESOURCES data/qroku.svg data/fonts/Roboto.ttf data/fonts/OFL.txt data/emoji/shortcodes.tsv data/mermaid/mermaid.js ${ICONS})
# UI translations, built into the binary (:/i18n/qroku_<lang>.qm).
qt_add_translations(qroku TS_FILES i18n/qroku_id.ts i18n/qroku_ja.ts
    i18n/qroku_zh_Hans.ts i18n/qroku_zh_Hant.ts i18n/qroku_zh_TW.ts LUPDATE_OPTIONS -locations none -no-obsolete)
target_include_directories(qroku PRIVATE src) # for the generated registration of board.h
target_compile_definitions(qroku PRIVATE QROKU_VERSION="${PROJECT_VERSION}")
# Svg is linked for its icon plugin: androiddeployqt ships only what the app links.
target_link_libraries(qroku PRIVATE Qt6::Quick Qt6::QuickControls2 Qt6::Network Qt6::Sql Qt6::Svg)

if(ANDROID)
    find_package(Qt6 REQUIRED COMPONENTS CorePrivate)
    target_link_libraries(qroku PRIVATE Qt6::CorePrivate) # startActivity(), for the camera
    set_target_properties(qroku PROPERTIES
        QT_ANDROID_PACKAGE_NAME "io.github.anifyuli.qroku"
        QT_ANDROID_APP_NAME "Qroku Calmnote"
        QT_ANDROID_APP_ICON "@mipmap/ic_launcher"
        QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android"
        QT_ANDROID_TARGET_SDK_VERSION 36
        QT_ANDROID_VERSION_NAME "${PROJECT_VERSION}"
        QT_ANDROID_VERSION_CODE 501) # raise with every release: 0.5.0 = 500, 0.5.1 = 501
    # For the connections to the sync targets, and for encryption.
    set(OPENSSL_DIR ${CMAKE_CURRENT_SOURCE_DIR}/build/openssl/${CMAKE_ANDROID_ARCH_ABI})
    if(NOT EXISTS ${OPENSSL_DIR}/include)
        message(FATAL_ERROR "No OpenSSL for ${CMAKE_ANDROID_ARCH_ABI}. Run ./openssl-android.sh ${CMAKE_ANDROID_ARCH_ABI} and configure again.")
    endif()
    set_property(TARGET qroku APPEND PROPERTY QT_ANDROID_EXTRA_LIBS ${OPENSSL_DIR}/libcrypto_3.so ${OPENSSL_DIR}/libssl_3.so)
    target_include_directories(qroku PRIVATE ${OPENSSL_DIR}/include)
    target_link_libraries(qroku PRIVATE ${OPENSSL_DIR}/libcrypto_3.so)
    return()
endif()

target_link_libraries(qroku PRIVATE Qt6::Widgets OpenSSL::Crypto ${SPELLING_LIB})
if(UNIX AND NOT APPLE)
    find_package(Qt6 6.9 REQUIRED COMPONENTS DBus) # notifications
    target_link_libraries(qroku PRIVATE Qt6::DBus)
endif()
if(WIN32)
    enable_language(RC)
    target_sources(qroku PRIVATE packaging/windows/qroku.rc)
    set_target_properties(qroku PROPERTIES WIN32_EXECUTABLE ON) # no console window
elseif(APPLE)
    set(ICNS ${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/qroku.icns)
    target_sources(qroku PRIVATE ${ICNS})
    set_source_files_properties(${ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(qroku PROPERTIES
        MACOSX_BUNDLE ON
        OUTPUT_NAME "Qroku Calmnote"
        MACOSX_BUNDLE_BUNDLE_NAME "Qroku Calmnote"
        MACOSX_BUNDLE_GUI_IDENTIFIER io.github.anifyuli.qroku
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        MACOSX_BUNDLE_ICON_FILE qroku.icns)
else()
include(GNUInstallDirs)
install(TARGETS qroku)
install(FILES data/qroku.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/io.github.anifyuli.qroku.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install(FILES data/qroku.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES data/icons/qroku-symbolic.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/symbolic/apps)
endif()

enable_testing()
# What the tests share, compiled once. The app compiles its own: its QML module and translations need the sources.
add_library(core STATIC EXCLUDE_FROM_ALL src/store.cpp src/diff.cpp src/joplin.cpp src/foreign.cpp src/clipper.cpp src/mcp.cpp src/publish.cpp src/sync.cpp src/crypt.cpp src/http.cpp src/onedrive.cpp src/dropbox.cpp src/webdav.cpp src/joplinserver.cpp src/s3.cpp src/markdown.cpp src/lists.cpp src/render.cpp src/board.cpp src/richtext.cpp src/vi.cpp src/diagram.cpp src/ocr.cpp ${SPELLING})
target_link_libraries(core PUBLIC Qt6::Quick Qt6::Svg Qt6::Network Qt6::Sql OpenSSL::Crypto ${SPELLING_LIB})
foreach(test store_test rich_test vi_test onedrive_test dropbox_test webdav_test joplinserver_test s3_test clipper_test mcp_test spelling_test diagram_test ocr_test)
    add_executable(${test} tests/${test}.cpp)
    target_link_libraries(${test} PRIVATE core)
    target_compile_definitions(${test} PRIVATE TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_compile_options(${test} PRIVATE -UNDEBUG) # the tests are asserts: keep them in Release builds too
    add_test(NAME ${test} COMMAND ${test})
endforeach()
qt_add_resources(store_test emoji PREFIX /qt/qml/Qroku FILES data/emoji/shortcodes.tsv)
qt_add_resources(diagram_test mermaid PREFIX /qt/qml/Qroku FILES data/mermaid/mermaid.js)
set_tests_properties(store_test rich_test vi_test onedrive_test dropbox_test webdav_test joplinserver_test s3_test clipper_test mcp_test spelling_test diagram_test ocr_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1")
