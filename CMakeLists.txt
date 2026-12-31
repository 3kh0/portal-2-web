cmake_minimum_required(VERSION 3.24)
project(portal2_wasm C CXX)

if(NOT EMSCRIPTEN)
    message(FATAL_ERROR "Configure with emcmake cmake -B build-wasm -G Ninja")
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED OFF)
set(CMAKE_CXX_EXTENSIONS ON)

add_library(source_common INTERFACE)

if(NOT EXISTS ${CMAKE_SOURCE_DIR}/cmakelists.TXT)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(CASE_OVERLAY ${CMAKE_BINARY_DIR}/case_overlay.json)
    execute_process(COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/wasm/case_overlay.py ${CMAKE_SOURCE_DIR} ${CASE_OVERLAY}
        COMMAND_ERROR_IS_FATAL ANY)
    add_compile_options("SHELL:-ivfsoverlay ${CASE_OVERLAY}")
endif()

target_include_directories(source_common INTERFACE
    ${CMAKE_SOURCE_DIR}/common
    ${CMAKE_SOURCE_DIR}/public
    ${CMAKE_SOURCE_DIR}/public/tier0
    ${CMAKE_SOURCE_DIR}/public/tier1
)

target_compile_definitions(source_common INTERFACE
    POSIX
    _POSIX
    LINUX
    _LINUX
    GNUC
    COMPILER_GCC
    PLATFORM_EMSCRIPTEN
    PORTAL2
    NO_STEAM
    _DLL_EXT=.so
    DLL_EXT_STRING=".so"
    STATIC_TIER0
)

target_compile_options(source_common INTERFACE
    -pthread
    -msimd128
    -msse
    -msse2
    -fno-strict-aliasing
    # the engine checks this against null in many places
    -fno-delete-null-pointer-checks
    -fsigned-char
    -Wno-deprecated-declarations
    -Wno-writable-strings
    -Wno-narrowing
    -Wno-c++11-narrowing
    -Wno-register
    -Wno-invalid-offsetof
    -Wno-format-security
    -Wno-parentheses
    -Wno-switch
    -Wno-tautological-compare
    -Wno-undefined-bool-conversion
    -Wno-non-pod-varargs
    -Wno-unknown-pragmas
    -Wno-unknown-warning-option
    -Wno-unused-value
    -Wno-unused-variable
    -Wno-unused-function
    -Wno-reorder
    -Wno-overloaded-virtual
    -Wno-sign-compare
    -Wno-missing-braces
    -Wno-inconsistent-missing-override
    -Wno-return-type-c-linkage
    -Wno-macro-redefined
    -Wno-reserved-user-defined-literal
    -Wno-dynamic-class-memaccess
)

add_library(tier0 STATIC
    tier0/assert_dialog.cpp
    tier0/commandline.cpp
    tier0/cpu.cpp
    tier0/cputopology.cpp
    tier0/cpu_posix.cpp
    tier0/dbg.cpp
    tier0/dynfunction.cpp
    tier0/etwprof.cpp
    tier0/fasttimer.cpp
    tier0/logging.cpp
    tier0/mem.cpp
    tier0/mem_helpers.cpp
    tier0/memdbg.cpp
    tier0/memstd.cpp
    tier0/memvalidate.cpp
    tier0/memvirt.cpp
    tier0/minidump.cpp
    tier0/miniprofiler.cpp
    tier0/platform_independent.cpp
    tier0/platform_posix.cpp
    tier0/platwindow.cpp
    tier0/pme_posix.cpp
    tier0/progressbar.cpp
    tier0/security.cpp
    tier0/stackstats.cpp
    tier0/stacktools.cpp
    tier0/systeminformation.cpp
    tier0/threadtools.cpp
    tier0/tier0_strtools.cpp
    tier0/tslist.cpp
    tier0/vatoms.cpp
    tier0/vprof.cpp
    tier1/pathmatch.cpp
)
target_compile_definitions(tier0 PRIVATE TIER0_DLL_EXPORT CROSS_PLATFORM_VERSION=1)
target_link_libraries(tier0 PUBLIC source_common)

add_library(tier1 STATIC
    tier1/appinstance.cpp
    tier1/bitbuf.cpp
    tier1/byteswap.cpp
    tier1/characterset.cpp
    tier1/checksum_crc.cpp
    tier1/checksum_md5.cpp
    tier1/checksum_sha1.cpp
    tier1/circularbuffer.cpp
    tier1/commandbuffer.cpp
    tier1/convar.cpp
    tier1/datamanager.cpp
    tier1/diff.cpp
    tier1/exprevaluator.cpp
    tier1/generichash.cpp
    tier1/interface.cpp
    tier1/keyvalues.cpp
    tier1/kvpacker.cpp
    tier1/lzmadecoder.cpp
    tier1/lzss.cpp
    tier1/memoverride_dummy.cpp
    tier1/mempool.cpp
    tier1/memstack.cpp
    tier1/miniprofiler_hash.cpp
    tier1/netadr.cpp
    tier1/newbitbuf.cpp
    tier1/rangecheckedvar.cpp
    tier1/splitstring.cpp
    tier1/stringpool.cpp
    tier1/strtools.cpp
    tier1/tier1.cpp
    tier1/tier1_logging.cpp
    tier1/timeutils.cpp
    tier1/uniqueid.cpp
    tier1/utlbuffer.cpp
    tier1/utlbufferutil.cpp
    tier1/utlsoacontainer.cpp
    tier1/utlstring.cpp
    tier1/utlstringtoken.cpp
    tier1/utlsymbol.cpp
    wasm/processor_detect_wasm.cpp
)
target_compile_definitions(tier1 PRIVATE TIER1_STATIC_LIB)
target_link_libraries(tier1 PUBLIC source_common)

add_library(vstdlib STATIC
    vstdlib/cvar.cpp
    vstdlib/eventsystem.cpp
    vstdlib/jobthread.cpp
    vstdlib/keyvaluessystem.cpp
    vstdlib/processutils_posix.cpp
    vstdlib/random.cpp
    vstdlib/vcover.cpp
    vstdlib/vstrtools.cpp
)
target_compile_definitions(vstdlib PRIVATE VSTDLIB_DLL_EXPORT)
target_link_libraries(vstdlib PUBLIC source_common)

add_library(mathlib STATIC
    mathlib/almostequal.cpp
    mathlib/anorms.cpp
    mathlib/box_buoyancy.cpp
    mathlib/bumpvects.cpp
    mathlib/camera.cpp
    mathlib/cholesky.cpp
    mathlib/color_conversion.cpp
    mathlib/eigen.cpp
    mathlib/expressioncalculator.cpp
    mathlib/halton.cpp
    mathlib/icekey.cpp
    mathlib/imagequant.cpp
    mathlib/kdop.cpp
    mathlib/lightdesc.cpp
    mathlib/mathlib_base.cpp
    mathlib/planefit.cpp
    mathlib/polygon.cpp
    mathlib/polyhedron.cpp
    mathlib/powsse.cpp
    mathlib/quantize.cpp
    mathlib/randsse.cpp
    mathlib/simdvectormatrix.cpp
    mathlib/simplex.cpp
    mathlib/sparse_convolution_noise.cpp
    mathlib/spherical.cpp
    mathlib/sseconst.cpp
    mathlib/ssenoise.cpp
    mathlib/vmatrix.cpp
    wasm/sse_wasm.cpp
)
target_include_directories(mathlib PRIVATE ${CMAKE_SOURCE_DIR}/public/mathlib ${CMAKE_SOURCE_DIR}/mathlib)
target_compile_definitions(mathlib PRIVATE MATHLIB_LIB)
target_link_libraries(mathlib PUBLIC source_common)

add_library(interfaces STATIC
    interfaces/interfaces.cpp
)
target_link_libraries(interfaces PUBLIC source_common)

add_library(vpklib STATIC
    vpklib/packedstore.cpp
    wasm/http_vfs.cpp
)
target_link_libraries(vpklib PUBLIC source_common)

