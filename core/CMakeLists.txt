# the build's revision (the git commit, at configure time), saved in .lmb files
execute_process(COMMAND git rev-parse --short HEAD WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                OUTPUT_VARIABLE LMB_GIT_REVISION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _lmb_git)
if(NOT _lmb_git EQUAL 0 OR LMB_GIT_REVISION STREQUAL "")
    set(LMB_GIT_REVISION "unknown")
endif()
configure_file(include/lmb/version.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/lmb/version.h @ONLY)

set(LMB_CORE_SOURCES
    src/image.cpp
    src/layer.cpp
    src/document.cpp
    src/editing.cpp
    src/overlays.cpp
    src/transform.cpp
    src/lmb_format.cpp
    src/adjust.cpp
    src/deep_image.cpp
    src/zoom.cpp
    src/loupe_media_box.cpp
    src/box_impl.cpp
    src/renderer.cpp
    src/render_pool.cpp
    src/blend.cpp
    src/vector_path.cpp
    src/raster.cpp
    src/save_options.cpp
    src/c_api.cpp
    src/io/file_io.cpp
    src/io/zip.cpp
    src/io/json.cpp
    src/codecs/checksum.cpp
    src/codecs/inflate.cpp
    src/codecs/deflate.cpp
    src/codecs/png_decoder.cpp
    src/codecs/png_writer.cpp
    src/codecs/bmp_writer.cpp
    src/codecs/bmp_decoder.cpp
    src/codecs/jpeg_decoder.cpp
    src/codecs/jpeg_encoder.cpp
    src/codecs/gif.cpp
    src/codecs/tiff.cpp
    src/codecs/webp.cpp
    src/codecs/webp_lossless.cpp
    src/codecs/webp_lossy.cpp
    src/codecs/webp_encoder.cpp
    src/codecs/webp_lossy_encoder.cpp
    src/codecs/tga.cpp
    src/svg/xml.cpp
    src/svg/svg.cpp
    src/svg/svg_geometry.cpp
    src/svg/svg_filter.cpp
    src/font/truetype.cpp
    src/font/font_index.cpp
    src/text_layout.cpp
    src/layer_style.cpp
    src/layer_style_json.cpp
    src/io/process.cpp
    src/media.cpp
    src/io/dynlib.cpp
    src/media/ffmpeg_api.cpp
    src/media/ffmpeg_source.cpp
    src/media/ffmpeg_lib_decoder.cpp
    src/media/ffmpeg_process.cpp
    src/media/media_decoder.cpp
    src/media/audio_output.cpp
    src/media/audio_stream.cpp
    src/media/audio_engine.cpp
    src/media/still_enhance.cpp
    src/media/deblur.cpp
    src/playback.cpp
    src/markers.cpp
    src/sync.cpp
    src/minimap.cpp
    src/hotkeys.cpp
    src/still_frame.cpp
    src/hover_preview.cpp
    src/docks.cpp
    src/panel/canvas.cpp
    src/panel/painter.cpp
    src/panel/panel_view.cpp
    src/codecs/eps.cpp
    src/codecs/packbits.cpp
    src/codecs/psd.cpp
    src/codecs/psd_effects.cpp
    src/codecs/ico.cpp
    src/codecs/pnm.cpp
    src/codecs/qoi.cpp
    src/codecs/codec_registry.cpp
    src/color/icc.cpp
    src/codecs/icc_embed.cpp
    src/codecs/animation_writers.cpp
    src/codecs/exif.cpp
    src/codecs/ghostscript.cpp
    src/async_raster.cpp
    src/codecs/pdf.cpp
    src/codecs/heif.cpp
    src/downscale.cpp
)

set(LMB_PUBLIC_INCLUDES
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/generated>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)

# Compiled once, used by both libraries below.
add_library(lmb_core_obj OBJECT ${LMB_CORE_SOURCES})
set_target_properties(lmb_core_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(lmb_core_obj PUBLIC ${LMB_PUBLIC_INCLUDES} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(lmb_core_obj PRIVATE LMB_BUILDING $<$<BOOL:${BUILD_SHARED_LIBS}>:LMB_SHARED>)
lmb_set_warnings(lmb_core_obj)

# The library hosts link against (shared by default).
add_library(lmb_core $<TARGET_OBJECTS:lmb_core_obj>)
add_library(LoupeMediaBox::core ALIAS lmb_core)
target_include_directories(lmb_core PUBLIC ${LMB_PUBLIC_INCLUDES})
# the C++ headers need C++20; programs linking the library get it from the target
target_compile_features(lmb_core INTERFACE cxx_std_20)
if(BUILD_SHARED_LIBS)
    target_compile_definitions(lmb_core INTERFACE LMB_SHARED)
endif()
# the Python wheel's library: only the C library from the system (any distribution with its glibc)
if(LMB_STATIC_CXX_RUNTIME AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(lmb_core PRIVATE -static-libstdc++ -static-libgcc -Wl,--exclude-libs,ALL)
endif()
set_target_properties(lmb_core PROPERTIES
    EXPORT_NAME core
    VERSION ${PROJECT_VERSION}
    SOVERSION ${LMB_SOVERSION})

# Static variant with the internal headers, only for the unit tests, so they
# can test internals (inflate, decoders) that the shared library hides.
add_library(lmb_core_internal STATIC $<TARGET_OBJECTS:lmb_core_obj>)
target_include_directories(lmb_core_internal PUBLIC ${LMB_PUBLIC_INCLUDES} ${CMAKE_CURRENT_SOURCE_DIR}/src)

# The renderer uses std::thread.
find_package(Threads REQUIRED)
target_link_libraries(lmb_core PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
if(WIN32)
    target_link_libraries(lmb_core PRIVATE ole32)          # WASAPI (COM)
    target_link_libraries(lmb_core_internal PUBLIC ole32)
endif()
target_link_libraries(lmb_core_internal PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
