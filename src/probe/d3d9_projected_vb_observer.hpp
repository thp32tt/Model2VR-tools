#pragma once
// Read-only original D3D9 VB/IB -> same-thread CPU projector correspondence.
// A successful correlation is a CANDIDATE, never gameplay world permission.
#include "project_draw_correlator.hpp"
#include <d3d9.h>
#include <vector>
#include <cstdint>
namespace m2vr::drawprobe {
// Actual stream-zero exact shader declaration + read-only VB/IB window.
// Original index topology and buffer contents remain untouched.
bool CopyOriginalShaderVBTopology(IDirect3DDevice9* device,bool indexed,
    D3DPRIMITIVETYPE topology,UINT start,INT base_vertex,UINT min_vertex,
    UINT num_vertices,UINT triangles,std::vector<std::uint8_t>& vertices,
    std::vector<std::uint32_t>& expanded)noexcept;
bool CopyOriginalScreenVBTopology(IDirect3DDevice9* device,bool indexed,
    D3DPRIMITIVETYPE topology,UINT start,INT base_vertex,UINT min_vertex,
    UINT num_vertices,UINT triangles,std::vector<std::uint8_t>& vertices,
    std::vector<std::uint32_t>& expanded)noexcept;
bool InspectProjectedD3D9VBTopologyJoin(
    IDirect3DDevice9* device,bool indexed,D3DPRIMITIVETYPE topology,
    UINT start_vertex,INT base_vertex,
    UINT min_vertex,UINT num_vertices,
    UINT start_index,UINT primitive_count,
    ProjectedTriangleBatchJoin& result) noexcept;
bool InspectProjectedD3D9VBJoin(
    IDirect3DDevice9* device,bool indexed,
    UINT start_vertex,INT base_vertex,
    UINT min_vertex,UINT num_vertices,
    UINT start_index,UINT primitive_count,
    ProjectedTriangleBatchJoin& result) noexcept;
} // namespace m2vr::drawprobe
