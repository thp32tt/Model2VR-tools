// A C-style SDK vtable supplies independent ABI offset evidence.
#define CINTERFACE
#include <windows.h>
#include <d3d9.h>
#include <cstddef>
static_assert(offsetof(IDirect3DDevice9Vtbl,ProcessVertices)/sizeof(void*)==85);
static_assert(offsetof(IDirect3DDevice9Vtbl,CreateVertexShader)/sizeof(void*)==91);
static_assert(offsetof(IDirect3DDevice9Vtbl,CreatePixelShader)/sizeof(void*)==106);
