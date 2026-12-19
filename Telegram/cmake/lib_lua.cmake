# This file is part of nanoGram, an unofficial Telegram Desktop fork.
#
# For license and copyright information please follow this link:
# https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL

# Lua 5.4.7 (MIT, ThirdParty/lua, vendored from lua.org without the
# standalone interpreter and compiler) runs nanoGram plugins, see
# SourceFiles/nano/nano_plugins.cpp and docs/PLUGINS.md.

add_library(lib_lua STATIC)
init_target(lib_lua "(external)")

add_library(nanogram::lib_lua ALIAS lib_lua)

set(lua_loc ${third_party_loc}/lua)

file(GLOB lua_sources ${lua_loc}/*.c)
target_sources(lib_lua PRIVATE ${lua_sources})
target_include_directories(lib_lua PUBLIC ${lua_loc})
set_target_properties(lib_lua PROPERTIES LINKER_LANGUAGE C)

if (MSVC)
    target_compile_options(lib_lua PRIVATE /W0 /WX- /TC)
else()
    target_compile_options(lib_lua PRIVATE -w)
    target_compile_definitions(lib_lua PRIVATE LUA_USE_POSIX)
endif()
