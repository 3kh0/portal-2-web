#ifndef PORTAL2_WASM_WEBGL2_GLENTRYPOINTS_H
#define PORTAL2_WASM_WEBGL2_GLENTRYPOINTS_H

#ifdef __cplusplus
extern "C" {
#endif

void *WasmWebGL2_GetProcAddress( const char *pszName );

int WasmWebGL2_HasExtension( const char *pszExt );

#ifdef __cplusplus
}
#endif

#endif // PORTAL2_WASM_WEBGL2_GLENTRYPOINTS_H
