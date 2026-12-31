cmake_minimum_required(VERSION 3.21)
project(qroku-calmnote VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.9 REQUIRED COMPONENTS Quick QuickControls2 Network Sql Svg LinguistTools)
if(NOT ANDROID AND NOT IOS)
    find_package(Qt6 6.9 REQUIRED COMPONENTS Widgets) # the tray icon
    find_package(OpenSSL 3 REQUIRED COMPONENTS Crypto)
endif()
qt_standard_project_setup(REQUIRES 6.9)

qt_add_executable(qroku src/main.cpp src/shell.cpp src/store.cpp src/diff.cpp src/joplin.cpp src/foreign.cpp src/publish.cpp src/sync.cpp src/crypt.cpp src/http.cpp src/onedrive.cpp src/webdav.cpp src/joplinserver.cpp src/s3.cpp src/markdown.cpp src/lists.cpp src/render.cpp src/richtext.cpp src/board.cpp)
file(GLOB ICONS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS data/icons/*.svg data/emoji/*.png)
qt_add_qml_module(qroku URI Qroku QML_FILES Main.qml
    RESOURCES data/qroku.svg data/fonts/Roboto.ttf data/fonts/OFL.txt data/emoji/shortcodes.tsv ${ICONS})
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
        QT_ANDROID_VERSION_CODE 100) # raise with every release: 0.1.0 = 100, 0.2.0 = 200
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

if(IOS)
    set(ICON_SET ${CMAKE_CURRENT_SOURCE_DIR}/ios/Assets.xcassets)
    target_sources(qroku PRIVATE ${ICON_SET})
    set_source_files_properties(${ICON_SET} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(qroku PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/ios/Info.plist.in
        MACOSX_BUNDLE_GUI_IDENTIFIER io.github.anifyuli.qroku
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER io.github.anifyuli.qroku
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        MACOSX_BUNDLE_BUNDLE_VERSION 100 # as on Android
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
        XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon)
    # For encryption; the connections use Apple's own TLS.
    set(OPENSSL_DIR ${CMAKE_CURRENT_SOURCE_DIR}/build/openssl/${CMAKE_OSX_SYSROOT})
    if(NOT EXISTS ${OPENSSL_DIR}/libcrypto.a)
        message(FATAL_ERROR "No OpenSSL for ${CMAKE_OSX_SYSROOT}. Run ./openssl-ios.sh ${CMAKE_OSX_SYSROOT} and configure again.")
    endif()
    target_include_directories(qroku PRIVATE ${OPENSSL_DIR}/include)
    target_link_libraries(qroku PRIVATE ${OPENSSL_DIR}/libcrypto.a "-framework CoreFoundation")
    return()
endif()

target_link_libraries(qroku PRIVATE Qt6::Widgets OpenSSL::Crypto)
include(GNUInstallDirs)
install(TARGETS qroku)
install(FILES data/qroku.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/io.github.anifyuli.qroku.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install(FILES data/qroku.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES data/icons/qroku-symbolic.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/symbolic/apps)

enable_testing()
add_executable(store_test tests/store_test.cpp src/store.cpp src/diff.cpp src/joplin.cpp src/foreign.cpp src/publish.cpp src/sync.cpp src/crypt.cpp src/http.cpp src/onedrive.cpp src/webdav.cpp src/joplinserver.cpp src/s3.cpp src/markdown.cpp src/lists.cpp src/render.cpp src/board.cpp)
qt_add_resources(store_test emoji PREFIX /qt/qml/Qroku FILES data/emoji/shortcodes.tsv)
target_compile_definitions(store_test PRIVATE TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests")
target_link_libraries(store_test PRIVATE Qt6::Quick Qt6::Network Qt6::Sql OpenSSL::Crypto)
target_compile_options(store_test PRIVATE -UNDEBUG) # the test is asserts: keep them in Release builds too
add_test(NAME store_test COMMAND store_test)
add_executable(rich_test tests/rich_test.cpp src/richtext.cpp src/markdown.cpp src/lists.cpp src/render.cpp)
target_link_libraries(rich_test PRIVATE Qt6::Quick)
add_test(NAME rich_test COMMAND rich_test)
add_executable(onedrive_test tests/onedrive_test.cpp src/store.cpp src/diff.cpp src/joplin.cpp src/foreign.cpp src/publish.cpp src/sync.cpp src/crypt.cpp src/http.cpp src/onedrive.cpp src/webdav.cpp src/joplinserver.cpp src/s3.cpp src/markdown.cpp src/lists.cpp src/render.cpp src/board.cpp)
target_compile_definitions(onedrive_test PRIVATE TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests")
target_link_libraries(onedrive_test PRIVATE Qt6::Quick Qt6::Network Qt6::Sql OpenSSL::Crypto)
target_compile_options(onedrive_test PRIVATE -UNDEBUG)
add_test(NAME onedrive_test COMMAND onedrive_test)
add_executable(webdav_test tests/webdav_test.cpp src/store.cpp src/diff.cpp src/joplin.cpp src/foreign.cpp src/publish.cpp src/sync.cpp src/crypt.cpp src/http.cpp src/onedrive.cpp src/webdav.cpp src/joplinserver.cpp src/s3.cpp src/markdown.cpp src/lists.cpp src/render.cpp src/board.cpp)
target_compile_definitions(webdav_test PRIVATE TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests")
target_link_libraries(webdav_test PRIVATE Qt6::Quick Qt6::Network Qt6::Sql OpenSSL::Crypto)
target_compile_options(webdav_test PRIVATE -UNDEBUG)
add_test(NAME webdav_test COMMAND webdav_test)
add_executable(joplinserver_test tests/joplinserver_test.cpp src/store.cpp src/diff.cpp src/joplin.cpp src/foreign.cpp src/publish.cpp src/sync.cpp src/crypt.cpp src/http.cpp src/onedrive.cpp src/webdav.cpp src/joplinserver.cpp src/s3.cpp src/markdown.cpp src/lists.cpp src/render.cpp src/board.cpp)
target_compile_definitions(joplinserver_test PRIVATE TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests")
target_link_libraries(joplinserver_test PRIVATE Qt6::Quick Qt6::Network Qt6::Sql OpenSSL::Crypto)
target_compile_options(joplinserver_test PRIVATE -UNDEBUG)
add_test(NAME joplinserver_test COMMAND joplinserver_test)
add_executable(s3_test tests/s3_test.cpp src/store.cpp src/diff.cpp src/joplin.cpp src/foreign.cpp src/publish.cpp src/sync.cpp src/crypt.cpp src/http.cpp src/onedrive.cpp src/webdav.cpp src/joplinserver.cpp src/s3.cpp src/markdown.cpp src/lists.cpp src/render.cpp src/board.cpp)
target_compile_definitions(s3_test PRIVATE TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests")
target_link_libraries(s3_test PRIVATE Qt6::Quick Qt6::Network Qt6::Sql OpenSSL::Crypto)
target_compile_options(s3_test PRIVATE -UNDEBUG)
add_test(NAME s3_test COMMAND s3_test)
set_tests_properties(store_test rich_test onedrive_test webdav_test joplinserver_test s3_test PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
