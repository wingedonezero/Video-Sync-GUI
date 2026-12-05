# vsg-gui: built by mk/gui.mk (./build.sh), which passes where our libraries,
# their headers and our FFmpeg are. Qt 6 is the host's.
cmake_minimum_required(VERSION 3.19)
project(vsg-gui LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(PkgConfig REQUIRED)

# our FFmpeg only (static): the media module inside OUR_LIBS needs it at link time
set(ENV{PKG_CONFIG_PATH} "${FFMPEG_PKGCONFIG}")
set(ENV{PKG_CONFIG_LIBDIR} "${FFMPEG_PKGCONFIG}")
# asked again at every configure: what our FFmpeg links (a library added to it) is not to be taken from the cache
unset(FF_FOUND CACHE)
pkg_check_modules(FF REQUIRED libavformat libavcodec libswscale libswresample libavutil)

add_executable(vsg-gui
    main.cpp
    MainWindow.cpp MainWindow.h
    AddJobDialog.cpp AddJobDialog.h
    SettingsDialog.cpp SettingsDialog.h
    SettingsLayout.cpp SettingsLayout.h
    SetupDialog.cpp SetupDialog.h
    StyleEditorDialog.cpp StyleEditorDialog.h
    FavoriteColorsDialog.cpp FavoriteColorsDialog.h
    SourceSettingsDialog.cpp SourceSettingsDialog.h
    TrackSettingsDialog.cpp TrackSettingsDialog.h
    TrackNamesDialog.cpp TrackNamesDialog.h
    OcrDictionaryDialog.cpp OcrDictionaryDialog.h
    ModelsDialog.cpp ModelsDialog.h
    FontsDialog.cpp FontsDialog.h
    FontFaces.cpp FontFaces.h
    EngineHost.cpp EngineHost.h)

# The GUI sees the engine's headers (and base's, which they use); it has no
# include path for FFmpeg, torch or any other library.
target_include_directories(vsg-gui PRIVATE ${SRC_INCLUDE})
# QT_NO_KEYWORDS: Qt must not turn the plain words emit, signals and slots into
# macros, which would rewrite any of our own headers that use them as names.
target_compile_definitions(vsg-gui PRIVATE VSG_VERSION="${VSG_VERSION}" QT_NO_KEYWORDS)
separate_arguments(SANITIZE_FLAGS UNIX_COMMAND "${SANITIZE}")
target_compile_options(vsg-gui PRIVATE -Wall -Wextra -Wconversion -Wshadow -Wnon-virtual-dtor -Werror ${SANITIZE_FLAGS})
# -rdynamic: function names for the crash handler's call stack
target_link_options(vsg-gui PRIVATE ${SANITIZE_FLAGS} -rdynamic)
# FONT_BUNDLE: libass with its font libraries as one object, their names private to it (mk/fontlibs.mk); the media
# module draws subtitles with it
# NET_BUNDLE: the net module with libcurl and OpenSSL as one object, everything in it private but the module's own
# calls (mk/modules.mk)
target_link_libraries(vsg-gui PRIVATE Qt6::Widgets ${FONT_BUNDLE} ${OUR_LIBS} ${NET_BUNDLE} ${OPENCV_LINK} ${FF_STATIC_LDFLAGS} ${ENCHANT_LINK} pthread)