add_library(tier2 STATIC
    tier2/beamsegdraw.cpp
    tier2/defaultfilesystem.cpp
    tier2/fileutils.cpp
    tier2/interval.cpp
    tier2/keybindings.cpp
    tier2/meshutils.cpp
    tier2/p4helpers.cpp
    tier2/renderutils.cpp
    tier2/resourceprecacher.cpp
    tier2/riff.cpp
    tier2/schemaclassbinding.cpp
    tier2/socketcreator.cpp
    tier2/soundutils.cpp
    tier2/tier2.cpp
    tier2/tier2_logging.cpp
    tier2/tokenreader.cpp
    tier2/util_init.cpp
    tier2/utlstreambuffer.cpp
    tier2/vconfig.cpp
    public/map_utils.cpp
    public/materialsystem/materialsystemutil.cpp
)
target_include_directories(tier2 PRIVATE ${CMAKE_SOURCE_DIR}/public/tier2)
target_compile_definitions(tier2 PRIVATE DX_TO_GL_ABSTRACTION)
target_link_libraries(tier2 PUBLIC source_common)

add_library(filesystem_stdio STATIC
    filesystem/basefilesystem.cpp
    filesystem/basefilesystemasync.cpp
    filesystem/filetracker.cpp
    filesystem/filesystemasync.cpp
    filesystem/filesystem_stdio.cpp
    filesystem/linux_support.cpp
    filesystem/queuedloader.cpp
    public/kevvaluescompiler.cpp
    public/zip_utils.cpp
)
target_compile_definitions(filesystem_stdio PRIVATE
    FILESYSTEM_STDIO_EXPORTS
    DONT_PROTECT_FILEIO_FUNCTIONS
    PROTECTED_THINGS_ENABLE
)
target_link_libraries(filesystem_stdio PUBLIC source_common tier2 vpklib)

add_library(bzip2 STATIC
    utils/bzip2/blocksort.c
    utils/bzip2/bzlib.c
    utils/bzip2/compress.c
    utils/bzip2/crctable.c
    utils/bzip2/decompress.c
    utils/bzip2/huffman.c
    utils/bzip2/randtable.c
)
target_compile_options(bzip2 PRIVATE -pthread -msimd128 -Wno-everything)

add_library(lzma STATIC
    utils/lzma/lzma.cpp
    utils/lzma/C/7zip/Common/OutBuffer.cpp
    utils/lzma/C/7zip/Common/StreamUtils.cpp
    utils/lzma/C/Common/Alloc.cpp
    utils/lzma/C/Common/CRC.cpp
    utils/lzma/C/7zip/Compress/LZ/LZInWindow.cpp
    utils/lzma/C/7zip/Compress/LZ/LZOutWindow.cpp
    utils/lzma/C/7zip/Compress/LZMA/LZMADecoder.cpp
    utils/lzma/C/7zip/Compress/LZMA/LZMAEncoder.cpp
    utils/lzma/C/7zip/Compress/LZMA_C/LzmaDecode.c
    utils/lzma/C/7zip/Compress/RangeCoder/RangeCoderBit.cpp
)
target_include_directories(lzma PRIVATE ${CMAKE_SOURCE_DIR}/utils/lzma/C)
target_compile_definitions(lzma PRIVATE _NO_EXCEPTIONS _LZMA_PROB32)
target_link_libraries(lzma PUBLIC source_common)

add_library(tier3 STATIC
    tier3/tier3.cpp
    tier3/mdlutils.cpp
    tier3/choreoutils.cpp
    tier3/scenetokenprocessor.cpp
    tier3/studiohdrstub.cpp
)
target_link_libraries(tier3 PUBLIC source_common)

add_library(appframework STATIC
    appframework/appsystemgroup.cpp
    appframework/posixapp.cpp
    public/filesystem_init.cpp
)
target_compile_definitions(appframework PRIVATE DEDICATED)
target_link_libraries(appframework PUBLIC source_common)

add_library(bitmap STATIC
    bitmap/bitmap.cpp
    bitmap/colorconversion.cpp
    bitmap/floatbitmap.cpp
    bitmap/floatbitmap2.cpp
    bitmap/floatbitmap3.cpp
    bitmap/floatbitmap_bilateralfilter.cpp
    bitmap/floatcubemap.cpp
    bitmap/imagebyteswap.cpp
    bitmap/imageformat.cpp
    bitmap/psd.cpp
    bitmap/psheet.cpp
    bitmap/resample.cpp
    bitmap/texturepacker.cpp
    bitmap/tgaloader.cpp
    bitmap/tgawriter.cpp
)
target_link_libraries(bitmap PUBLIC source_common)

add_library(vtf STATIC
    vtf/convert_x360.cpp
    vtf/vtf.cpp
)
target_link_libraries(vtf PUBLIC source_common)

add_library(dmxloader STATIC
    dmxloader/dmxattribute.cpp
    dmxloader/dmxelement.cpp
    dmxloader/dmxloader.cpp
    dmxloader/dmxloadertext.cpp
    dmxloader/dmxserializationdictionary.cpp
    dmxloader/utlsoacontainer_serialization.cpp
)
target_link_libraries(dmxloader PUBLIC source_common)

add_library(datacache STATIC
    datacache/datacache.cpp
    datacache/mdlcache.cpp
    datacache/precachesystem.cpp
    datacache/resourceaccesscontrol.cpp
    public/studio.cpp
    public/studio_virtualmodel.cpp
    common/studiobyteswap.cpp
    utils/common/datalinker.cpp
)
target_compile_definitions(datacache PRIVATE MDLCACHE_DLL_EXPORT)
target_link_libraries(datacache PUBLIC source_common tier2 tier3)

add_library(shaderlib STATIC
    materialsystem/shaderlib/baseshader.cpp
    materialsystem/shaderlib/shaderdll.cpp
    materialsystem/shaderlib/shaderlib_cvar.cpp
)
target_include_directories(shaderlib PRIVATE ${CMAKE_SOURCE_DIR}/materialsystem)
target_compile_definitions(shaderlib PRIVATE FAST_MATERIALVAR_ACCESS)
target_link_libraries(shaderlib PUBLIC source_common)

add_library(shaderapiempty STATIC
    materialsystem/shaderapiempty/shaderapiempty.cpp
)
target_include_directories(shaderapiempty PRIVATE ${CMAKE_SOURCE_DIR}/materialsystem)
target_compile_definitions(shaderapiempty PRIVATE SHADER_DLL_EXPORT PROTECTED_THINGS_ENABLE)
target_link_libraries(shaderapiempty PUBLIC source_common)

add_library(materialsystem STATIC
    materialsystem/ccolorcorrection.cpp
    materialsystem/cmaterial.cpp
    materialsystem/cmaterial_queuefriendly.cpp
    materialsystem/cmaterialdict.cpp
    materialsystem/cmaterialsubrect.cpp
    materialsystem/cmaterialsystem.cpp
    materialsystem/cmaterialvar.cpp
    materialsystem/cmatlightmaps.cpp
    materialsystem/cmatnullrendercontext.cpp
    materialsystem/cmatpaintmaps.cpp
    materialsystem/cmatqueuedrendercontext.cpp
    materialsystem/cmatrendercontext.cpp
    materialsystem/colorspace.cpp
    materialsystem/ctexture.cpp
    materialsystem/imagepacker.cpp
    materialsystem/mat_stub.cpp
    materialsystem/materialsystem_global.cpp
    materialsystem/morph.cpp
    materialsystem/occlusionquerymgr.cpp
    materialsystem/pch_materialsystem.cpp
    materialsystem/shadersystem.cpp
    materialsystem/subdmgr.cpp
    materialsystem/texturemanager.cpp
    public/filesystem_helpers.cpp
)
target_include_directories(materialsystem PRIVATE ${CMAKE_SOURCE_DIR}/materialsystem)
target_compile_definitions(materialsystem PRIVATE
    DEDICATED
    DEFINE_MATERIALSYSTEM_INTERFACE
    MATERIALSYSTEM_EXPORTS
    PROTECTED_THINGS_ENABLE
)
target_link_libraries(materialsystem PUBLIC source_common bitmap vtf)

