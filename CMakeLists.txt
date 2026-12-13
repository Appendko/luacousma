cmake_minimum_required(VERSION 3.20)
project(luacousma VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(LCM_DIST_DIR ${CMAKE_BINARY_DIR}/dist)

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
