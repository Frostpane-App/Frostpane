cmake_minimum_required(VERSION 3.24)
project(Frostpane VERSION 0.1.0 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
if(NOT MINGW)
  message(FATAL_ERROR "Frostpane can be built only with MinGW-w64 (MSYS2) for now.")
endif()
add_compile_definitions(UNICODE _UNICODE WINVER=0x0A00 _WIN32_WINNT=0x0A00)
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wall> $<$<COMPILE_LANGUAGE:CXX>:-Wextra>)
set(LUA_DLL ${CMAKE_SOURCE_DIR}/lib/lua/lua55.dll)

# Frostpane.Core.dll: plugin format, installation, Lua
add_library(core SHARED src/Core/text.cpp src/Core/format.cpp src/Core/script.cpp src/Core/manager.cpp src/Core/theme.cpp src/Core/apps.cpp src/Core/files.cpp src/Core/status.cpp src/Core/settings.cpp src/Core/lists.cpp src/Core/online.cpp discord/rpc.cpp)
target_include_directories(core PUBLIC include)
target_link_libraries(core PRIVATE ${LUA_DLL} shell32 shlwapi runtimeobject bcrypt ole32 oleaut32 uuid dwmapi advapi32 gdi32 powrprof winspool wlanapi wscapi bluetoothapis dxva2 iphlpapi ws2_32 version)
set_target_properties(core PROPERTIES PREFIX "" OUTPUT_NAME Frostpane.Core)

# Frostpane.dll: store window and widgets
add_library(app SHARED src/App/store.cpp src/App/wallpaper.cpp src/App/widget.cpp src/App/images.cpp src/App/glass.cpp src/App/taskbar.cpp src/App/fileops.cpp src/App/github.cpp)
target_link_libraries(app PRIVATE core gdiplus dwmapi shell32 ole32 uuid advapi32 powrprof winhttp shlwapi)
set_target_properties(app PROPERTIES PREFIX "" OUTPUT_NAME Frostpane)

# The application id from discord.com/developers; without it the switch for Discord is grey
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS discord/app_id.txt)
file(STRINGS discord/app_id.txt DISCORD_ID LIMIT_COUNT 1)
if(DISCORD_ID AND NOT DISCORD_ID MATCHES "^[0-9]+$")
  message(FATAL_ERROR "discord/app_id.txt: expected only a number (Application ID)")
endif()
target_compile_definitions(app PRIVATE FROSTPANE_DISCORD_ID="${DISCORD_ID}")

# Frostpane.exe: only starts Frostpane.dll
add_executable(launcher WIN32 src/main.cpp src/frostpane.rc)
target_include_directories(launcher PRIVATE include)
target_link_options(launcher PRIVATE -municode)
target_link_libraries(launcher PRIVATE app)
set_target_properties(launcher PROPERTIES OUTPUT_NAME Frostpane)

# Uninstall.exe: no DLLs of its own, it deletes them
add_executable(uninstall WIN32 src/Uninstall/uninstall.cpp src/Core/text.cpp src/Uninstall/uninstall.rc)
target_include_directories(uninstall PRIVATE include)
target_link_options(uninstall PRIVATE -municode -static)
target_link_libraries(uninstall PRIVATE comctl32 shell32 ole32 uuid advapi32)
set_target_properties(uninstall PROPERTIES OUTPUT_NAME Uninstall)

enable_testing()
add_executable(core_tests tests/main.cpp)
target_link_libraries(core_tests PRIVATE core)
add_test(NAME core COMMAND core_tests ${CMAKE_SOURCE_DIR}/example ${CMAKE_SOURCE_DIR}/assets/themes ${CMAKE_SOURCE_DIR}/assets/lang)

# Everything the app needs next to the .exe
cmake_path(GET CMAKE_CXX_COMPILER PARENT_PATH MINGW_BIN)
set(RUNTIME ${LUA_DLL} ${MINGW_BIN}/libstdc++-6.dll ${MINGW_BIN}/libgcc_s_seh-1.dll ${MINGW_BIN}/libwinpthread-1.dll)
file(COPY ${RUNTIME} DESTINATION ${CMAKE_BINARY_DIR}/bin)
install(TARGETS launcher app core uninstall RUNTIME DESTINATION .)
install(FILES ${RUNTIME} DESTINATION .)
install(DIRECTORY assets/themes assets/lang DESTINATION .)
foreach(DIR themes lang)
  add_custom_target(${DIR} ALL COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_BINARY_DIR}/bin/${DIR}
                    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets/${DIR} ${CMAKE_BINARY_DIR}/bin/${DIR})
endforeach()
if(EXISTS ${CMAKE_SOURCE_DIR}/example)
install(DIRECTORY example/ DESTINATION plugins)
add_custom_target(catalog ALL COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_BINARY_DIR}/bin/plugins
                  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/example ${CMAKE_BINARY_DIR}/bin/plugins)
endif()
