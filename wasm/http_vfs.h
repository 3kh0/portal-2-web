#ifndef PORTAL2_WASM_HTTP_VFS_H
#define PORTAL2_WASM_HTTP_VFS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int WasmHttp_IsAvailable( void );

int WasmHttp_ReadRange( const char *pszVfsPath, uint32_t offset, uint32_t numBytes, void *pOutBuf );

int WasmHttp_FetchToFile( const char *pszRelAssetPath, const char *pszVfsDestPath );

int WasmHttp_EnsureFile( const char *pszVfsPath );

#ifdef __cplusplus
}
#endif

#endif // PORTAL2_WASM_HTTP_VFS_H
