cmake_minimum_required(VERSION 3.20)
project(luacousma VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(LCM_DIST_DIR ${CMAKE_BINARY_DIR}/dist)

# Keep the build machine's folders out of the binaries (assert messages embed __FILE__).
add_compile_options(-ffile-prefix-map=${CMAKE_SOURCE_DIR}/=)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(LCM_BUILD_TESTS   "Build tests" ON)
option(LCM_BUILD_BIZHAWK "Build the BizHawk variant (imports from BizHawk's lua54.dll)" ON)
option(LCM_BUILD_GENERIC "Build the generic variant (links system Lua 5.4)" ON)

if(LCM_BUILD_TESTS)
  enable_testing()
endif()

# ---- Lua 5.4.7: embedded in the mGBA variant; also the mGBA-like test host ----
set(LUA547_DIR ${PROJECT_SOURCE_DIR}/third_party/lua-5.4.7/src)
set(LUA547_CORE_NAMES lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject
    lopcodes lparser lstate lstring ltable ltm lundump lvm lzio lauxlib)
set(LUA547_LIB_NAMES lbaselib lcorolib ldblib liolib lmathlib loadlib loslib lstrlib
    ltablib lutf8lib linit)
list(TRANSFORM LUA547_CORE_NAMES PREPEND ${LUA547_DIR}/ OUTPUT_VARIABLE LUA547_CORE_SRC)
list(TRANSFORM LUA547_CORE_SRC APPEND .c)
list(TRANSFORM LUA547_LIB_NAMES PREPEND ${LUA547_DIR}/ OUTPUT_VARIABLE LUA547_LIB_SRC)
list(TRANSFORM LUA547_LIB_SRC APPEND .c)

add_library(lua547_core STATIC ${LUA547_CORE_SRC})
target_include_directories(lua547_core PUBLIC ${LUA547_DIR})
add_library(lua547_libs STATIC ${LUA547_LIB_SRC})
target_link_libraries(lua547_libs PUBLIC lua547_core)

# Stand-in for mGBA: Lua 5.4.7 linked statically into an exe that exports nothing.
add_executable(lua_static ${LUA547_DIR}/lua.c)
target_link_libraries(lua_static PRIVATE lua547_libs)
target_link_options(lua_static PRIVATE -static-libgcc)

# ---- engine (no Lua) ----
add_library(lcm_engine STATIC
  engine/lcm_util.c
  engine/lcm_looptags.c
  engine/lcm_engine.c
  engine/lcm_audio_impl.c)
target_include_directories(lcm_engine PUBLIC
  ${PROJECT_SOURCE_DIR}/engine
  ${PROJECT_SOURCE_DIR}/third_party/miniaudio
  ${PROJECT_SOURCE_DIR}/third_party/stb_vorbis)
set_source_files_properties(engine/lcm_audio_impl.c PROPERTIES COMPILE_OPTIONS "-w")
if(NOT WIN32)
  target_link_libraries(lcm_engine PUBLIC m dl pthread)
endif()

if(LCM_BUILD_TESTS)
  set(LCM_FIXTURES ${PROJECT_SOURCE_DIR}/tests/fixtures)
  add_executable(test_looptags tests/engine/test_looptags.c)
  target_include_directories(test_looptags PRIVATE tests/engine)
  target_link_libraries(test_looptags PRIVATE lcm_engine)
  add_test(NAME engine.looptags COMMAND test_looptags ${LCM_FIXTURES})
  add_executable(test_engine tests/engine/test_engine.c)
  target_include_directories(test_engine PRIVATE tests/engine)
  target_link_libraries(test_engine PRIVATE lcm_engine)
  add_test(NAME engine.core COMMAND test_engine ${LCM_FIXTURES} WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endif()

# ---- Lua module variants (all named luacousma.dll) ----
function(lcm_add_module target variant)
  add_library(${target} SHARED lua/lcm_lua.c)
  set_target_properties(${target} PROPERTIES
    OUTPUT_NAME luacousma PREFIX ""
    RUNTIME_OUTPUT_DIRECTORY ${LCM_DIST_DIR}/${variant}
    LIBRARY_OUTPUT_DIRECTORY ${LCM_DIST_DIR}/${variant}
    ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/implib/${variant}
    C_VISIBILITY_PRESET hidden)
  target_compile_definitions(${target} PRIVATE LCM_VARIANT="${variant}")
  target_link_libraries(${target} PRIVATE lcm_engine)
  target_link_options(${target} PRIVATE -static-libgcc $<$<CONFIG:Release,MinSizeRel>:-s>)
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md ${LCM_DIST_DIR}/${variant}/THIRD_PARTY_NOTICES.md)
endfunction()

lcm_add_module(luacousma-mgba mgba)
target_link_libraries(luacousma-mgba PRIVATE lua547_core)
target_compile_definitions(luacousma-mgba PRIVATE LCM_LUA_EMBEDDED)

if(LCM_BUILD_BIZHAWK)
  set(LCM_BIZHAWK_DIR ${PROJECT_SOURCE_DIR}/third_party/bizhawk-lua-5.4.4)
  lcm_add_module(luacousma-bizhawk bizhawk)
  target_include_directories(luacousma-bizhawk PRIVATE ${LCM_BIZHAWK_DIR}/include)
  # Import library generated from the export list; BizHawk's lua54.dll itself is not part of the repo.
  find_program(LCM_DLLTOOL dlltool REQUIRED)
  set(LCM_BIZHAWK_IMPLIB ${CMAKE_BINARY_DIR}/liblua54_bizhawk.dll.a)
  add_custom_command(OUTPUT ${LCM_BIZHAWK_IMPLIB}
    COMMAND ${LCM_DLLTOOL} -d ${LCM_BIZHAWK_DIR}/lua54.def -D lua54.dll -l ${LCM_BIZHAWK_IMPLIB}
    DEPENDS ${LCM_BIZHAWK_DIR}/lua54.def
    COMMENT "Generating BizHawk lua54 import library")
  add_custom_target(lua54_bizhawk_implib DEPENDS ${LCM_BIZHAWK_IMPLIB})
  add_dependencies(luacousma-bizhawk lua54_bizhawk_implib)
  target_link_libraries(luacousma-bizhawk PRIVATE ${LCM_BIZHAWK_IMPLIB})
endif()

if(LCM_BUILD_GENERIC)
  # Prefer a versioned lua5.4/ header dir: MSYS2 can have Lua 5.5 (package "lua") in include/ at the same time.
  find_path(LCM_SYSLUA_ROOT NAMES lua5.4/lua.h)
  if(LCM_SYSLUA_ROOT)
    set(LCM_SYSLUA_INCLUDE ${LCM_SYSLUA_ROOT}/lua5.4)
  else()
    find_path(LCM_SYSLUA_INCLUDE lua.h)
  endif()
  find_library(LCM_SYSLUA_LIB NAMES lua5.4 lua54 NAMES_PER_DIR)
  find_program(LCM_SYSLUA_EXE NAMES lua5.4 lua54 NAMES_PER_DIR)
  set(LCM_SYSLUA_OK FALSE)
  if(LCM_SYSLUA_INCLUDE AND LCM_SYSLUA_LIB)
    file(STRINGS ${LCM_SYSLUA_INCLUDE}/lua.h _ver REGEX "#define LUA_VERSION_NUM[ \t]+504")
    if(_ver)
      set(LCM_SYSLUA_OK TRUE)
    endif()
  endif()
  if(LCM_SYSLUA_OK)
    lcm_add_module(luacousma-generic generic)
    target_include_directories(luacousma-generic PRIVATE ${LCM_SYSLUA_INCLUDE})
    target_link_libraries(luacousma-generic PRIVATE ${LCM_SYSLUA_LIB})
  else()
    message(WARNING "System Lua 5.4 not found; luacousma-generic is skipped")
  endif()
endif()

if(LCM_BUILD_TESTS)
  find_program(LCM_OBJDUMP objdump REQUIRED)
  add_test(NAME lua.api.mgba COMMAND lua_static ${PROJECT_SOURCE_DIR}/tests/lua/test_api.lua ${LCM_FIXTURES})
  set_tests_properties(lua.api.mgba PROPERTIES ENVIRONMENT "LUA_CPATH_5_4=${LCM_DIST_DIR}/mgba/?.dll")
  add_test(NAME lua.unload.mgba COMMAND lua_static ${PROJECT_SOURCE_DIR}/tests/lua/test_unload.lua ${LCM_FIXTURES})
  set_tests_properties(lua.unload.mgba PROPERTIES ENVIRONMENT "LUA_CPATH_5_4=${LCM_DIST_DIR}/mgba/?.dll" TIMEOUT 30)
  add_test(NAME dll.mgba COMMAND ${CMAKE_COMMAND} -DOBJDUMP=${LCM_OBJDUMP}
    -DDLL=${LCM_DIST_DIR}/mgba/luacousma.dll -DALLOWED=KERNEL32.dll,msvcrt.dll
    -P ${PROJECT_SOURCE_DIR}/tests/check_dll.cmake)
  if(TARGET luacousma-bizhawk)
    add_test(NAME dll.bizhawk COMMAND ${CMAKE_COMMAND} -DOBJDUMP=${LCM_OBJDUMP}
      -DDLL=${LCM_DIST_DIR}/bizhawk/luacousma.dll -DALLOWED=KERNEL32.dll,msvcrt.dll,lua54.dll
      -P ${PROJECT_SOURCE_DIR}/tests/check_dll.cmake)
  endif()
  if(TARGET luacousma-generic AND LCM_SYSLUA_EXE)
    add_test(NAME lua.api.generic COMMAND ${LCM_SYSLUA_EXE} ${PROJECT_SOURCE_DIR}/tests/lua/test_api.lua ${LCM_FIXTURES})
    set_tests_properties(lua.api.generic PROPERTIES ENVIRONMENT "LUA_CPATH_5_4=${LCM_DIST_DIR}/generic/?.dll")
    add_test(NAME lua.unload.generic COMMAND ${LCM_SYSLUA_EXE} ${PROJECT_SOURCE_DIR}/tests/lua/test_unload.lua ${LCM_FIXTURES})
    set_tests_properties(lua.unload.generic PROPERTIES ENVIRONMENT "LUA_CPATH_5_4=${LCM_DIST_DIR}/generic/?.dll" TIMEOUT 30)
    add_test(NAME dll.generic COMMAND ${CMAKE_COMMAND} -DOBJDUMP=${LCM_OBJDUMP}
      -DDLL=${LCM_DIST_DIR}/generic/luacousma.dll -DALLOWED=KERNEL32.dll,msvcrt.dll,lua54.dll
      -P ${PROJECT_SOURCE_DIR}/tests/check_dll.cmake)
  endif()
endif()

# ---- shipped self-test: verifies an embedded Lua 5.4.7 core works on the host's Lua state ----
add_library(lcm_selftest_dualvm SHARED tests/selftest/dualvm.c)
set_target_properties(lcm_selftest_dualvm PROPERTIES
  OUTPUT_NAME dualvm PREFIX ""
  RUNTIME_OUTPUT_DIRECTORY ${LCM_DIST_DIR}/mgba/selftest)
target_link_libraries(lcm_selftest_dualvm PRIVATE lua547_core)
target_link_options(lcm_selftest_dualvm PRIVATE -static-libgcc $<$<CONFIG:Release,MinSizeRel>:-s>)
configure_file(tests/selftest/test_dualvm.lua ${LCM_DIST_DIR}/mgba/selftest/test_dualvm.lua COPYONLY)
configure_file(THIRD_PARTY_NOTICES.md ${LCM_DIST_DIR}/mgba/selftest/THIRD_PARTY_NOTICES.md COPYONLY)
if(LCM_BUILD_TESTS)
  # Run from a copy outside dist/: the script writes dualvm_result.txt next to itself, and that must not
  # end up in the shipped folder.
  set(LCM_SELFTEST_RUN_DIR ${CMAKE_BINARY_DIR}/selftest_run)
  configure_file(tests/selftest/test_dualvm.lua ${LCM_SELFTEST_RUN_DIR}/test_dualvm.lua COPYONLY)
  add_custom_command(TARGET lcm_selftest_dualvm POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:lcm_selftest_dualvm> ${LCM_SELFTEST_RUN_DIR}/dualvm.dll)
  add_test(NAME selftest.dualvm COMMAND lua_static ${LCM_SELFTEST_RUN_DIR}/test_dualvm.lua)
  set_tests_properties(selftest.dualvm PROPERTIES PASS_REGULAR_EXPRESSION "ALL PASSED" FAIL_REGULAR_EXPRESSION "FAIL")
endif()
