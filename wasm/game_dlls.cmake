# Game DLLs built from their .vpc projects, each prelinked into one object with
# private symbols so same-named classes in different DLLs stay separate.

find_package(Python3 REQUIRED COMPONENTS Interpreter)

function(vpc_sources OUT VPC)
    execute_process(
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/wasm/vpc_sources.py ${ARGN} ${CMAKE_SOURCE_DIR}/${VPC}
        OUTPUT_VARIABLE files OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    string(REPLACE "\n" ";" files "${files}")
    set(${OUT} "${files}" PARENT_SCOPE)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/${VPC} ${CMAKE_SOURCE_DIR}/wasm/vpc_sources.py)
endfunction()

function(vpc_nut_headers VPC DIR)
    vpc_sources(nuts ${VPC} --nut)
    foreach(nut ${nuts})
        get_filename_component(name ${nut} NAME_WE)
        file(READ ${CMAKE_SOURCE_DIR}/${nut} hex HEX)
        string(REGEX REPLACE "(..)" "0x\\1," bytes "${hex}")
        file(CONFIGURE OUTPUT ${DIR}/${name}_nut.h CONTENT "static unsigned char g_Script_${name}[] = { ${bytes}0x00 };\n" @ONLY)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/${nut})
    endforeach()
endfunction()

function(vpc_library NAME VPC)
    vpc_sources(files ${VPC})
    add_library(${NAME} STATIC EXCLUDE_FROM_ALL ${files})
    target_link_libraries(${NAME} PUBLIC source_common source_client_gl)
endfunction()

vpc_library(particles particles/particles.vpc)
target_compile_definitions(particles PRIVATE USE_BLOBULATOR)
vpc_library(blobulator blobulator/blobulator.vpc)
target_compile_definitions(blobulator PRIVATE BLOBULATOR_LIB)
target_compile_options(blobulator PRIVATE "SHELL:-include tier0/platform.h")
vpc_library(bonesetup bonesetup/bonesetup.vpc)
vpc_library(choreoobjects choreoobjects/choreoobjects.vpc)
target_include_directories(choreoobjects PRIVATE game/shared utils/common)
vpc_library(meshutils meshutils/meshutils.vpc)
target_include_directories(meshutils PRIVATE public/meshutils)
vpc_library(matsys_controls vgui2/matsys_controls/matsys_controls.vpc)
vpc_library(raytrace raytrace/raytrace.vpc)
target_include_directories(raytrace PRIVATE utils/common)

function(prelinked_dll NAME)
    cmake_parse_arguments(A "" "OBJECTS" "LIBS" ${ARGN})
    set(libs)
    foreach(lib ${A_LIBS})
        list(APPEND libs $<TARGET_FILE:${lib}>)
    endforeach()
    set(obj ${CMAKE_BINARY_DIR}/${NAME}_dll.o)
    set(rsp ${CMAKE_BINARY_DIR}/${NAME}_dll.rsp)
    file(GENERATE OUTPUT ${rsp} CONTENT "$<JOIN:$<TARGET_OBJECTS:${A_OBJECTS}>,\n>\n$<JOIN:${libs},\n>\n")
    get_filename_component(emroot ${CMAKE_CXX_COMPILER} REALPATH)
    get_filename_component(emroot ${emroot} DIRECTORY)
    find_program(WASM_LD wasm-ld HINTS ${emroot}/llvm/bin ${emroot}/libexec/llvm/bin ${emroot}/../llvm/bin ${emroot}/../bin REQUIRED)
    add_custom_command(OUTPUT ${obj}
        COMMAND ${WASM_LD} -r --allow-multiple-definition -o ${obj}.tmp @${rsp}
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/wasm/privatize_symbols.py ${obj}.tmp ${obj} CreateInterface=${NAME}_CreateInterface
        COMMAND ${CMAKE_COMMAND} -E rm ${obj}.tmp
        DEPENDS $<TARGET_OBJECTS:${A_OBJECTS}> ${A_LIBS} ${CMAKE_SOURCE_DIR}/wasm/privatize_symbols.py ${rsp}
        COMMAND_EXPAND_LISTS VERBATIM)
    add_custom_target(${NAME}_dll_obj DEPENDS ${obj})
    add_library(${NAME}_dll INTERFACE)
    add_dependencies(${NAME}_dll ${NAME}_dll_obj)
    target_link_libraries(${NAME}_dll INTERFACE ${obj})
