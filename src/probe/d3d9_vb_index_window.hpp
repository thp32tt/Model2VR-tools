#pragma once
// Pure, bounded D3D9 triangle-list index-window validation. The game owns
// the buffers; this code only validates a previously copied index slice.
#include <d3d9.h>
#include "projected_up_world_source.hpp"
#include "d3d9_primitive_topology.hpp"
#include "model2_camera_projection_fit.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace m2vr::drawprobe {
inline constexpr std::uint32_t kMaxVBBridgeVertices=2048u;
inline constexpr std::uint32_t kMaxVBBridgeTriangles=682u;

struct VBVertexWindow {
    std::uint32_t first=0, count=0;
    std::vector<std::uint32_t> indices; // relative to first
};

inline bool RemapIndexedTriangleList(
    const std::uint8_t* bytes, std::size_t available,
    D3DFORMAT format, std::int32_t base_vertex,
    std::uint32_t min_index, std::uint32_t num_vertices,
    std::uint32_t triangle_count, VBVertexWindow& out) {
    if(!bytes || (format!=D3DFMT_INDEX16 && format!=D3DFMT_INDEX32) ||
       !triangle_count || triangle_count>kMaxVBBridgeTriangles ||
       !num_vertices || num_vertices>65536u ||
       std::uint64_t(min_index)+num_vertices>0x100000000ULL)
        return false;
    const std::size_t width=format==D3DFMT_INDEX16?2u:4u;
    const std::size_t elements=std::size_t(triangle_count)*3u;
    if(elements*width>available)return false;
    std::vector<std::uint32_t> absolute;
    absolute.reserve(elements);
    std::uint32_t low=UINT32_MAX,high=0;
    const auto upper=std::uint64_t(min_index)+num_vertices;
    for(std::size_t i=0;i<elements;++i){
        std::uint32_t index=0;
        if(width==2u){
            std::uint16_t x=0;
            std::memcpy(&x,bytes+i*width,width);
            index=x;
        }else{
            std::memcpy(&index,bytes+i*width,width);
        }
        if(index<min_index || std::uint64_t(index)>=upper)return false;
        // D3D9 DrawIndexedPrimitive addresses vertex at base + index.
        const std::int64_t vertex=std::int64_t(base_vertex)+index;
        if(vertex<0 || vertex>UINT32_MAX)return false;
        const auto actual=static_cast<std::uint32_t>(vertex);
        if(actual<low)low=actual;
        if(actual>high)high=actual;
        absolute.push_back(actual);
    }
    const auto span=std::uint64_t(high)-low+1u;
    if(span>kMaxVBBridgeVertices)return false;
    VBVertexWindow result{};
    result.first=low;
    result.count=static_cast<std::uint32_t>(span);
    result.indices.reserve(elements);
    for(const auto v:absolute)result.indices.push_back(v-low);
    out=std::move(result);
    return true;
}

inline bool RemapSequentialTriangleList(
    std::uint32_t start_vertex,std::uint32_t triangle_count,
    VBVertexWindow& out) {
    if(!triangle_count || triangle_count>kMaxVBBridgeTriangles)return false;
    const std::uint32_t count=triangle_count*3u;
    if(std::uint64_t(start_vertex)+count>0x100000000ULL ||
       count>kMaxVBBridgeVertices)return false;
    VBVertexWindow result{};
    result.first=start_vertex;
    result.count=count;
    result.indices.reserve(count);
    for(std::uint32_t i=0;i<count;++i)result.indices.push_back(i);
    out=std::move(result);
    return true;
}