add_library(studiorender STATIC
    studiorender/flexrenderdata.cpp
    studiorender/r_studio.cpp
    studiorender/r_studiodecal.cpp
    studiorender/r_studiodraw.cpp
    studiorender/r_studiodraw_computeflexedvertex.cpp
    studiorender/r_studioflex.cpp
    studiorender/r_studiogettriangles.cpp
    studiorender/r_studiolight.cpp
    studiorender/r_studiosubd.cpp
    studiorender/r_studiosubd_patches.cpp
    studiorender/studiorender.cpp
    studiorender/studiorendercontext.cpp
)
# imesh.h vertex color order depends on this and its inline CMeshBuilder gets merged across libs
target_compile_definitions(studiorender PRIVATE STUDIORENDER_EXPORTS PROTECTED_THINGS_ENABLE DX_TO_GL_ABSTRACTION)
target_link_libraries(studiorender PUBLIC source_common)

add_library(soundemittersystem STATIC
    soundemittersystem/soundemittersystembase.cpp
    public/soundparametersinternal.cpp
)
target_include_directories(soundemittersystem PRIVATE
    ${CMAKE_SOURCE_DIR}/soundemittersystem
    ${CMAKE_SOURCE_DIR}/game/shared
)
target_compile_definitions(soundemittersystem PRIVATE SOUNDEMITTERSYSTEM_EXPORTS)
target_link_libraries(soundemittersystem PUBLIC source_common)

add_library(scenefilecache STATIC
    scenefilecache/scenefilecache.cpp
)
target_include_directories(scenefilecache PRIVATE ${CMAKE_SOURCE_DIR}/game/shared)
target_compile_definitions(scenefilecache PRIVATE SCENEFILECACHE_EXPORTS)
target_link_libraries(scenefilecache PUBLIC source_common)

