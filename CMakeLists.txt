cmake_minimum_required(VERSION 3.20)
project(liblink64 C CXX)
set(CMAKE_CXX_STANDARD 20)
# liblink64 is built with clang (clang-cl on Windows): the recompiled code relies on its float semantics.
set(CMAKE_C_STANDARD 11)

file(GLOB LINK64_GEN gen/funcs_*.c)
if(NOT LINK64_GEN)
  message(FATAL_ERROR "gen/ is empty: run  python tools/gen_recomp.py recomp/RecompiledFuncs gen  first")
endif()

add_library(link64_gen OBJECT ${LINK64_GEN} gen/link64_sections.c)
target_include_directories(link64_gen PRIVATE third_party gen src)
target_compile_options(link64_gen PRIVATE -fno-strict-aliasing -Wno-everything)

file(GLOB LINK64_SRC src/*.c)
add_library(link64 SHARED ${LINK64_SRC} src/rsp/link64_rsp.cpp src/rsp/aspMain.cpp $<TARGET_OBJECTS:link64_gen>)
target_include_directories(link64 PRIVATE third_party gen src third_party/librecomp_inc PUBLIC include)
target_compile_definitions(link64 PRIVATE LIBLINK64_BUILD)
target_compile_options(link64 PRIVATE -fno-strict-aliasing -Wno-unused-variable -msse4.1)

file(GLOB LINK64_TESTS tests/*.c)
foreach(t ${LINK64_TESTS})
  get_filename_component(n ${t} NAME_WE)
  add_executable(${n} ${t})
  target_link_libraries(${n} link64)
endforeach()

# The state maker boots the game from your ROM and saves link64-state.bin (see tools/statemaker).
add_executable(link_statemaker tools/statemaker/link_statemaker.c tools/statemaker/sm_main.c
               tools/statemaker/sm_runtime.c tools/statemaker/sm_sha1.c $<TARGET_OBJECTS:link64_gen>)
target_include_directories(link_statemaker PRIVATE third_party gen src tools/statemaker)
target_compile_options(link_statemaker PRIVATE -fno-strict-aliasing -Wno-everything)
