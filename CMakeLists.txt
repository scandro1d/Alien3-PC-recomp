cmake_minimum_required(VERSION 3.20)
project(Alien3Recomp C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(SDL2_DIR_ROOT ${CMAKE_SOURCE_DIR}/third_party/SDL2)
set(GEN_DIR ${CMAKE_SOURCE_DIR}/gen CACHE PATH "Directory with recompiled sources")
file(GLOB GEN_SRC CONFIGURE_DEPENDS ${GEN_DIR}/a3_gen_*.c)
list(APPEND GEN_SRC ${GEN_DIR}/a3_table.c)

if(MSVC)
  # generated code is large and warning-heavy by nature
  set(GEN_FLAGS /W0 -Wno-everything)
  add_compile_options(/utf-8 -Wno-unused-parameter -Wno-sign-compare -D_CRT_SECURE_NO_WARNINGS)
endif()

set(SNES_SRC
  src/snes/apu.c src/snes/cart.c src/snes/cpu.c src/snes/dma.c src/snes/dsp.c src/snes/input.c
  src/snes/ppu.c src/snes/snes.c src/snes/snes_other.c src/snes/spc.c src/snes/statehandler.c)

# ---------------------------------------------------------------- self-test
add_executable(a3_selftest src/selftest.c src/snes/cpu.c src/snes/statehandler.c ${GEN_SRC})
target_include_directories(a3_selftest PRIVATE src)
target_compile_definitions(a3_selftest PRIVATE A3_SELFTEST=1)
set_source_files_properties(${GEN_SRC} TARGET_DIRECTORY a3_selftest PROPERTIES COMPILE_OPTIONS "${GEN_FLAGS}")

# ---------------------------------------------------------------- game
if(EXISTS ${CMAKE_SOURCE_DIR}/src/main.c)
  add_library(a3_gen STATIC ${GEN_SRC})
  target_include_directories(a3_gen PRIVATE src)
  target_compile_options(a3_gen PRIVATE ${GEN_FLAGS})

  add_executable(Alien3 WIN32
    src/main.c src/rt.c src/config.c src/menu.c src/video.c src/viewer.c src/input_map.c
    ${SNES_SRC} src/app.rc)
  target_include_directories(Alien3 PRIVATE src ${SDL2_DIR_ROOT}/include)
  target_link_libraries(Alien3 PRIVATE a3_gen
    ${SDL2_DIR_ROOT}/lib/x64/SDL2.lib ${SDL2_DIR_ROOT}/lib/x64/SDL2main.lib opengl32 shell32 comdlg32 ole32 windowscodecs uuid)
  add_custom_command(TARGET Alien3 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SDL2_DIR_ROOT}/lib/x64/SDL2.dll $<TARGET_FILE_DIR:Alien3>)
endif()