endfunction()

vpc_sources(SERVER_FILES game/server/server_portal2.vpc)
vpc_nut_headers(game/server/server_portal2.vpc ${CMAKE_BINARY_DIR}/generated/server)
add_library(server_objs OBJECT EXCLUDE_FROM_ALL ${SERVER_FILES} wasm/response_rules.cpp)
target_include_directories(server_objs PRIVATE
    game/server game/shared utils/common ${CMAKE_BINARY_DIR}/generated/server
    game/shared/portal game/server/hl2 game/server/episodic game/shared/multiplayer game/shared/hl2
    game/server/portal game/shared/episodic game/shared/portal2 game/server/portal2 public/meshutils)
target_compile_definitions(server_objs PRIVATE
    GAME_DLL VECTOR VERSION_SAFE_STEAM_API_INTERFACES PROTECTED_THINGS_ENABLE
    PORTAL PORTAL2 PORTAL2_PUZZLEMAKER USES_SAVERESTORE)
target_link_libraries(server_objs PRIVATE source_common source_client_gl)
prelinked_dll(server OBJECTS server_objs LIBS
    bitmap blobulator bonesetup choreoobjects dmxloader mathlib particles tier2 tier3 vgui_controls meshutils interfaces tier1)

vpc_sources(CLIENT_FILES game/client/client_portal2.vpc)
list(FILTER CLIENT_FILES EXCLUDE REGEX "in_steamcontroller")
vpc_nut_headers(game/client/client_portal2.vpc ${CMAKE_BINARY_DIR}/generated/client)
set(STEAM_NULL ${CMAKE_BINARY_DIR}/generated/client/null_steam.h)
set(PUZZLEMAKER_NULL ${CMAKE_BINARY_DIR}/generated/client/null_puzzlemaker.h)
set(STEAM_INTERFACES)
foreach(entry client:ISteamClient user:ISteamUser friends:ISteamFriends utils:ISteamUtils
        matchmaking:ISteamMatchmaking matchmaking:ISteamMatchmakingServers userstats:ISteamUserStats
        apps:ISteamApps networking:ISteamNetworking gameserver:ISteamGameServer remotestorage:ISteamRemoteStorage)
    list(APPEND STEAM_INTERFACES ${CMAKE_SOURCE_DIR}/public/steam/isteam${entry})
endforeach()
string(REGEX REPLACE "(isteam[a-z]+):" "\\1.h:" STEAM_INTERFACES "${STEAM_INTERFACES}")
add_custom_command(OUTPUT ${STEAM_NULL} ${PUZZLEMAKER_NULL}
    COMMAND python3 ${CMAKE_SOURCE_DIR}/wasm/null_interfaces.py ${STEAM_NULL} ${STEAM_INTERFACES}
    COMMAND python3 ${CMAKE_SOURCE_DIR}/wasm/null_interfaces.py ${PUZZLEMAKER_NULL}
        ${CMAKE_SOURCE_DIR}/public/puzzlemaker/puzzlemaker.h:IPuzzleMaker
    DEPENDS wasm/null_interfaces.py VERBATIM)
add_library(steam_local OBJECT EXCLUDE_FROM_ALL wasm/steam_local.cpp ${STEAM_NULL})
target_include_directories(steam_local PRIVATE wasm ${CMAKE_BINARY_DIR}/generated/client)
target_compile_definitions(steam_local PRIVATE VERSION_SAFE_STEAM_API_INTERFACES)
target_compile_options(steam_local PRIVATE "SHELL:-include tier0/platform.h" -UNO_STEAM)
target_link_libraries(steam_local PRIVATE source_common)

add_library(client_objs OBJECT EXCLUDE_FROM_ALL ${CLIENT_FILES} wasm/client_gameui_stub.cpp
    wasm/puzzlemaker.cpp wasm/chamber_export.cpp ${PUZZLEMAKER_NULL})
