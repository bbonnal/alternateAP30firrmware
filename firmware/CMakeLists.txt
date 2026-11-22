# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
cmake_minimum_required(VERSION 3.25)
project(ap30fw C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_EXECUTABLE_SUFFIX ".elf")
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(TOOLS ${CMAKE_SOURCE_DIR}/../tools)

set(BUILD_ID "dev" CACHE STRING "Text shown and logged by development images")
set(HELLO_SECONDS 6 CACHE STRING "The hello image ends this long after the last input")
set(HELLO_FIRST_SECONDS 6 CACHE STRING "How long the hello image waits for the first input")
option(HELLO_FAST "The hello image switches to the 400 MHz PLL (core at 200 MHz)" OFF)

# Warnings for our own code only; third-party code gets its own targets later
add_library(ap30_warn INTERFACE)
target_compile_options(ap30_warn INTERFACE -Os -g -ffreestanding -Wall -Wextra -Werror -Wshadow
    -Wformat=2 -Wstrict-prototypes -Wmissing-prototypes -Wvla -Wundef)

# Built-in ASCII font, generated from the vendored Fusion Pixel BDF
set(FONT_BDF ${CMAKE_SOURCE_DIR}/third_party/fusion-pixel-12px/fusion-pixel-12px-proportional-ja.bdf)
add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/font_ascii.c
    COMMAND ${Python3_EXECUTABLE} -I ${TOOLS}/mkfont.py ${FONT_BDF} ${CMAKE_BINARY_DIR}/font_ascii.c
    DEPENDS ${TOOLS}/mkfont.py ${FONT_BDF})

set(LCD_DMA 1 CACHE STRING "Screen: 1 DMA (the default: the user saw a clean picture on the panel, 2026-11-22); 0 the CPU writes every byte; 2 DMA in stock's byte order (pixels swapped in pairs, to compare by eye)")
add_compile_definitions(LCD_DMA=${LCD_DMA})
add_library(kern STATIC
    kern/start.c kern/board_ap30.c kern/keyladder.c kern/keys.c kern/bezel.c kern/lcd_jd9853.c kern/text.c kern/mshc.c kern/emmc.c kern/devlog.c
    kern/devapp.c kern/blk.c kern/sd.c kern/usb.c kern/msc.c kern/uart1.c kern/i2c.c
    ${CMAKE_BINARY_DIR}/font_ascii.c)
target_include_directories(kern PUBLIC kern boot)
target_link_libraries(kern PRIVATE ap30_warn)

# FatFs (third party: no warnings as errors, its own flags)
add_library(tp_fatfs STATIC third_party/fatfs/ff.c third_party/fatfs/ffunicode.c)
target_include_directories(tp_fatfs SYSTEM PUBLIC third_party/fatfs config)
target_compile_options(tp_fatfs PRIVATE -Os -g -ffreestanding -w)
target_link_libraries(kern PUBLIC tp_fatfs)

# The services ported from echo-mini-newfw (ADR 0012), with the device's platform
add_library(svc STATIC svc/fat.c svc/tags.c svc/library.c svc/libbuild.c svc/libview.c svc/libfile.c
    svc/codecs.c svc/libopen.c svc/port_dev.c svc/hifi.c svc/audio.c svc/player.c svc/oggseek.c svc/mp4.c svc/perf.c
    svc/dac_none.c svc/dac_ap30.c svc/play.c svc/settings.c svc/resume.c svc/favs.c svc/bt_proto.c svc/bt_link.c svc/bt_store.c svc/eq_design.c svc/eq_presets.c svc/eq_feed.c)
target_include_directories(svc PUBLIC svc)
target_link_libraries(svc PUBLIC kern PRIVATE gcc)
target_compile_options(svc PRIVATE -Os -g -ffreestanding -Wall -Wextra -Wno-unused-parameter)

