# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
#
# Host build: the PC simulator, the PC tools and the host tests. The firmware itself is the separate
# project in firmware/ (cross build, preset "fw" there).
cmake_minimum_required(VERSION 3.25)
project(ap30host C CXX)
set(CMAKE_C_STANDARD 11)
set(FW ${CMAKE_SOURCE_DIR}/firmware)

add_compile_options(-g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer)
add_link_options(-fsanitize=address,undefined)

file(GLOB_RECURSE LVGL_SRC ${FW}/third_party/lvgl/src/*.c)
add_library(tp_lvgl STATIC ${LVGL_SRC})
target_include_directories(tp_lvgl SYSTEM PUBLIC ${FW}/third_party/lvgl ${FW}/config)
target_compile_definitions(tp_lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE)
target_compile_options(tp_lvgl PRIVATE -w)

# The library code on the host, over disk images
add_library(tp_fatfs STATIC ${FW}/third_party/fatfs/ff.c ${FW}/third_party/fatfs/ffunicode.c)
target_include_directories(tp_fatfs SYSTEM PUBLIC ${FW}/third_party/fatfs ${FW}/config)
target_compile_definitions(tp_fatfs PUBLIC FF_USE_MKFS=1)
target_compile_options(tp_fatfs PRIVATE -w)

add_library(svc STATIC ${FW}/svc/fat.c ${FW}/svc/tags.c ${FW}/svc/library.c ${FW}/svc/libbuild.c
    ${FW}/svc/libview.c ${FW}/svc/libfile.c ${FW}/svc/codecs.c ${FW}/svc/libopen.c ${FW}/svc/settings.c ${FW}/svc/favs.c ${FW}/svc/wfile.c ${FW}/svc/perf.c ${FW}/svc/plays.c ${FW}/svc/stats.c
    ${FW}/svc/bt_proto.c ${FW}/svc/bt_link.c ${FW}/svc/bt_store.c ${FW}/svc/eq_design.c ${FW}/svc/eq_presets.c ${FW}/svc/eq_feed.c ${FW}/platform/host/port_host.c)
target_include_directories(svc PUBLIC ${FW}/svc ${FW}/kern ${FW}/platform/host)
target_link_libraries(svc PUBLIC tp_fatfs m)
target_compile_options(svc PRIVATE -Wall -Wextra -Wno-unused-parameter)

add_executable(ap30-lib ${FW}/platform/host/libtool.c ${FW}/ui/art.c)
target_include_directories(ap30-lib PRIVATE ${FW}/ui)
target_link_libraries(ap30-lib PRIVATE svc tp_lvgl)

# The cover reader against damaged files (tools/tests/test_art.py)
add_executable(ap30-artfuzz ${FW}/platform/host/artfuzz.c ${FW}/ui/art.c)
target_include_directories(ap30-artfuzz PRIVATE ${FW}/ui ${FW}/svc)
target_compile_options(ap30-artfuzz PRIVATE -Wall -Wextra)
target_link_libraries(ap30-artfuzz PRIVATE tp_lvgl)

# The tag reader and the MP4 reader against damaged files (tools/tests/test_tags.py, tools/tagfuzz.py)
add_executable(ap30-tagfuzz ${FW}/platform/host/tagfuzz.c ${FW}/svc/tags.c ${FW}/svc/mp4.c)
# (mp4.c declares the device's memcpy, with a 32-bit count: its own name here)
set_source_files_properties(${FW}/svc/mp4.c PROPERTIES COMPILE_DEFINITIONS memcpy=mp4_memcpy)
target_include_directories(ap30-tagfuzz PRIVATE ${FW}/svc ${FW}/kern ${FW}/platform/host)
target_compile_options(ap30-tagfuzz PRIVATE -Wall -Wextra -Wno-unused-parameter)

# The queue logic of svc/play.c with stand-ins for the player and the output (tools/check.sh)
add_executable(ap30-playtest ${FW}/platform/host/playtest.c ${FW}/svc/play.c)
target_include_directories(ap30-playtest PRIVATE ${FW}/svc ${FW}/kern ${FW}/platform/host)
target_compile_options(ap30-playtest PRIVATE -Wall -Wextra -Wno-unused-parameter)

# The equaliser measured (tools/check.sh)
add_executable(ap30-eqtest ${FW}/platform/host/eqtest.c ${FW}/svc/eq_design.c ${FW}/svc/eq_presets.c ${FW}/svc/eq_run.c)
target_include_directories(ap30-eqtest PRIVATE ${FW}/svc)
target_compile_options(ap30-eqtest PRIVATE -Wall -Wextra -O2)
target_link_libraries(ap30-eqtest PRIVATE m)

# The equaliser's place in core B's output and core A's feed, against a made-up ring (tools/check.sh)
add_executable(ap30-eqotest ${FW}/platform/host/eqotest.c ${FW}/svc/eq_design.c ${FW}/svc/eq_presets.c ${FW}/svc/eq_run.c ${FW}/svc/eq_feed.c)
target_include_directories(ap30-eqotest PRIVATE ${FW}/svc)
target_compile_options(ap30-eqotest PRIVATE -Wall -Wextra -O2)
target_link_libraries(ap30-eqotest PRIVATE m)

# A file through the device's decoder glue (FLAC, MP3, AAC and ALAC in M4A, WAV, AIFF) and
# equaliser into a WAV file: to listen to a curve on the PC, and to test the glue
# (tools/tests/test_play.py). The decoders are the device's sources, their portable C.
set(PLAY_DECODERS flac pcm mp3 aac alac opus vorbis wavpack)
# libwavpack as the device builds it, without the Thumb-2 passes. Core B has no C library: the
# glue brings malloc (hifi/heap.c's, a second copy of it), strcpy and others, all under names
# of their own here
set(WV_DIR ${FW}/third_party/wavpack)
set(WV_NAMES malloc=wv_malloc calloc=wv_calloc realloc=wv_realloc free=wv_free strcpy=wv_strcpy strncmp=wv_strncmp
    labs=wv_labs _ctype_=wv_ctype heap_reset=wv_heap_reset heap_peak=wv_heap_peak heap_cur=wv_heap_cur
    heap_keep=wv_heap_keep heap_resume=wv_heap_resume heap_base=wv_heap_base)
add_library(play_wvlib STATIC)
foreach(n open_utils unpack unpack_utils unpack_floats unpack_seek read_words common_utils decorr_utils entropy_utils)
    target_sources(play_wvlib PRIVATE ${WV_DIR}/src/${n}.c)
endforeach()
target_compile_definitions(play_wvlib PRIVATE NO_TAGS ECHO_MINI malloc=wv_malloc calloc=wv_calloc realloc=wv_realloc free=wv_free)
target_include_directories(play_wvlib PRIVATE ${WV_DIR}/include ${WV_DIR}/src)
target_compile_options(play_wvlib PRIVATE -O2 -w)
add_library(play_wvheap OBJECT ${FW}/hifi/heap.c)
target_compile_definitions(play_wvheap PRIVATE HEAP_SIZE=286720 malloc=heap_malloc calloc=heap_calloc realloc=heap_realloc
    free=heap_free heap_reset=wv_heap_reset heap_peak=wv_heap_peak heap_cur=wv_heap_cur heap_keep=wv_heap_keep
    heap_resume=wv_heap_resume heap_base=wv_heap_base)
target_include_directories(play_wvheap PRIVATE ${FW}/hifi)
target_compile_options(play_wvheap PRIVATE -O2 -Wall -Wextra)
# libopus as the device builds it (fixed point, its own pseudo-stack, decoder only), without the
# ARM macros; the decoder's state has pointers: more room for it on a 64-bit PC
set(OPUS_DIR ${FW}/third_party/opus)
set(OPUS_DEFS OPUS_BUILD FIXED_POINT DISABLE_FLOAT_API NONTHREADSAFE_PSEUDOSTACK CUSTOM_SUPPORT
    GLOBAL_STACK_SIZE=32768 DEC_MEM_SIZE=32768 ECHO_DECODER_ONLY)
set(OPUS_INCS ${FW}/hifi/opus ${OPUS_DIR}/include ${OPUS_DIR}/celt ${OPUS_DIR}/silk ${OPUS_DIR}/silk/fixed ${OPUS_DIR})
set(OPUS_SRC)
foreach(l celt:CELT_SOURCES silk:SILK_SOURCES silk:SILK_SOURCES_FIXED opus:OPUS_SOURCES)
    string(REPLACE ":" ";" l ${l})
    list(GET l 0 mk)
    list(GET l 1 var)
    file(READ ${OPUS_DIR}/${mk}_sources.mk text)
    string(REGEX MATCH "${var} = [^=]*" block "${text}")
    string(REGEX MATCHALL "[A-Za-z0-9_/]+\\.c" names "${block}")
    foreach(n ${names})
        list(APPEND OPUS_SRC ${OPUS_DIR}/${n})
    endforeach()
endforeach()
add_library(play_opuslib STATIC ${OPUS_SRC})
target_compile_definitions(play_opuslib PRIVATE ${OPUS_DEFS})
target_include_directories(play_opuslib PRIVATE ${OPUS_INCS})
target_compile_options(play_opuslib PRIVATE -O2 -w -std=gnu99)
# Tremor as the device builds it, without the ARM macros; its malloc is hifi/heap.c's under
# names of its own here (the PC's malloc stays the PC's)
set(TREMOR_DIR ${FW}/third_party/tremor-lowmem)
set(TREMOR_DEFS ECHO_NO_FLOOR0 ECHO_HEAP_ALLOCA ECHO_NO_HWFFT malloc=tr_malloc calloc=tr_calloc realloc=tr_realloc free=tr_free
    HEAP_SIZE=180224)
add_library(play_tremor STATIC ${FW}/hifi/heap.c)
foreach(n bitwise codebook dsp floor1 floor_lookup info mapping0 mdct misc res012)
    target_sources(play_tremor PRIVATE ${TREMOR_DIR}/${n}.c)
endforeach()
target_compile_definitions(play_tremor PRIVATE ${TREMOR_DEFS})
target_include_directories(play_tremor PRIVATE ${TREMOR_DIR} ${FW}/hifi)
# (no shift check in Tremor: it shifts into and out of the sign bit as every ARM compiler allows)
target_compile_options(play_tremor PRIVATE -O2 -w -std=gnu99 -fno-sanitize=shift)
add_library(play_ogg OBJECT ${FW}/hifi/oggpage.c)
target_include_directories(play_ogg PRIVATE ${FW}/svc ${FW}/hifi)
target_compile_options(play_ogg PRIVATE -O2 -Wall -Wextra)
foreach(c ${PLAY_DECODERS})
    add_library(play_${c} OBJECT ${FW}/hifi/codec_${c}.c)
    target_compile_definitions(play_${c} PRIVATE codec_open=${c}_open codec_run=${c}_run codec_id=${c}_id
        ECHO_NO_HWFFT ECHO_NO_HWALAC OSCL_IMPORT_REF=)
    target_include_directories(play_${c} PRIVATE ${FW}/svc ${FW}/hifi ${FW}/third_party/pvmp3dec/include
        ${FW}/third_party/pvmp3dec/src ${FW}/third_party/pvaacdec/src)
    target_compile_options(play_${c} PRIVATE -O2 -Wall -Wextra)
    list(APPEND PLAY_OBJECTS $<TARGET_OBJECTS:play_${c}>)
endforeach()
target_compile_definitions(play_opus PRIVATE ${OPUS_DEFS})
target_include_directories(play_opus PRIVATE ${OPUS_INCS})
target_compile_definitions(play_wavpack PRIVATE NO_TAGS ${WV_NAMES})
target_include_directories(play_wavpack PRIVATE ${WV_DIR}/include ${WV_DIR}/src)
target_compile_options(play_wavpack PRIVATE -U_FORTIFY_SOURCE -fno-builtin)
target_compile_definitions(play_vorbis PRIVATE ${TREMOR_DEFS})
target_include_directories(play_vorbis PRIVATE ${TREMOR_DIR})
file(GLOB PVMP3_SRC ${FW}/third_party/pvmp3dec/src/*.cpp)
file(GLOB PVAAC_SRC ${FW}/third_party/pvaacdec/src/*.cpp)
add_library(play_pv STATIC ${PVMP3_SRC} ${PVAAC_SRC} ${FW}/hifi/alacdec.c)
target_include_directories(play_pv PRIVATE ${FW}/third_party/pvmp3dec/include ${FW}/third_party/pvmp3dec/src
    ${FW}/third_party/pvaacdec/src ${FW}/hifi)
target_compile_definitions(play_pv PRIVATE OSCL_IMPORT_REF= OSCL_EXPORT_REF= ECHO_NO_HWFFT)
# (no address check in one PacketVideo file: its loop reads one table entry past the end and
# does not use it)
target_compile_options(play_pv PRIVATE -O2 -w -Wno-narrowing -fno-exceptions -include ${FW}/platform/host/pv_host.h)
set_source_files_properties(${FW}/third_party/pvaacdec/src/trans4m_freq_2_time_fxp.cpp PROPERTIES COMPILE_OPTIONS -fno-sanitize=address)
add_library(play_mp4 OBJECT ${FW}/svc/mp4.c ${FW}/svc/oggseek.c)
target_include_directories(play_mp4 PRIVATE ${FW}/svc ${FW}/kern)
target_compile_definitions(play_mp4 PRIVATE memcpy=mp4_memcpy)
add_executable(ap30-play ${FW}/platform/host/playtool.c ${PLAY_OBJECTS} $<TARGET_OBJECTS:play_mp4> $<TARGET_OBJECTS:play_ogg> $<TARGET_OBJECTS:play_wvheap>
    ${FW}/svc/eq_design.c ${FW}/svc/eq_presets.c ${FW}/svc/eq_run.c ${FW}/svc/eq_feed.c)
target_include_directories(ap30-play PRIVATE ${FW}/svc ${FW}/hifi ${FW}/kern)
target_compile_options(ap30-play PRIVATE -O2 -Wall -Wextra)
target_link_libraries(ap30-play PRIVATE play_pv play_opuslib play_tremor play_wvlib m)

# The Bluetooth frame decoder and link against a scripted module (tools/check.sh)
add_executable(ap30-bttest ${FW}/platform/host/bttest.c ${FW}/svc/bt_proto.c ${FW}/svc/bt_link.c)
target_include_directories(ap30-bttest PRIVATE ${FW}/svc)
target_compile_options(ap30-bttest PRIVATE -Wall -Wextra)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
# UI fonts, generated from the vendored Montserrat (tools/mklvfont.py; needs Pillow)
set(UI_FONT_TTF ${FW}/third_party/montserrat/Montserrat-Medium.ttf)
set(UI_FONT_SRC "")
foreach(size 12 14 20)
    add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/ap30_font_${size}.c
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/mklvfont.py ${UI_FONT_TTF} ${size} ap30_font_${size}
                ${CMAKE_BINARY_DIR}/ap30_font_${size}.c
        DEPENDS ${CMAKE_SOURCE_DIR}/tools/mklvfont.py ${UI_FONT_TTF})
    list(APPEND UI_FONT_SRC ${CMAKE_BINARY_DIR}/ap30_font_${size}.c)
endforeach()
add_library(ui_fonts STATIC ${UI_FONT_SRC})
target_link_libraries(ui_fonts PUBLIC tp_lvgl)

add_executable(ap30-sim ${FW}/platform/host/sim.c ${FW}/ui/lv_port.c ${FW}/ui/vlist.c
    ${FW}/ui/app.c ${FW}/ui/pad.c ${FW}/ui/home.c ${FW}/ui/music.c ${FW}/ui/setpage.c ${FW}/ui/diagpage.c ${FW}/ui/btui.c ${FW}/ui/eqscreen.c ${FW}/ui/files.c ${FW}/ui/nowplay.c ${FW}/ui/art.c ${FW}/ui/screen.c ${FW}/kern/keyladder.c ${FW}/kern/bezel.c)
target_include_directories(ap30-sim PRIVATE ${FW}/kern ${FW}/ui ${FW}/boot)
target_compile_options(ap30-sim PRIVATE -Wall -Wextra -Werror -Wshadow)
target_link_libraries(ap30-sim PRIVATE tp_lvgl ui_fonts svc)
find_package(SDL2 QUIET)
if(SDL2_FOUND)
    target_compile_definitions(ap30-sim PRIVATE SIM_SDL)
    target_link_libraries(ap30-sim PRIVATE SDL2::SDL2)
endif()


# The Game Boy emulator on the host (optimised: it is also the speed reference)
add_executable(ap30-scaletest ${FW}/platform/host/scaletest.c ${FW}/emu/scale.c)
target_include_directories(ap30-scaletest PRIVATE ${FW}/emu)
target_compile_options(ap30-scaletest PRIVATE -O2 -Wall -Wextra)
add_executable(ap30-linetest ${FW}/platform/host/linetest.c ${FW}/emu/gbe.c)
target_include_directories(ap30-linetest PRIVATE ${FW}/emu)
target_include_directories(ap30-linetest SYSTEM PRIVATE ${FW}/third_party/walnut-cgb ${FW}/third_party/minigb_apu)
target_compile_definitions(ap30-linetest PRIVATE GBE_LINETEST)
target_compile_options(ap30-linetest PRIVATE -O2 -w)
add_executable(ap30-gb ${FW}/platform/host/gbtool.c ${FW}/emu/gbe.c)
target_include_directories(ap30-gb PRIVATE ${FW}/emu)
target_include_directories(ap30-gb SYSTEM PRIVATE ${FW}/third_party/walnut-cgb ${FW}/third_party/minigb_apu)
target_compile_options(ap30-gb PRIVATE -O2 -w)