set(VSQUIRREL_INIT_NUT_H "${CMAKE_BINARY_DIR}/generated/init_nut.h")
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/generated")
file(READ "${CMAKE_SOURCE_DIR}/vscript/languages/squirrel/vsquirrel/init.nut" VSQUIRREL_INIT_HEX HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," VSQUIRREL_INIT_BYTES "${VSQUIRREL_INIT_HEX}")
file(WRITE "${VSQUIRREL_INIT_NUT_H}" "static const unsigned char g_Script_init[] = { ${VSQUIRREL_INIT_BYTES} 0x00 };\n")

add_library(vscript STATIC
    "${VSQUIRREL_INIT_NUT_H}"
    vscript/vscript.cpp
    vscript/languages/squirrel/vsquirrel/vsquirrel.cpp
    vscript/languages/squirrel/squirrel/sqapi.cpp
    vscript/languages/squirrel/squirrel/sqbaselib.cpp
    vscript/languages/squirrel/squirrel/sqclass.cpp
    vscript/languages/squirrel/squirrel/sqcompiler.cpp
    vscript/languages/squirrel/squirrel/sqdebug.cpp
    vscript/languages/squirrel/squirrel/sqfuncstate.cpp
    vscript/languages/squirrel/squirrel/sqlexer.cpp
    vscript/languages/squirrel/squirrel/sqmem.cpp
    vscript/languages/squirrel/squirrel/sqobject.cpp
    vscript/languages/squirrel/squirrel/sqstate.cpp
    vscript/languages/squirrel/squirrel/sqtable.cpp
    vscript/languages/squirrel/squirrel/sqvm.cpp
    vscript/languages/squirrel/sqstdlib/sqstdaux.cpp
    vscript/languages/squirrel/sqstdlib/sqstdblob.cpp
    vscript/languages/squirrel/sqstdlib/sqstdmath.cpp
    vscript/languages/squirrel/sqstdlib/sqstdrex.cpp
    vscript/languages/squirrel/sqstdlib/sqstdstream.cpp
    vscript/languages/squirrel/sqstdlib/sqstdstring.cpp
    vscript/languages/squirrel/sqstdlib/sqstdsystem.cpp
    vscript/languages/squirrel/sqdbg/sqdbgserver.cpp
    vscript/languages/squirrel/sqdbg/sqrdbg.cpp
    vscript/languages/lua/vlua/vec3.cpp
    vscript/languages/lua/vlua/vlua.cpp
    vscript/languages/lua/lua-5.1.4/src/lapi.c
    vscript/languages/lua/lua-5.1.4/src/lauxlib.c
    vscript/languages/lua/lua-5.1.4/src/lbaselib.c
    vscript/languages/lua/lua-5.1.4/src/lcode.c
    vscript/languages/lua/lua-5.1.4/src/ldblib.c
    vscript/languages/lua/lua-5.1.4/src/ldebug.c
    vscript/languages/lua/lua-5.1.4/src/ldo.c
    vscript/languages/lua/lua-5.1.4/src/ldump.c
    vscript/languages/lua/lua-5.1.4/src/lfunc.c
    vscript/languages/lua/lua-5.1.4/src/lgc.c
    vscript/languages/lua/lua-5.1.4/src/linit.c
    vscript/languages/lua/lua-5.1.4/src/liolib.c
    vscript/languages/lua/lua-5.1.4/src/llex.c
    vscript/languages/lua/lua-5.1.4/src/lmathlib.c
    vscript/languages/lua/lua-5.1.4/src/lmem.c
    vscript/languages/lua/lua-5.1.4/src/loadlib.c
    vscript/languages/lua/lua-5.1.4/src/lobject.c
    vscript/languages/lua/lua-5.1.4/src/lopcodes.c
    vscript/languages/lua/lua-5.1.4/src/loslib.c
    vscript/languages/lua/lua-5.1.4/src/lparser.c
    vscript/languages/lua/lua-5.1.4/src/lstate.c
    vscript/languages/lua/lua-5.1.4/src/lstring.c
    vscript/languages/lua/lua-5.1.4/src/lstrlib.c
    vscript/languages/lua/lua-5.1.4/src/ltable.c
    vscript/languages/lua/lua-5.1.4/src/ltablib.c
    vscript/languages/lua/lua-5.1.4/src/ltm.c
    vscript/languages/lua/lua-5.1.4/src/lundump.c
    vscript/languages/lua/lua-5.1.4/src/lvm.c
    vscript/languages/lua/lua-5.1.4/src/lzio.c
)
target_include_directories(vscript PRIVATE
    ${CMAKE_BINARY_DIR}/generated
    ${CMAKE_SOURCE_DIR}/vscript/languages/squirrel/include
    ${CMAKE_SOURCE_DIR}/vscript/languages/squirrel/sqplus
    ${CMAKE_SOURCE_DIR}/vscript/languages/lua/lua-5.1.4/src
)
target_compile_definitions(vscript PRIVATE VSCRIPT_DLL_EXPORT LUA_MOD_CASE_INSENSITIVE)
target_link_libraries(vscript PUBLIC source_common)

add_library(source_client_gl INTERFACE)
target_compile_definitions(source_client_gl INTERFACE
    DX_TO_GL_ABSTRACTION
    USE_SDL
    GL_GLEXT_PROTOTYPES
)
target_compile_options(source_client_gl INTERFACE
    -sUSE_SDL=2
)

add_library(togl STATIC
    togl/linuxwin/dx9asmtogl2.cpp
    togl/linuxwin/dxabstract.cpp
    togl/linuxwin/glentrypoints.cpp
    togl/linuxwin/glmgr.cpp
    togl/linuxwin/glmgrbasics.cpp
    togl/linuxwin/cglmtex.cpp
    togl/linuxwin/cglmfbo.cpp
    togl/linuxwin/cglmprogram.cpp
    togl/linuxwin/cglmbuffer.cpp
    togl/linuxwin/cglmquery.cpp
    wasm/webgl2_glentrypoints.cpp
)
target_include_directories(togl PRIVATE
    ${CMAKE_SOURCE_DIR}/togl/linuxwin
    ${CMAKE_SOURCE_DIR}/public/togl/linuxwin
)
target_compile_definitions(togl PRIVATE
    TOGL_DLL_EXPORT
    PROTECTED_THINGS_ENABLE
)
target_link_libraries(togl PUBLIC source_common source_client_gl)

add_library(shaderapidx9 STATIC
    materialsystem/shaderapidx9/cmatrixstack.cpp
    materialsystem/shaderapidx9/colorformatdx8.cpp
    materialsystem/shaderapidx9/d3d_async.cpp
    materialsystem/shaderapidx9/hardwareconfig.cpp
    materialsystem/shaderapidx9/meshbase.cpp
    materialsystem/shaderapidx9/meshdx8.cpp
    materialsystem/shaderapidx9/shaderapidx8.cpp
    materialsystem/shaderapidx9/shaderdevicebase.cpp
    materialsystem/shaderapidx9/shaderapibase.cpp
    materialsystem/shaderapidx9/shaderdevicedx8.cpp
    materialsystem/shaderapidx9/shadershadowdx8.cpp
    materialsystem/shaderapidx9/texturedx8.cpp
    materialsystem/shaderapidx9/transitiontable.cpp
    materialsystem/shaderapidx9/cvballoctracker.cpp
    materialsystem/shaderapidx9/vertexdecl.cpp
    materialsystem/shaderapidx9/vertexshaderdx8.cpp
    materialsystem/shaderapidx9/winutils.cpp
)
target_include_directories(shaderapidx9 PRIVATE
    ${CMAKE_SOURCE_DIR}/materialsystem
    ${CMAKE_SOURCE_DIR}/materialsystem/shaderapidx9
)
# engine and materialsystem define the same convars, static linking would construct one object twice
# and truncate the registration list, so each library keeps its own copy like the original dlls
foreach(cv mat_debugalttab mat_hdr_level r_emulategl r_flashlightbrightness)
    target_compile_definitions(shaderapidx9 PRIVATE ${cv}=${cv}_shaderapidx9)
endforeach()
target_compile_definitions(shaderapidx9 PRIVATE
    SHADERAPIDX9
    SHADER_DLL_EXPORT
    PROTECTED_THINGS_ENABLE
)
target_link_libraries(shaderapidx9 PUBLIC source_common source_client_gl togl)

add_library(stdshader_dx9 STATIC
    materialsystem/stdshaders/aftershock.cpp
    materialsystem/stdshaders/aftershock_helper.cpp
    materialsystem/stdshaders/accumbuff4sample.cpp
    materialsystem/stdshaders/accumbuff5sample.cpp
    materialsystem/stdshaders/basevsshader.cpp
    materialsystem/stdshaders/bik_dx90.cpp
    materialsystem/stdshaders/black.cpp
    materialsystem/stdshaders/bloom.cpp
    materialsystem/stdshaders/blurfilterx.cpp
    materialsystem/stdshaders/blurfiltery.cpp
    materialsystem/stdshaders/bufferclearobeystencil_dx9.cpp
    materialsystem/stdshaders/cable_dx9.cpp
    materialsystem/stdshaders/cloak.cpp
    materialsystem/stdshaders/cloak_blended_pass_helper.cpp
    materialsystem/stdshaders/cloak_dx9_helper.cpp
    materialsystem/stdshaders/colorcorrection.cpp
    materialsystem/stdshaders/debugdepth.cpp
    materialsystem/stdshaders/debugdrawenvmapmask.cpp
    materialsystem/stdshaders/debugluxel.cpp
    materialsystem/stdshaders/debugnormalmap.cpp
    materialsystem/stdshaders/debugtangentspace.cpp
    materialsystem/stdshaders/fillrate.cpp
    materialsystem/stdshaders/debugmrttexture.cpp
    materialsystem/stdshaders/debugtextureview.cpp
    materialsystem/stdshaders/decalmodulate_dx9.cpp
    materialsystem/stdshaders/depthoffield_dx9.cpp
    materialsystem/stdshaders/depthwrite.cpp
    materialsystem/stdshaders/downsample.cpp
    materialsystem/stdshaders/downsample_nohdr.cpp
    materialsystem/stdshaders/engine_post_dx9.cpp
    materialsystem/stdshaders/emissive_scroll_blended_pass_helper.cpp
    materialsystem/stdshaders/eye_refract.cpp
    materialsystem/stdshaders/eye_refract_helper.cpp
    materialsystem/stdshaders/eyes_dx8_dx9_helper.cpp
    materialsystem/stdshaders/eyes_dx9.cpp
    materialsystem/stdshaders/eyeglint_dx9.cpp
    materialsystem/stdshaders/flesh_interior_blended_pass_helper.cpp
    materialsystem/stdshaders/floatcombine.cpp
    materialsystem/stdshaders/floatcombine_autoexpose.cpp
    materialsystem/stdshaders/floattoscreen.cpp
    materialsystem/stdshaders/floattoscreen_vanilla.cpp
    materialsystem/stdshaders/gamecontrols.cpp
    materialsystem/stdshaders/hdrcombineto16bit.cpp
    materialsystem/stdshaders/hdrselectrange.cpp
    materialsystem/stdshaders/hsl_filmgrain_pass1.cpp
    materialsystem/stdshaders/hsl_filmgrain_pass2.cpp
    materialsystem/stdshaders/filmgrain.cpp
    materialsystem/stdshaders/filmdust.cpp
    materialsystem/stdshaders/hsv.cpp
    materialsystem/stdshaders/introscreenspaceeffect.cpp
    materialsystem/stdshaders/lightmappedgeneric_dx9.cpp
    materialsystem/stdshaders/lightmappedgeneric_dx9_helper.cpp
    materialsystem/stdshaders/lightmappedpaint_dx9_helper.cpp
    materialsystem/stdshaders/lightmappedreflective.cpp
    materialsystem/stdshaders/modulate_dx9.cpp
    materialsystem/stdshaders/monitorscreen_dx9.cpp
    materialsystem/stdshaders/motion_blur_dx9.cpp
    materialsystem/stdshaders/object_motion_blur_dx9.cpp
    materialsystem/stdshaders/occlusion_dx9.cpp
    materialsystem/stdshaders/paintblob_dx9.cpp
    materialsystem/stdshaders/paintblob_helper.cpp
    materialsystem/stdshaders/particlelitgeneric_dx9.cpp
    materialsystem/stdshaders/particlelitgeneric_dx9_helper.cpp
    materialsystem/stdshaders/particlesphere_dx9.cpp
    materialsystem/stdshaders/portal.cpp
    materialsystem/stdshaders/portalstaticoverlay.cpp
    materialsystem/stdshaders/portal_refract.cpp
    materialsystem/stdshaders/portal_refract_helper.cpp
    materialsystem/stdshaders/proto_ice.cpp
    materialsystem/stdshaders/proto_ice_helper.cpp
    materialsystem/stdshaders/prototype.cpp
    materialsystem/stdshaders/prototype_helper.cpp
    materialsystem/stdshaders/refract.cpp
    materialsystem/stdshaders/refract_dx9_helper.cpp
    materialsystem/stdshaders/sample4x4.cpp
    materialsystem/stdshaders/sample4x4_blend.cpp
    materialsystem/stdshaders/screenspace_general.cpp
    materialsystem/stdshaders/shadow.cpp
    materialsystem/stdshaders/shadowbuild_dx9.cpp
    materialsystem/stdshaders/shadowmodel_dx9.cpp
    materialsystem/stdshaders/shatteredglass.cpp
    materialsystem/stdshaders/showz.cpp
    materialsystem/stdshaders/solidenergy_dx9.cpp
    materialsystem/stdshaders/solidenergy_dx9_helper.cpp
    materialsystem/stdshaders/phong_dx9_helper.cpp
    materialsystem/stdshaders/sky_hdr_dx9.cpp
    materialsystem/stdshaders/splinerope.cpp
    materialsystem/stdshaders/sprite_dx9.cpp
    materialsystem/stdshaders/spritecard.cpp
    materialsystem/stdshaders/teeth.cpp
    materialsystem/stdshaders/treeleaf.cpp
    materialsystem/stdshaders/unlitgeneric_dx9.cpp
    materialsystem/stdshaders/unlittwotexture_dx9.cpp
    materialsystem/stdshaders/vertexlitgeneric_dx9.cpp
    materialsystem/stdshaders/vertexlitgeneric_dx9_helper.cpp
    materialsystem/stdshaders/volume_clouds.cpp
    materialsystem/stdshaders/volume_clouds_helper.cpp
    materialsystem/stdshaders/vortwarp_dx9.cpp
    materialsystem/stdshaders/water.cpp
    materialsystem/stdshaders/windowimposter_dx90.cpp
    materialsystem/stdshaders/wireframe_dx9.cpp
    materialsystem/stdshaders/worldimposter.cpp
    materialsystem/stdshaders/worldtwotextureblend.cpp
    materialsystem/stdshaders/worldvertextransition.cpp
    materialsystem/stdshaders/worldvertextransition_dx8_helper.cpp
    materialsystem/stdshaders/writez_dx9.cpp
    materialsystem/stdshaders/writestencil_dx9.cpp
)
target_include_directories(stdshader_dx9 PRIVATE
    ${CMAKE_SOURCE_DIR}/materialsystem/stdshaders/fxctmp9
    ${CMAKE_SOURCE_DIR}/materialsystem/stdshaders/vshtmp9
    ${CMAKE_SOURCE_DIR}/materialsystem/stdshaders
    ${CMAKE_SOURCE_DIR}/materialsystem
)
foreach(cv mat_ambient_light_r mat_ambient_light_g mat_ambient_light_b r_buildingmapforworld)
    target_compile_definitions(stdshader_dx9 PRIVATE ${cv}=${cv}_stdshader)
endforeach()
target_compile_definitions(stdshader_dx9 PRIVATE
    STDSHADER_DX9_DLL_EXPORT
    FAST_MATERIALVAR_ACCESS
)
target_link_libraries(stdshader_dx9 PUBLIC source_common source_client_gl shaderlib)

add_library(inputsystem STATIC
    inputsystem/inputstacksystem.cpp
    inputsystem/inputsystem.cpp
    inputsystem/joystick_linux.cpp
    inputsystem/key_translation.cpp
    inputsystem/steamcontroller.cpp
)
target_include_directories(inputsystem PRIVATE
    ${CMAKE_SOURCE_DIR}/inputsystem
)
target_compile_definitions(inputsystem PRIVATE
    NO_STRING_T
    VERSION_SAFE_STEAM_API_INTERFACES
    PROTECTED_THINGS_ENABLE
)
target_link_libraries(inputsystem PUBLIC source_common source_client_gl)

add_library(appframework_client STATIC
    appframework/appsystemgroup.cpp
    appframework/posixapp.cpp
    appframework/sdlmgr.cpp
    public/filesystem_init.cpp
)
target_link_libraries(appframework_client PUBLIC source_common source_client_gl)

add_library(materialsystem_client STATIC
    materialsystem/ccolorcorrection.cpp
    materialsystem/cmaterial.cpp
    materialsystem/cmaterial_queuefriendly.cpp
    materialsystem/cmaterialdict.cpp
    materialsystem/cmaterialsubrect.cpp
    materialsystem/cmaterialsystem.cpp
    materialsystem/cmaterialvar.cpp
    materialsystem/cmatlightmaps.cpp
    materialsystem/cmatnullrendercontext.cpp
    materialsystem/cmatpaintmaps.cpp
    materialsystem/cmatqueuedrendercontext.cpp
    materialsystem/cmatrendercontext.cpp
    materialsystem/colorspace.cpp
    materialsystem/ctexture.cpp
    materialsystem/imagepacker.cpp
    materialsystem/mat_stub.cpp
    materialsystem/materialsystem_global.cpp
    materialsystem/morph.cpp
    materialsystem/occlusionquerymgr.cpp
    materialsystem/pch_materialsystem.cpp
    materialsystem/shadersystem.cpp
    materialsystem/subdmgr.cpp
    materialsystem/texturemanager.cpp
    public/filesystem_helpers.cpp
)
target_include_directories(materialsystem_client PRIVATE ${CMAKE_SOURCE_DIR}/materialsystem)
target_compile_definitions(materialsystem_client PRIVATE
    DEFINE_MATERIALSYSTEM_INTERFACE
    MATERIALSYSTEM_EXPORTS
    PROTECTED_THINGS_ENABLE
)
target_link_libraries(materialsystem_client PUBLIC source_common source_client_gl bitmap vtf)

add_library(videocfg STATIC
    videocfg/videocfg.cpp
)
target_include_directories(videocfg PRIVATE ${CMAKE_SOURCE_DIR}/public/videocfg)
target_link_libraries(videocfg PUBLIC source_common source_client_gl)

add_library(vgui2 STATIC
    public/unicodefilehelpers.cpp
    vgui2/src/bitmap.cpp
    vgui2/src/border.cpp
    vgui2/src/fileimage.cpp
    vgui2/src/imageborder.cpp
    vgui2/src/inputwin32.cpp
    vgui2/src/keyrepeat.cpp
    vgui2/src/memorybitmap.cpp
    vgui2/src/messagelistener.cpp
    vgui2/src/scalableimageborder.cpp
    vgui2/src/scheme.cpp
    vgui2/src/system_posix.cpp
    vgui2/src/vgui.cpp
    vgui2/src/vgui_internal.cpp
    vgui2/src/vgui_key_translation.cpp
    vgui2/src/vpanel.cpp
    vgui2/src/vpanelwrapper.cpp
    wasm/localize_stub.cpp
)
target_include_directories(vgui2 PRIVATE
    ${CMAKE_SOURCE_DIR}/vgui2/include
    ${CMAKE_SOURCE_DIR}/vgui2/src
)
# inputsystem has its own global CInputSystem and static linking would merge the vtables
target_compile_definitions(vgui2 PRIVATE VGUI2_DLL_EXPORT CInputSystem=CVGuiInputSystem)
target_compile_options(vgui2 PRIVATE -sUSE_FREETYPE=1)
target_link_libraries(vgui2 PUBLIC source_common source_client_gl)

add_library(vgui_surfacelib STATIC
    vgui2/vgui_surfacelib/bitmapfont.cpp
    vgui2/vgui_surfacelib/fontamalgam.cpp
    vgui2/vgui_surfacelib/fonteffects.cpp
    vgui2/vgui_surfacelib/fontmanager.cpp
    vgui2/vgui_surfacelib/fonttexturecache.cpp
    vgui2/vgui_surfacelib/linuxfont.cpp
    vgui2/vgui_surfacelib/texturedictionary.cpp
)
target_include_directories(vgui_surfacelib PRIVATE
    ${CMAKE_SOURCE_DIR}/vgui2/include
    ${CMAKE_SOURCE_DIR}/vgui2/vgui_surfacelib
)
target_compile_options(vgui_surfacelib PUBLIC -sUSE_FREETYPE=1)
target_link_libraries(vgui_surfacelib PUBLIC source_common source_client_gl)

add_library(vguimatsurface STATIC
    vguimatsurface/clip2d.cpp
    vguimatsurface/cursor.cpp
    vguimatsurface/input.cpp
    vguimatsurface/matsystemsurface.cpp
)
target_include_directories(vguimatsurface PRIVATE
    ${CMAKE_SOURCE_DIR}/vguimatsurface
    ${CMAKE_SOURCE_DIR}/vgui2/include
    ${CMAKE_SOURCE_DIR}/vgui2/src
    ${CMAKE_SOURCE_DIR}/vgui2/controls
)
target_compile_definitions(vguimatsurface PRIVATE
    VGUIMATSURFACE_DLL_EXPORT
    GAMEUI_EXPORTS
    DONT_PROTECT_FILEIO_FUNCTIONS
    PROTECTED_THINGS_ENABLE
    BENCHMARK
)
target_link_libraries(vguimatsurface PUBLIC source_common source_client_gl vgui_surfacelib)

add_library(vgui_controls STATIC
    public/vgui_controls/vgui_controls.cpp
    vgui2/matsys_controls/matsyscontrols.cpp
    vgui2/matsys_controls/curveeditorpanel.cpp
    vgui2/matsys_controls/proceduraltexturepanel.cpp
    vgui2/vgui_controls/analogbar.cpp
    vgui2/vgui_controls/animatingimagepanel.cpp
    vgui2/vgui_controls/animationcontroller.cpp
    vgui2/vgui_controls/bitmapimagepanel.cpp
    vgui2/vgui_controls/buildfactoryhelper.cpp
    vgui2/vgui_controls/buildgroup.cpp
    vgui2/vgui_controls/buildmodedialog.cpp
    vgui2/vgui_controls/button.cpp
    vgui2/vgui_controls/checkbutton.cpp
    vgui2/vgui_controls/checkbuttonlist.cpp
    vgui2/vgui_controls/circularprogressbar.cpp
    vgui2/vgui_controls/combobox.cpp
    vgui2/vgui_controls/consoledialog.cpp
    vgui2/vgui_controls/controllermap.cpp
    vgui2/vgui_controls/controls.cpp
    vgui2/vgui_controls/cvartogglecheckbutton.cpp
    vgui2/vgui_controls/directoryselectdialog.cpp
    vgui2/vgui_controls/divider.cpp
    vgui2/vgui_controls/editablepanel.cpp
    vgui2/vgui_controls/expandbutton.cpp
    vgui2/vgui_controls/fileopendialog.cpp
    vgui2/vgui_controls/fileopenstatemachine.cpp
    vgui2/vgui_controls/focusnavgroup.cpp
    vgui2/vgui_controls/frame.cpp
    vgui2/vgui_controls/graphpanel.cpp
    vgui2/vgui_controls/html.cpp
    vgui2/vgui_controls/image.cpp
    vgui2/vgui_controls/imagelist.cpp
    vgui2/vgui_controls/imagepanel.cpp
    vgui2/vgui_controls/inputdialog.cpp
    vgui2/vgui_controls/keybindinghelpdialog.cpp
    vgui2/vgui_controls/keyboardeditordialog.cpp
    vgui2/vgui_controls/label.cpp
    vgui2/vgui_controls/listpanel.cpp
    vgui2/vgui_controls/listviewpanel.cpp
    vgui2/vgui_controls/menu.cpp
    vgui2/vgui_controls/menubar.cpp
    vgui2/vgui_controls/menubutton.cpp
    vgui2/vgui_controls/menuitem.cpp
    vgui2/vgui_controls/messagebox.cpp
    vgui2/vgui_controls/messagedialog.cpp
    vgui2/vgui_controls/panel.cpp
    vgui2/vgui_controls/panellistpanel.cpp
    vgui2/vgui_controls/perforcefileexplorer.cpp
    vgui2/vgui_controls/perforcefilelist.cpp
    vgui2/vgui_controls/perforcefilelistframe.cpp
    vgui2/vgui_controls/progressbar.cpp
    vgui2/vgui_controls/progressbox.cpp
    vgui2/vgui_controls/propertydialog.cpp
    vgui2/vgui_controls/propertypage.cpp
    vgui2/vgui_controls/propertysheet.cpp
    vgui2/vgui_controls/querybox.cpp
    vgui2/vgui_controls/radiobutton.cpp
    vgui2/vgui_controls/richtext.cpp
    vgui2/vgui_controls/rotatingprogressbar.cpp
    vgui2/vgui_controls/savedocumentquery.cpp
    vgui2/vgui_controls/scalableimagepanel.cpp
    vgui2/vgui_controls/scrollableeditablepanel.cpp
    vgui2/vgui_controls/scrollbar.cpp
    vgui2/vgui_controls/scrollbarslider.cpp
    vgui2/vgui_controls/sectionedlistpanel.cpp
    vgui2/vgui_controls/slider.cpp
    vgui2/vgui_controls/splitter.cpp
    vgui2/vgui_controls/subrectimage.cpp
    vgui2/vgui_controls/textentry.cpp
    vgui2/vgui_controls/textimage.cpp
    vgui2/vgui_controls/tgaimagepanel.cpp
    vgui2/vgui_controls/togglebutton.cpp
    vgui2/vgui_controls/tooltip.cpp
    vgui2/vgui_controls/toolwindow.cpp
    vgui2/vgui_controls/treeview.cpp
    vgui2/vgui_controls/treeviewlistcontrol.cpp
    vgui2/vgui_controls/urllabel.cpp
    vgui2/vgui_controls/wizardpanel.cpp
    vgui2/vgui_controls/wizardsubpanel.cpp
)
target_include_directories(vgui_controls PRIVATE
    ${CMAKE_SOURCE_DIR}/vgui2/include
    ${CMAKE_SOURCE_DIR}/vgui2/controls
)
target_link_libraries(vgui_controls PUBLIC source_common source_client_gl)

add_library(engine_client STATIC
    common/language.cpp
    common/netmessages.cpp
    common/randoverride.cpp
    common/sourceappinfo.cpp
    common/steamid.cpp
    common/vgui/vgui_basebudgetpanel.cpp
    common/vgui/vgui_budgetbargraphpanel.cpp
    common/vgui/vgui_budgethistorypanel.cpp
    common/vgui/vgui_budgetpanelshared.cpp
    engine/audio/audio_pch.cpp
    engine/audio/private/mpafile.cpp
    engine/audio/private/mpaheader.cpp
    engine/audio/private/snd_dev_common.cpp
    engine/audio/private/snd_dev_sdl.cpp
    engine/audio/private/snd_dma.cpp
    engine/audio/private/snd_dsp.cpp
    engine/audio/private/snd_mix.cpp
    engine/audio/private/snd_mixgroups.cpp
    engine/audio/private/snd_mp3_source.cpp
    engine/audio/private/snd_op_sys/sos_entry_match_system.cpp
    engine/audio/private/snd_op_sys/sos_op.cpp
    engine/audio/private/snd_op_sys/sos_op_block_entry.cpp
    engine/audio/private/snd_op_sys/sos_op_convar.cpp
    engine/audio/private/snd_op_sys/sos_op_dashboard.cpp
    engine/audio/private/snd_op_sys/sos_op_delta.cpp
    engine/audio/private/snd_op_sys/sos_op_distant_dsp.cpp
    engine/audio/private/snd_op_sys/sos_op_entity_info.cpp
    engine/audio/private/snd_op_sys/sos_op_entry_time.cpp
    engine/audio/private/snd_op_sys/sos_op_falloff.cpp
    engine/audio/private/snd_op_sys/sos_op_filters.cpp
    engine/audio/private/snd_op_sys/sos_op_iterate_merge_speakers.cpp
    engine/audio/private/snd_op_sys/sos_op_map_name.cpp
    engine/audio/private/snd_op_sys/sos_op_math.cpp
    engine/audio/private/snd_op_sys/sos_op_mixer.cpp
    engine/audio/private/snd_op_sys/sos_op_mixlayer.cpp
    engine/audio/private/snd_op_sys/sos_op_occlusion.cpp
    engine/audio/private/snd_op_sys/sos_op_opvar.cpp
    engine/audio/private/snd_op_sys/sos_op_output.cpp
    engine/audio/private/snd_op_sys/sos_op_platform.cpp
    engine/audio/private/snd_op_sys/sos_op_player_info.cpp
    engine/audio/private/snd_op_sys/sos_op_pos_vec8.cpp
    engine/audio/private/snd_op_sys/sos_op_source_info.cpp
    engine/audio/private/snd_op_sys/sos_op_spatialize.cpp
    engine/audio/private/snd_op_sys/sos_op_start_entry.cpp
    engine/audio/private/snd_op_sys/sos_op_stop_entry.cpp
    engine/audio/private/snd_op_sys/sos_op_sys_time.cpp
    engine/audio/private/snd_op_sys/sos_op_tracks.cpp
    engine/audio/private/snd_op_sys/sos_op_util.cpp
    engine/audio/private/snd_op_sys/sos_system.cpp
    engine/audio/private/snd_posix.cpp
    engine/audio/private/snd_sentence_mixer.cpp
    engine/audio/private/snd_wave_data.cpp
    engine/audio/private/snd_wave_mixer.cpp
    engine/audio/private/snd_wave_mixer_adpcm.cpp
    engine/audio/private/snd_wave_mixer_mp3.cpp
    engine/audio/private/snd_wave_source.cpp
    engine/audio/private/snd_wave_temp.cpp
    engine/audio/private/snd_win.cpp
    engine/audio/private/vbrheader.cpp
    engine/audio/private/voice.cpp
    engine/audio/private/voice_gain.cpp
    engine/audio/private/voice_sound_engine_interface.cpp
    engine/audio/private/voice_wavefile.cpp
    engine/audio/private/vox.cpp
    engine/baseautocompletefilelist.cpp
    engine/baseclient.cpp
    engine/baseclientstate.cpp
    engine/baseserver.cpp
    engine/bitbuf_errorhandler.cpp
    engine/blackbox.cpp
    engine/brushbatchrender.cpp
    engine/bugreporter.cpp
    engine/buildcubemaps.cpp
    engine/buildmodelforworld.cpp
    engine/buildnum.cpp
    engine/cbenchmark.cpp
    engine/cdll_engine_int.cpp
    engine/changeframelist.cpp
    engine/cheatcodes.cpp
    engine/checksum_engine.cpp
    engine/cl_bounded_cvars.cpp
    engine/cl_demo.cpp
    engine/cl_demoaction.cpp
    engine/cl_demoaction_types.cpp
    engine/cl_demoactioneditors.cpp
    engine/cl_demoactionmanager.cpp
    engine/cl_demoeditorpanel.cpp
    engine/cl_demosmootherpanel.cpp
    engine/cl_demouipanel.cpp
    engine/cl_entityreport.cpp
    engine/cl_ents_parse.cpp
    engine/cl_foguipanel.cpp
    engine/cl_localnetworkbackdoor.cpp
    engine/cl_main.cpp
    engine/cl_parse_event.cpp
    engine/cl_pluginhelpers.cpp
    engine/cl_pred.cpp
    engine/cl_rcon.cpp
    engine/cl_splitscreen.cpp
    engine/cl_steamauth.cpp
    engine/cl_texturelistpanel.cpp
    engine/cl_txviewpanel.cpp
    engine/client.cpp
    engine/client_pch.cpp
    engine/clientframe.cpp
    engine/clockdriftmgr.cpp
    engine/cmd.cpp
    engine/cmodel.cpp
    engine/cmodel_bsp.cpp
    engine/cmodel_disp.cpp
    engine/colorcorrectionpanel.cpp
    engine/common.cpp
    engine/console.cpp
    engine/cvar.cpp
    engine/debug_leafvis.cpp
    engine/debugoverlay.cpp
    engine/decal_clip.cpp
    engine/decals.cpp
    engine/demobuffer.cpp
    engine/demofile.cpp
    engine/devshotgenerator.cpp
    engine/disp.cpp
    engine/disp_defs.cpp
    engine/disp_helpers.cpp
    engine/disp_interface.cpp
    engine/disp_mapload.cpp
    engine/download.cpp
    engine/downloadlistgenerator.cpp
    engine/downloadthread.cpp
    engine/dt.cpp
    engine/dt_common_eng.cpp
    engine/dt_encode.cpp
    engine/dt_instrumentation.cpp
    engine/dt_instrumentation_server.cpp
    engine/dt_localtransfer.cpp
    engine/dt_recv_decoder.cpp
    engine/dt_recv_eng.cpp
    engine/dt_send_eng.cpp
    engine/dt_stack.cpp
    engine/dt_test.cpp
    engine/enginesingleuserfilter.cpp
    engine/enginesoundclient.cpp
    engine/enginesoundserver.cpp
    engine/enginestats.cpp
    engine/enginethreads.cpp
    engine/enginetool.cpp
    engine/enginetrace.cpp
    engine/engsoundservice.cpp
    engine/filesystem_engine.cpp
    engine/filetransfermgr.cpp
    engine/gameeventmanager.cpp
    engine/gameeventmanagerold.cpp
    engine/gameeventtransmitter.cpp
    engine/gametrace_engine.cpp
    engine/gl_draw.cpp
    engine/gl_drawlights.cpp
    engine/gl_lightmap.cpp
    engine/gl_matsysiface.cpp
    engine/gl_rlight.cpp
    engine/gl_rmain.cpp
    engine/gl_rmisc.cpp
    engine/gl_rsurf.cpp
    engine/gl_screen.cpp
    engine/gl_shader.cpp
    engine/gl_warp.cpp
    engine/hltvclient.cpp
    engine/hltvclientstate.cpp
    engine/hltvdemo.cpp
    engine/hltvserver.cpp
    engine/hltvtest.cpp
    engine/host.cpp
    engine/host_cmd.cpp
    engine/host_listmaps.cpp
    engine/host_phonehome.cpp
    engine/host_saverestore.cpp
    engine/host_state.cpp
    engine/imagepacker.cpp
    engine/initmathlib.cpp
    engine/keys.cpp
    engine/l_studio.cpp
    engine/lightcache.cpp
    engine/loadscreenupdate.cpp
    engine/localnetworkbackdoor.cpp
    engine/mapreslistgenerator.cpp
    engine/materialproxyfactory.cpp
    engine/matsys_interface.cpp
    engine/mem_fgets.cpp
    engine/mod_vis.cpp
    engine/modelinfo.cpp
    engine/modelloader.cpp
    engine/net_chan.cpp
    engine/net_steamsocketmgr.cpp
    engine/net_support.cpp
    engine/net_synctags.cpp
    engine/net_ws.cpp
    engine/net_ws_queued_packet_sender.cpp
    engine/netconsole.cpp
    engine/networkstringtable.cpp
    engine/networkstringtableclient.cpp
    engine/networkstringtableitem.cpp
    engine/networkstringtableserver.cpp
    engine/occlusionsystem.cpp
    engine/overlay.cpp
    engine/packed_entity.cpp
    engine/paint.cpp
    engine/perfuipanel.cpp
    engine/pr_edict.cpp
    engine/precache.cpp
    engine/pure_server.cpp
    engine/quakedef.cpp
    engine/r_areaportal.cpp
    engine/r_decal.cpp
    engine/r_efx.cpp
    engine/r_linefile.cpp
    engine/randomstream.cpp
    engine/render_pch.cpp
    engine/replay.cpp
    engine/replayclient.cpp
    engine/replaydemo.cpp
    engine/replayhistorymanager.cpp
    engine/replayserver.cpp
    engine/rpt_engine.cpp
    engine/saverestore_filesystem.cpp
    engine/saverestore_filesystem_passthrough.cpp
    engine/server_pch.cpp
    engine/servermsghandler.cpp
    engine/shadowmgr.cpp
    engine/singleplayersharedmemory.cpp
    engine/snd_io.cpp
    engine/sound_shared.cpp
    engine/spatialpartition.cpp
    engine/staticpropmgr.cpp
    engine/sv_client.cpp
    engine/sv_ents_write.cpp
    engine/sv_filter.cpp
    engine/sv_framesnapshot.cpp
    engine/sv_ipratelimit.cpp
    engine/sv_log.cpp
    engine/sv_main.cpp
    engine/sv_master.cpp
    engine/sv_master_legacy.cpp
    engine/sv_packedentities.cpp
    engine/sv_plugin.cpp
    engine/sv_precache.cpp
    engine/sv_rcon.cpp
    engine/sv_redirect.cpp
    engine/sv_remoteaccess.cpp
    engine/sv_steamauth.cpp
    engine/sv_uploaddata.cpp
    engine/sv_uploadgamestats.cpp
    engine/sys_dll.cpp
    engine/sys_dll2.cpp
    engine/sys_engine.cpp
    engine/sys_getmodes.cpp
    engine/sys_mainwind.cpp
    engine/testscriptmgr.cpp
    engine/tmessage.cpp
    engine/toolframework.cpp
    engine/traceinit.cpp
    engine/vengineserver_impl.cpp
    engine/vgui_askconnectpanel.cpp
    engine/vgui_basepanel.cpp
    engine/vgui_baseui_interface.cpp
    engine/vgui_budgetpanel.cpp
    engine/vgui_debugsystempanel.cpp
    engine/vgui_drawtreepanel.cpp
    engine/vgui_helpers.cpp
    engine/vgui_texturebudgetpanel.cpp
    engine/vgui_vprofgraphpanel.cpp
    engine/vgui_vprofpanel.cpp
    engine/vgui_watermark.cpp
    engine/view.cpp
    engine/voiceserver_impl.cpp
    engine/vprof_engine.cpp
    engine/vprof_record.cpp
    engine/world.cpp
    engine/xboxsystem.cpp
    engine/zone.cpp
    public/blockingudpsocket.cpp
    public/bsptreedata.cpp
    public/builddisp.cpp
    public/collisionutils.cpp
    public/disp_common.cpp
    public/disp_powerinfo.cpp
    public/dispcoll_common.cpp
    public/dt_recv.cpp
    public/dt_send.cpp
    public/dt_utlvector_common.cpp
    public/dt_utlvector_recv.cpp
    public/dt_utlvector_send.cpp
    public/editor_sendcommand.cpp
    public/lumpfiles.cpp
    public/networkvar.cpp
    public/phonemeconverter.cpp
    public/registry.cpp
    public/scratchpad3d.cpp
    public/sentence.cpp
    public/vallocator.cpp
    public/xunzip.cpp
    public/xzip.cpp
)
target_include_directories(engine_client BEFORE PRIVATE wasm/jpeg)
set_property(SOURCE engine/sys_getmodes.cpp APPEND PROPERTY COMPILE_OPTIONS "-sUSE_LIBJPEG=1")
target_include_directories(engine_client PRIVATE
    ${CMAKE_SOURCE_DIR}/engine
    ${CMAKE_SOURCE_DIR}/engine/audio
    ${CMAKE_SOURCE_DIR}/engine/audio/private
    ${CMAKE_SOURCE_DIR}/engine/audio/private/snd_op_sys
    ${CMAKE_SOURCE_DIR}/engine/audio/public
    ${CMAKE_SOURCE_DIR}/vgui2/include
    ${CMAKE_SOURCE_DIR}/vgui2/controls
)
target_compile_options(engine_client PRIVATE -UNO_STEAM)
target_compile_definitions(engine_client PRIVATE
    NO_BINK
    USE_CONVARS
    BUMPMAP
    ENGINE_DLL
    VERSION_SAFE_STEAM_API_INTERFACES
    PROTECTED_THINGS_ENABLE
    PORTAL2 PORTAL2_PUZZLEMAKER
)
target_link_libraries(engine_client PUBLIC
    source_common
    source_client_gl
    appframework_client
    bitmap
    vtf
    dmxloader
    bzip2
    lzma
    tier2
    tier3
    mathlib
    vpklib
    vgui_controls
)

include(wasm/game_dlls.cmake)
include(wasm/map_tools.cmake)

add_executable(portal2_wasm_client
    wasm/client_harness.cpp
    wasm/steam_bridge.cpp
    $<TARGET_OBJECTS:steam_local>
    wasm/client_jpeg.cpp
    wasm/client_stubs.cpp
    wasm/game_modules.cpp
    wasm/bik_movies.cpp
    wasm/bink_player.cpp
    thirdparty/bink/bink_decoder.c
    wasm/vaudio_minimp3.cpp
)
set_source_files_properties(wasm/client_jpeg.cpp PROPERTIES COMPILE_OPTIONS "-sUSE_LIBJPEG=1;-I${CMAKE_SOURCE_DIR}/common")
target_include_directories(portal2_wasm_client PRIVATE
    ${CMAKE_SOURCE_DIR}/thirdparty/bink
    ${CMAKE_SOURCE_DIR}/vgui2/include
)
target_link_libraries(portal2_wasm_client PRIVATE
    $<LINK_LIBRARY:WHOLE_ARCHIVE,engine_client>
    $<LINK_LIBRARY:WHOLE_ARCHIVE,materialsystem_client>
    $<LINK_LIBRARY:WHOLE_ARCHIVE,shaderapidx9>
    $<LINK_LIBRARY:WHOLE_ARCHIVE,stdshader_dx9>
    $<LINK_LIBRARY:WHOLE_ARCHIVE,togl>
    $<LINK_LIBRARY:WHOLE_ARCHIVE,studiorender>
    $<LINK_LIBRARY:WHOLE_ARCHIVE,datacache>
    $<LINK_LIBRARY:WHOLE_ARCHIVE,soundemittersystem>
    $<LINK_LIBRARY:WHOLE_ARCHIVE,scenefilecache>
    $<LINK_LIBRARY:WHOLE_ARCHIVE,vscript>
    $<LINK_LIBRARY:WHOLE_ARCHIVE,inputsystem>
    $<LINK_LIBRARY:WHOLE_ARCHIVE,vgui2>
    $<LINK_LIBRARY:WHOLE_ARCHIVE,vguimatsurface>
    $<LINK_LIBRARY:WHOLE_ARCHIVE,filesystem_stdio>
    $<LINK_LIBRARY:WHOLE_ARCHIVE,vstdlib>
    vgui_controls
    vgui_surfacelib
    shaderlib
    videocfg
    appframework_client
    bitmap
    vtf
    dmxloader
    bzip2
    lzma
    tier3
    tier2
    vpklib
    interfaces
    mathlib
    tier1
    tier0
    vphysics_dll server_dll client_dll matchmaking_dll
)
set_target_properties(portal2_wasm_client PROPERTIES
    SUFFIX ".js"
    LINK_DEPENDS "${CMAKE_SOURCE_DIR}/wasm/shaderpairs.cfg;${CMAKE_SOURCE_DIR}/wasm/ui/playonline.res;${CMAKE_SOURCE_DIR}/wasm/persist_saves.js;${CMAKE_SOURCE_DIR}/wasm/keep_running.js;${CMAKE_SOURCE_DIR}/wasm/webkit_wait.js;${CMAKE_SOURCE_DIR}/wasm/prefetch.js;${CMAKE_SOURCE_DIR}/wasm/map_compile_lib.js"
    LINK_FLAGS "-g0 --profiling-funcs --pre-js ${CMAKE_SOURCE_DIR}/wasm/persist_saves.js --pre-js ${CMAKE_SOURCE_DIR}/wasm/keep_running.js --pre-js ${CMAKE_SOURCE_DIR}/wasm/webkit_wait.js --embed-file ${CMAKE_SOURCE_DIR}/wasm/shaderpairs.cfg@/portal2/shaderpairs.cfg --embed-file ${CMAKE_SOURCE_DIR}/wasm/ui/playonline.res@/portal2/resource/ui/basemodui/playonline.res -lidbfs.js --js-library ${CMAKE_SOURCE_DIR}/wasm/web_audio.js --js-library ${CMAKE_SOURCE_DIR}/wasm/loading_frame.js --js-library ${CMAKE_SOURCE_DIR}/wasm/prefetch.js --js-library ${CMAKE_SOURCE_DIR}/wasm/map_compile_lib.js -pthread -sUSE_SDL=2 -sUSE_FREETYPE=1 -sUSE_LIBJPEG=1 -sUSE_LIBPNG=1 -sFULL_ES3=1 -sMAX_WEBGL_VERSION=2 -sMIN_WEBGL_VERSION=2 -sOFFSCREENCANVAS_SUPPORT=1 -sOFFSCREENCANVASES_TO_PTHREAD='#canvas' -sPTHREAD_POOL_SIZE=12 -sINITIAL_MEMORY=536870912 -sALLOW_MEMORY_GROWTH=1 -sMAXIMUM_MEMORY=1610612736 -sEXIT_RUNTIME=0 -sEXPORTED_FUNCTIONS=['_main','_malloc','_free','_p2wasm_exec','_p2wasm_is_ready'] -sEXPORTED_RUNTIME_METHODS=['ccall','cwrap','FS'] -sPROXY_TO_PTHREAD=1 -sSTACK_SIZE=8388608 -sDEFAULT_PTHREAD_STACK_SIZE=1048576 -Wl,--allow-multiple-definition"
)