# LVGL (third party), with our trimmed configuration, and its port to the panel and keys
file(GLOB_RECURSE LVGL_SRC third_party/lvgl/src/*.c)
add_library(tp_lvgl STATIC ${LVGL_SRC})
target_include_directories(tp_lvgl SYSTEM PUBLIC third_party/lvgl config)
target_compile_definitions(tp_lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE)
target_compile_options(tp_lvgl PRIVATE -Os -g -w)
# UI fonts, generated from the vendored Montserrat (tools/mklvfont.py; needs Pillow)
set(UI_FONT_TTF ${CMAKE_SOURCE_DIR}/third_party/montserrat/Montserrat-Medium.ttf)
set(UI_FONT_SRC "")
foreach(size 12 14 20)
    add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/ap30_font_${size}.c
        COMMAND ${Python3_EXECUTABLE} -I ${TOOLS}/mklvfont.py ${UI_FONT_TTF} ${size} ap30_font_${size}
                ${CMAKE_BINARY_DIR}/ap30_font_${size}.c
        DEPENDS ${TOOLS}/mklvfont.py ${UI_FONT_TTF})
    list(APPEND UI_FONT_SRC ${CMAKE_BINARY_DIR}/ap30_font_${size}.c)
endforeach()
add_library(ui_fonts STATIC ${UI_FONT_SRC})
target_link_libraries(ui_fonts PUBLIC tp_lvgl)
target_compile_options(ui_fonts PRIVATE -Os)
add_library(ui STATIC ui/lv_port.c ui/demo.c ui/vlist.c ui/app.c ui/pad.c ui/home.c ui/music.c ui/setpage.c ui/btui.c ui/eqscreen.c ui/files.c ui/nowplay.c ui/art.c ui/status.c ui/screen.c)
target_include_directories(ui PUBLIC ui)
target_link_libraries(ui PUBLIC tp_lvgl ui_fonts kern svc PRIVATE ap30_warn)

# ap30_app(<name> <linker script> sources...): an ELF and its size report (an application for
# the boot shim: ap30_pack() puts it in a container)
function(ap30_app name ld)
    add_executable(${name} ${ARGN})
    target_link_libraries(${name} PRIVATE ap30_warn -Wl,--whole-archive kern -Wl,--no-whole-archive gcc)
    target_link_options(${name} PRIVATE -nostdlib -T${CMAKE_SOURCE_DIR}/${ld}
        -Wl,-Map=${CMAKE_BINARY_DIR}/${name}.map -Wl,--print-memory-usage)
    set_target_properties(${name} PROPERTIES LINK_DEPENDS ${CMAKE_SOURCE_DIR}/${ld})
    add_custom_command(TARGET ${name} POST_BUILD COMMAND ${CMAKE_SIZE} $<TARGET_FILE:${name}>)
endfunction()

# ap30_image(...): the same, plus <name>.img that the stock loader starts directly (small
# images only: code at 0x03050000 below the loader's stack)
function(ap30_image name ld)
    ap30_app(${name} ${ld} ${ARGN})
    add_custom_command(TARGET ${name} POST_BUILD
        COMMAND ${Python3_EXECUTABLE} -I ${TOOLS}/mkimg.py $<TARGET_FILE:${name}>
                ${CMAKE_BINARY_DIR}/${name}.img --model ${name})
endfunction()

ap30_image(hello apps/hello/link.ld apps/hello/main.c)
target_compile_definitions(hello PRIVATE BUILD_ID="${BUILD_ID}" HELLO_SECONDS=${HELLO_SECONDS} HELLO_FIRST_SECONDS=${HELLO_FIRST_SECONDS}
    $<$<BOOL:${HELLO_FAST}>:HELLO_FAST>)

ap30_image(stor apps/hello/link.ld apps/stor/main.c)
target_compile_definitions(stor PRIVATE BUILD_ID="${BUILD_ID}")

set(USBD_SECONDS 60 CACHE STRING "The usbd image ends after this long without a command")
option(USBD_WRITABLE "The usbd image exposes its disks read-write" OFF)
ap30_image(usbd apps/hello/link.ld apps/usbd/main.c)
target_compile_definitions(usbd PRIVATE BUILD_ID="${BUILD_ID}" USBD_SECONDS=${USBD_SECONDS}
    USBD_WRITABLE=$<BOOL:${USBD_WRITABLE}>)

option(PROBE_WDT_ONLY "The probe image only tests that the watchdog resets the chip" OFF)
ap30_image(probe apps/hello/link.ld apps/probe/main.c)
target_compile_definitions(probe PRIVATE BUILD_ID="${BUILD_ID}" PROBE_WDT_ONLY=$<BOOL:${PROBE_WDT_ONLY}>)

# The boot shim (boot/shim.h) and containers that hold it with applications
add_executable(shim boot/shim.c kern/board_ap30.c kern/mshc.c kern/emmc.c)
target_include_directories(shim PRIVATE kern boot)
target_link_libraries(shim PRIVATE ap30_warn gcc)
option(SHIM_WDT "The shim's stub arms the watchdog (first runs of new boot code)" OFF)
target_compile_definitions(shim PRIVATE $<$<BOOL:${SHIM_WDT}>:SHIM_WDT>)
target_link_options(shim PRIVATE -nostdlib -T${CMAKE_SOURCE_DIR}/boot/shim.ld
    -Wl,-Map=${CMAKE_BINARY_DIR}/shim.map -Wl,--print-memory-usage)
set_target_properties(shim PROPERTIES LINK_DEPENDS ${CMAKE_SOURCE_DIR}/boot/shim.ld)

# ap30_pack(<name> <app name>=<target> ...): <name>.img = shim + the applications
function(ap30_pack name)
    set(args "")
    set(deps shim)
    foreach(pair ${ARGN})
        if(pair STREQUAL "CODECS")              # with the core B codec pack
            list(APPEND args --pack ${CMAKE_BINARY_DIR}/hifi/codecs.bin)
            list(APPEND deps codecs ${CMAKE_BINARY_DIR}/hifi/codecs.bin)
            continue()
        endif()
        string(REPLACE "=" ";" kv ${pair})
        list(GET kv 0 app)
        list(GET kv 1 tgt)
        list(APPEND args --app ${app}=$<TARGET_FILE:${tgt}>)
        list(APPEND deps ${tgt})
    endforeach()
    add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/${name}.img
        COMMAND ${Python3_EXECUTABLE} -I ${TOOLS}/mkimg.py $<TARGET_FILE:shim> ${CMAKE_BINARY_DIR}/${name}.img
                --model ${name} ${args}
        DEPENDS ${deps} ${TOOLS}/mkimg.py ${TOOLS}/ap30flash.py)
    add_custom_target(${name} ALL DEPENDS ${CMAKE_BINARY_DIR}/${name}.img)
endfunction()

ap30_pack(pack_stor main=stor)
ap30_pack(pack_usbd main=usbd probe=probe)

set(LVDEMO_SECONDS 8 CACHE STRING "The lvdemo image ends this long after the last input")
ap30_app(lvdemo apps/main.ld apps/lvdemo/main.c)
target_link_libraries(lvdemo PRIVATE ui tp_lvgl ui_fonts c_nano gcc)
target_compile_definitions(lvdemo PRIVATE BUILD_ID="${BUILD_ID}" LVDEMO_SECONDS=${LVDEMO_SECONDS})
ap30_pack(pack_lvdemo main=lvdemo)

ap30_app(libscan apps/main.ld apps/libscan/main.c)
target_link_libraries(libscan PRIVATE svc)
target_compile_definitions(libscan PRIVATE BUILD_ID="${BUILD_ID}")
ap30_pack(pack_libscan main=libscan)

set(PLAYER_SECONDS 0 CACHE STRING "player, tests: on USB power it ends this long after the last key and returns to the loader (0: it stays on; the wheel held 1.5 s ends it)")
ap30_app(player apps/main.ld apps/player/main.c)
target_link_libraries(player PRIVATE ui tp_lvgl ui_fonts svc m c_nano gcc)
target_compile_definitions(player PRIVATE BUILD_ID="${BUILD_ID}" PLAYER_SECONDS=${PLAYER_SECONDS})
option(PLAYER_DAC_AP30 "player and games: drive the AP30's DAC and output stage (svc/dac_ap30.c). OFF for runs on the device with nobody there" ON)
if(PLAYER_DAC_AP30)
    target_compile_definitions(player PRIVATE PLAYER_DAC_AP30)
endif()
set(PLAYER_AUTOPLAY "" CACHE STRING "player: play four tracks from this library index, with scripted skips and a pause (tests)")
if(NOT PLAYER_AUTOPLAY STREQUAL "")
    target_compile_definitions(player PRIVATE PLAYER_AUTOPLAY=${PLAYER_AUTOPLAY})
endif()
set(PLAYER_KEYS "" CACHE STRING "player: keys pressed by script, e.g. DDA..RRR.A (ui/lv_port.c; tests)")
if(NOT PLAYER_KEYS STREQUAL "")
    target_compile_definitions(player PRIVATE PLAYER_KEYS="${PLAYER_KEYS}")
endif()
option(PLAYER_BT "player: the Bluetooth screen with the real module (ui/btui.c; OFF: the home list opens the logging tool)" ON)
if(PLAYER_BT)
    target_compile_definitions(player PRIVATE PLAYER_BT)
endif()
option(PLAYER_BT_SWEEP "player, test: while Bluetooth streams, the output stage's pins step through other states (2026-11-22: a stream with no music)" OFF)
if(PLAYER_BT_SWEEP)
    target_compile_definitions(player PRIVATE PLAYER_BT_SWEEP)
endif()
option(PLAYER_AUTORESUME "player: what the last run left is started again by script (tests)" OFF)
if(PLAYER_AUTORESUME)
    target_compile_definitions(player PRIVATE PLAYER_AUTORESUME)
endif()
set(PLAYER_AUTOSTART "" CACHE STRING "player: start this application of the container right away (tests)")
if(PLAYER_AUTOSTART)
    target_compile_definitions(player PRIVATE PLAYER_AUTOSTART="${PLAYER_AUTOSTART}")
endif()
ap30_app(btlog apps/main.ld apps/btlog/main.c)
set(BTLOG_SECONDS 0 CACHE STRING "btlog: leave by itself after this long without a key (0: never)")
target_compile_definitions(btlog PRIVATE BUILD_ID="${BUILD_ID}" BTLOG_SECONDS=${BTLOG_SECONDS})

ap30_app(bttest apps/main.ld apps/bttest/main.c)
set(BT_PEER "" CACHE STRING "bttest: pair with this address (six bytes as C, e.g. 0xec,0x91,0x61,0xbd,0x33,0xf6) instead of scanning")
option(BT_PEER_REVERSED "bttest: send the address bytes in the opposite order" OFF)
set(BT_WATCH_SECONDS 45 CACHE STRING "bttest: how long to watch a connection attempt")
target_compile_definitions(bttest PRIVATE BUILD_ID="${BUILD_ID}" BT_WATCH_SECONDS=${BT_WATCH_SECONDS}
    BT_PEER_REVERSED=$<BOOL:${BT_PEER_REVERSED}>)
if(BT_PEER)
    target_compile_definitions(bttest PRIVATE "BT_PEER=${BT_PEER}")
endif()
ap30_pack(pack_bttest main=bttest)

ap30_pack(pack_btlog main=btlog)

# The Game Boy emulator image (ADR 0009): its own memory layout, the core built for speed
set(EMU_FRAMES 0 CACHE STRING "emu: run this many frames with scripted keys, then leave (0: play)")
set(EMU_MODE 0 CACHE STRING "emu: the picture at start: 0 fit (240x216), 1 fill (296x240), 2 1:1")
option(EMU_BACK "emu: a test run started from the player's list goes back to the player (tests of the way back)" OFF)
option(EMU_CORE_LINES "emu: the core's own line drawing instead of emu/gbline.h (comparison)" OFF)
option(EMU_WAIT "emu: core A RAMs with the extra response cycle at 200 MHz (comparison)" OFF)
option(EMU_SOUND "emu: the game's sound computed and sent to the audio output (the output stage is the DAC driver's business)" ON)
set(EMU_PROFILE 0 CACHE STRING "emu: 1-3, where a drawn frame spends its time (apps/emu/main.c)")
add_library(emucore STATIC emu/gbe.c emu/scale.c)
target_include_directories(emucore PUBLIC emu)
target_include_directories(emucore SYSTEM PRIVATE third_party/walnut-cgb third_party/minigb_apu)
target_compile_definitions(emucore PUBLIC GBE_BANKS=12)
target_compile_options(emucore PRIVATE -O2 -g -w)
ap30_app(emu apps/emu.ld apps/emu/main.c)
target_link_libraries(emu PRIVATE emucore svc c_nano gcc)
target_compile_options(emu PRIVATE -O2)
target_compile_definitions(emu PRIVATE BUILD_ID="${BUILD_ID}" EMU_FRAMES=${EMU_FRAMES} EMU_PROFILE=${EMU_PROFILE} EMU_MODE=${EMU_MODE}
    EMU_WAIT=$<BOOL:${EMU_WAIT}> EMU_BACK=$<BOOL:${EMU_BACK}> EMU_CORE_LINES=$<BOOL:${EMU_CORE_LINES}>
    EMU_SOUND=$<BOOL:${EMU_SOUND}>)
set(EMU_ROM "" CACHE STRING "emu: started alone, play this file of /ROMS instead of the first one (tests)")
if(NOT EMU_ROM STREQUAL "")
    target_compile_definitions(emu PRIVATE EMU_ROM="${EMU_ROM}")
endif()
if(PLAYER_DAC_AP30)                 # (the same output stage for the games' sound)
    target_compile_definitions(emu PRIVATE EMU_DAC_AP30)
endif()
ap30_pack(pack_emu main=emu)

ap30_app(diag apps/main.ld apps/diag/main.c)
target_compile_definitions(diag PRIVATE BUILD_ID="${BUILD_ID}")

ap30_pack(pack_player main=player btlog=btlog emu=emu libscan=libscan usbd=usbd diag=diag CODECS)

# The core B codec images and their pack (hifi/Makefile, echo-mini-newfw's rules)
option(PLAYER_EQ "player: the equaliser in the sound path, core B's images built with it (hifi/eqo.c: proven on the PC; on by the user's word, 2026-11-22)" ON)
set(HIFI_EXTRA "")
if(PLAYER_EQ)
    set(HIFI_EXTRA "-DHP_EQ")
endif()
add_custom_target(codecs ALL
    COMMAND make -f hifi/Makefile BUILD=${CMAKE_BINARY_DIR}/hifi EXTRA=${HIFI_EXTRA}
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    BYPRODUCTS ${CMAKE_BINARY_DIR}/hifi/codecs.bin
    COMMENT "core B codec images")

# FreeRTOS (ADR 0003; third party: its own flags) and what joins it to the board layer
add_library(tp_freertos STATIC third_party/freertos/tasks.c third_party/freertos/queue.c third_party/freertos/list.c
    third_party/freertos/portable/GCC/ARM_CM3/port.c)
target_include_directories(tp_freertos SYSTEM PUBLIC third_party/freertos/include third_party/freertos/portable/GCC/ARM_CM3 config)
target_compile_options(tp_freertos PRIVATE -Os -g -w)
add_library(rtos STATIC rtos/rtos.c)
target_include_directories(rtos PUBLIC rtos)
target_link_libraries(rtos PUBLIC tp_freertos kern PRIVATE ap30_warn)

ap30_app(rtostest apps/main.ld apps/rtostest/main.c)
target_link_libraries(rtostest PRIVATE rtos tp_freertos c_nano gcc)
target_compile_definitions(rtostest PRIVATE BUILD_ID="${BUILD_ID}")
ap30_pack(pack_rtostest main=rtostest)

ap30_app(hifitest apps/main.ld apps/hifitest/main.c)
target_link_libraries(hifitest PRIVATE svc)
target_compile_definitions(hifitest PRIVATE BUILD_ID="${BUILD_ID}")
ap30_pack(pack_hifitest main=hifitest CODECS)

set(PLAY_TRACK 0 CACHE STRING "playtest: index of the track in the library's table")
set(PLAY_SECONDS 8 CACHE STRING "playtest: how long to play")
option(PLAY_SWEEP "playtest: tracks of several kinds and rates instead of one" OFF)
ap30_app(playtest apps/main.ld apps/playtest/main.c)
target_link_libraries(playtest PRIVATE svc)
target_compile_definitions(playtest PRIVATE BUILD_ID="${BUILD_ID}" PLAY_TRACK=${PLAY_TRACK} PLAY_SECONDS=${PLAY_SECONDS}
    PLAY_SWEEP=$<BOOL:${PLAY_SWEEP}>)
ap30_pack(pack_playtest main=playtest CODECS)

ap30_app(dacid apps/main.ld apps/dacid/main.c)
target_compile_definitions(dacid PRIVATE BUILD_ID="${BUILD_ID}")
ap30_pack(pack_dacid main=dacid)

# PLAYER_EQ: core A's part (svc/player.c gives each track its chain; the design needs the
# mathematics library in whatever plays)
if(PLAYER_EQ)
    target_compile_definitions(svc PRIVATE PLAYER_EQ)
    target_compile_definitions(player PRIVATE PLAYER_EQ)
    target_link_libraries(playtest PRIVATE m c_nano gcc)
endif()