set_source_files_properties(wasm/puzzlemaker.cpp PROPERTIES COMPILE_OPTIONS "-sUSE_LIBPNG=1")
target_include_directories(client_objs BEFORE PRIVATE wasm/no_gc wasm/jpeg)
target_compile_options(client_objs PRIVATE -sUSE_LIBJPEG=1)
target_include_directories(client_objs PRIVATE wasm
    game/client/hl2 game/client/hl2/elements game/shared/hl2 game/shared/episodic public
    game/shared/multiplayer game/shared/portal game/client/portal game/client/portal2 game/client/portal/vgui
    game/client game/shared game/client/game_controls ${CMAKE_BINARY_DIR}/generated/client
    public/meshutils game/client/portal2/gameui game/shared/portal2 vgui2/include)
target_compile_definitions(client_objs PRIVATE
    NO_STRING_T CLIENT_DLL GAMEUI_EXPORTS VECTOR VERSION_SAFE_STEAM_API_INTERFACES PROTECTED_THINGS_ENABLE
    PORTAL PORTAL2 PORTAL2_PUZZLEMAKER NO_STEAM_GAMECOORDINATOR)
target_compile_options(client_objs PRIVATE "SHELL:-include tier0/platform.h" -UNO_STEAM)
target_link_libraries(client_objs PRIVATE source_common source_client_gl)
prelinked_dll(client OBJECTS client_objs LIBS
    bitmap blobulator bonesetup choreoobjects dmxloader mathlib matsys_controls particles raytrace tier2 tier3
    vgui_controls videocfg vtf meshutils vpklib interfaces tier1)

vpc_sources(MATCHMAKING_FILES matchmaking/matchmaking_portal2.vpc)
vpc_sources(MATCHMAKING_BASE_FILES matchmaking/matchmaking_base.vpc)
add_library(matchmaking_objs OBJECT EXCLUDE_FROM_ALL ${MATCHMAKING_FILES} ${MATCHMAKING_BASE_FILES})
target_include_directories(matchmaking_objs PRIVATE matchmaking matchmaking/portal2
    common common/xlast_portal2 gcsdk/steamextra game/shared)
target_compile_definitions(matchmaking_objs PRIVATE 
    MATCHMAKING_DLL PORTAL2 VECTOR VERSION_SAFE_STEAM_API_INTERFACES NO_STEAM_GAMECOORDINATOR)
target_compile_options(matchmaking_objs PRIVATE -UNO_STEAM)
target_link_libraries(matchmaking_objs PRIVATE source_common source_client_gl)
prelinked_dll(matchmaking OBJECTS matchmaking_objs LIBS mathlib tier2 tier3 interfaces tier1)

# sheetsimulator's inlined loops crash clang's wasm vector lowering
set_source_files_properties(${CMAKE_SOURCE_DIR}/game/shared/sheetsimulator.cpp PROPERTIES
    COMPILE_OPTIONS "-fno-vectorize;-fno-slp-vectorize")

set(VJOLT ${CMAKE_SOURCE_DIR}/thirdparty/vphysics-jolt)
file(GLOB_RECURSE JOLT_FILES ${VJOLT}/joltphysics/Jolt/*.cpp)
file(GLOB VJOLT_FILES ${VJOLT}/vphysics_jolt/*.cpp)
add_library(vphysics_objs OBJECT EXCLUDE_FROM_ALL ${JOLT_FILES} ${VJOLT_FILES}
    public/collisionutils.cpp public/filesystem_helpers.cpp)
set_target_properties(vphysics_objs PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_include_directories(vphysics_objs PRIVATE ${VJOLT}/joltphysics ${VJOLT}/vphysics_jolt)
target_compile_definitions(vphysics_objs PRIVATE GAME_PORTAL2 JPH_DISABLE_CUSTOM_ALLOCATOR JPH_DEBUG_RENDERER)
target_compile_options(vphysics_objs PRIVATE -msse4.1 -msse4.2 "SHELL:-include type_traits")
target_link_libraries(vphysics_objs PRIVATE source_common)
prelinked_dll(vphysics OBJECTS vphysics_objs LIBS mathlib tier2 interfaces tier1)