// Strict original DrawPrimitive/DrawIndexedPrimitive strip/fan/list
// conversion. Source counts (N+2 for strip/fan) are distinct from expanded
// triangle indices (3N). Reuse the already tested signed BaseVertexIndex,
// MinVertexIndex, 16/32-bit, high/low span and overflow validation.
inline bool RemapIndexedTopology(
    const std::uint8_t* data,std::size_t available,D3DFORMAT format,
    D3DPRIMITIVETYPE topology,std::int32_t base_vertex,
    std::uint32_t min_index,std::uint32_t num_vertices,
    std::uint32_t triangle_count,VBVertexWindow& out) {
    const auto count=PrimitiveSourceElementCount(topology,triangle_count);
    if(!data || !count ||
       (format!=D3DFMT_INDEX16 && format!=D3DFMT_INDEX32))return false;
    const std::size_t width=format==D3DFMT_INDEX16?2u:4u;
    if(std::size_t(count)*width>available)return false;
    std::vector<std::uint32_t> original(count);
    for(std::size_t i=0;i<count;++i){
        if(width==2u){
            std::uint16_t value=0;
            std::memcpy(&value,data+i*width,width);
            original[i]=value;
        }else{
            std::memcpy(&original[i],data+i*width,width);
        }
    }
    std::vector<std::uint32_t> triangles;
    if(!ExpandOriginalTriangles(topology,triangle_count,
                                original,triangles))return false;
    return RemapIndexedTriangleList(
        reinterpret_cast<const std::uint8_t*>(triangles.data()),
        triangles.size()*sizeof(std::uint32_t),
        D3DFMT_INDEX32,base_vertex,min_index,num_vertices,
        triangle_count,out);
}
inline bool RemapSequentialTopology(
    std::uint32_t start_vertex,D3DPRIMITIVETYPE topology,
    std::uint32_t triangle_count,VBVertexWindow& out) {
    const auto count=PrimitiveSourceElementCount(topology,triangle_count);
    if(!count || count>kMaxVBBridgeVertices ||
       std::uint64_t(start_vertex)+count>0x100000000ULL)return false;
    std::vector<std::uint32_t> original(count);
    for(std::uint32_t i=0;i<count;++i)original[i]=i;
    VBVertexWindow next{};
    next.first=start_vertex;next.count=count;
    if(!ExpandOriginalTriangles(topology,triangle_count,original,
                                next.indices))return false;
    out=std::move(next);
    return true;
}

// A projected XYZRHW vertex-buffer draw must be expanded in its ACTUAL
// triangle-list order before same-Present CPU projection correlation. No
// index remapping or reused vertex can skip independent screen-XY proof.
// This is only a bounded read-only source extraction, NOT world admission.
// Passive original hardware Draw sampling is intentionally capped at 8
// triangles. A separately proof-owned original game world transaction is
// allowed the bounded 128-triangle/384-corner *same-Draw* stereo source.
enum class ProjectedExpansionUse : std::uint8_t {
    PassiveDiagnostic=0u,
    AuthenticatedWorld=1u
};
inline constexpr std::size_t kMaxPassiveProjectedCorners=24u;
inline constexpr std::size_t kMaxAuthenticatedProjectedCorners=kMaxOriginalProjectionSamples;
inline bool ExpandProjectedVBWindow(
    const std::uint8_t* bytes,std::size_t available,
    std::uint32_t fvf,std::uint32_t stride,
    const VBVertexWindow& window,
    std::vector<std::uint8_t>& expanded,
    ProjectedExpansionUse use=ProjectedExpansionUse::PassiveDiagnostic) {
    const std::size_t max_corners=
        use==ProjectedExpansionUse::PassiveDiagnostic
            ? kMaxPassiveProjectedCorners
            : use==ProjectedExpansionUse::AuthenticatedWorld
                ? kMaxAuthenticatedProjectedCorners : 0u;
    if(!max_corners || !bytes || !ExactProjectedUPWorldFVF(fvf,stride) ||
       !window.count || window.count>kMaxVBBridgeVertices ||
       window.indices.size()<6u ||
       window.indices.size()>max_corners ||
       window.indices.size()%3u ||
       std::uint64_t(window.count)*stride>available)
        return false;
    std::vector<std::uint8_t> next(window.indices.size()*stride);
    for(std::size_t i=0;i<window.indices.size();++i){
        const auto index=window.indices[i];
        if(index>=window.count)return false;
        const auto* vertex=bytes+std::size_t(index)*stride;
        ProjectedUPWorldVertex decoded{};
        if(!DecodeProjectedUPWorldVertex(vertex,fvf,stride,decoded))
            return false;
        std::memcpy(next.data()+i*stride,vertex,stride);
    }
    expanded=std::move(next);
    return true;
}
} // namespace m2vr::drawprobe
