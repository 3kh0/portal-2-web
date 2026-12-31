vpc_library(fgdlib fgdlib/fgdlib.vpc)
target_include_directories(fgdlib PRIVATE utils/common)

function(map_tool NAME VPC)
    vpc_sources(files ${VPC})
    list(FILTER files EXCLUDE REGEX "filesystem/linux_support")
    add_executable(${NAME} EXCLUDE_FROM_ALL ${files} wasm/map_tools.cpp)
    target_include_directories(${NAME} PRIVATE utils/common utils/vmpi wasm)
    target_compile_definitions(${NAME} PRIVATE MACRO_MATHLIB PROTECTED_THINGS_DISABLE)
    target_link_libraries(${NAME} PRIVATE
        $<LINK_LIBRARY:WHOLE_ARCHIVE,filesystem_stdio>
        $<LINK_LIBRARY:WHOLE_ARCHIVE,vstdlib>
        ${ARGN} raytrace bitmap vtf dmxloader bzip2 lzma tier3 tier2 vpklib interfaces mathlib tier1 tier0 vphysics_dll source_common)
    set_target_properties(${NAME} PROPERTIES SUFFIX ".js" LINK_FLAGS
        "-g0 -O2 --profiling-funcs --pre-js ${CMAKE_SOURCE_DIR}/wasm/webkit_wait.js -pthread -lnodefs.js -sINITIAL_MEMORY=268435456 -sALLOW_MEMORY_GROWTH=1 -sMAXIMUM_MEMORY=2147483648 -sSTACK_SIZE=8388608 -sDEFAULT_PTHREAD_STACK_SIZE=2097152 -sPTHREAD_POOL_SIZE=10 -sPROXY_TO_PTHREAD=1 -sEXPORTED_FUNCTIONS=['_main','_malloc'] -sEXIT_RUNTIME=1 -sEXPORTED_RUNTIME_METHODS=['FS','NODEFS','callMain'] -sINVOKE_RUN=0 -sMODULARIZE=1 -sEXPORT_NAME=p2tool -Wl,--allow-multiple-definition")
endfunction()

map_tool(p2vbsp utils/vbsp/vbsp.vpc
    $<LINK_LIBRARY:WHOLE_ARCHIVE,materialsystem> $<LINK_LIBRARY:WHOLE_ARCHIVE,shaderapiempty> $<LINK_LIBRARY:WHOLE_ARCHIVE,stdshader_dx9> shaderlib fgdlib)
map_tool(p2vvis utils/vvis/vvis_dll.vpc)
map_tool(p2vrad utils/vrad/vrad_dll.vpc
    $<LINK_LIBRARY:WHOLE_ARCHIVE,materialsystem> $<LINK_LIBRARY:WHOLE_ARCHIVE,shaderapiempty> $<LINK_LIBRARY:WHOLE_ARCHIVE,stdshader_dx9> shaderlib)
target_compile_definitions(p2vrad PRIVATE MAP_TOOL_VRAD)

add_executable(p2export EXCLUDE_FROM_ALL wasm/chamber_export.cpp wasm/chamber_export_main.cpp)
target_link_libraries(p2export PRIVATE $<LINK_LIBRARY:WHOLE_ARCHIVE,vstdlib> interfaces mathlib tier1 tier0 source_common)
set_target_properties(p2export PROPERTIES SUFFIX ".js" LINK_FLAGS
    "-O2 --profiling-funcs -pthread -lnodefs.js -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=2097152 -sEXIT_RUNTIME=1 -sEXPORTED_RUNTIME_METHODS=['FS','NODEFS','callMain'] -sINVOKE_RUN=0 -sMODULARIZE=1 -sEXPORT_NAME=p2tool -Wl,--allow-multiple-definition")
