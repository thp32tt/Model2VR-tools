#pragma once
// Same-thread, same-Present-epoch join of source CPU projection and actual
// D3D9 XYZRHW UP draws. This is evidence only, NOT world/HUD proof.
// Raw game pointers and emulator-specific addresses never leave the process.
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include "model2_camera_projection_fit.hpp"

namespace m2vr::drawprobe {
struct ProjectedDrawVertex {
    float x=0.f, y=0.f;
};
// Only a diagnostic screen-coordinate hypothesis for a known shader-UP
// POSITION0 clip vector. Actual shader transforms may differ; a match
// does not calibrate the game camera or authenticate a world draw.
inline bool CandidateClipToViewport(const float clip[4],
                                    std::uint32_t x,std::uint32_t y,
                                    std::uint32_t width,std::uint32_t height,
                                    ProjectedDrawVertex& out) noexcept {
    if(!clip || !width || !height ||
       width>16384u || height>16384u ||
       x>16384u || y>16384u)return false;
    for(std::size_t i=0;i<4;++i)
        if(!std::isfinite(clip[i]))return false;
    const float w=clip[3];
    if(w<0.05f || w>65536.f)return false;
    const float nx=clip[0]/w,ny=clip[1]/w;
    if(!std::isfinite(nx) || !std::isfinite(ny) ||
       std::abs(nx)>1.25f || std::abs(ny)>1.25f)return false;
    const float px=static_cast<float>(x)+
        (nx+1.f)*(static_cast<float>(width)*0.5f);
    const float py=static_cast<float>(y)+
        (1.f-ny)*(static_cast<float>(height)*0.5f);
    if(!std::isfinite(px)||!std::isfinite(py))return false;
    out={px,py};
    return true;
}
struct ProjectedTriangleBatchJoin {
    // First N original triangles from ONE Draw. Each complete member
    // independently matches three distinct same-thread CPU projections.
    // No field here establishes world/HUD classification.
    std::uint32_t inspected=0;
    std::uint32_t complete=0;
    std::uint32_t partial=0;
    std::uint32_t ambiguous=0;
    // Original projected CPU calls must be injectively owned by this
    // physical Draw's vertices. Reused XY is not a second CPU call.
    // Shared strip/fan/indexed vertices count only if their ORIGINAL
    // vertex index is identical; six unique captures are needed to fit.
    std::uint32_t distinct_captures=0;
    std::uint32_t legitimate_shared_vertices=0;
    std::uint32_t alias_violations=0;
    std::uint32_t common_source_caller_rva=0;
    std::uint32_t common_matrix_identity=0;
    std::uint32_t common_matrix_fingerprint=0;
    std::uint32_t common_geometry_command=0;
    bool mixed_geometry_command=false;
    bool mixed_matrix_identity=false;
    bool mixed_matrix_fingerprint=false;
    // Filled only from individually complete original triangles; never
    // admits a mixed CPU caller as calibrated camera source.
    // Expanded per-triangle vertices feed the independent-eye raster in
    // authentic index/winding order. They may intentionally repeat a CPU
    // projector point when a real original strip/fan/IB shares a vertex.
    std::array<SourceProjectionSample,kMaxOriginalProjectionSamples> camera_samples{};
    std::size_t camera_sample_count=0u;
    // Optical least-squares must use each original CPU projector invocation
    // ONCE. Repeated triangles must not overweight an indexed fan center or
    // manufacture an apparently high-confidence camera / stereo pose.
    std::array<SourceProjectionSample,kMaxOriginalProjectionSamples> fit_samples{};
    std::size_t fit_sample_count=0u;
    bool CompleteSameSource(bool continuation=false) const noexcept {
        return inspected>=(continuation?1u:2u) && complete==inspected &&
            distinct_captures>=(continuation?3u:6u) &&
            fit_sample_count==distinct_captures &&
            alias_violations==0u &&
            ambiguous==0u && partial==0u && !mixed_matrix_identity &&
            !mixed_matrix_fingerprint &&
            common_source_caller_rva!=0u &&
            camera_sample_count==std::size_t(complete)*3u;
    }
    // Stronger admission for the opt-in original projected-world raster.
    // Passive reports may keep unknown-matrix candidates, but they must
    // not become independent-eye world pixels without stable original
    // matrix contents AND a coherent per-batch geometry command.
    // Neither condition alone is a game-world/HUD ownership proof.
    bool StableOriginalProjectionProvenance(bool continuation=false) const noexcept {
        return CompleteSameSource(continuation) && common_matrix_identity!=0u &&
            common_matrix_fingerprint!=0u && !mixed_geometry_command;
    }
};
struct ProjectedSourceJoin {
    std::uint32_t matched=0;
    std::uint32_t ambiguous=0;
    std::uint32_t source_caller_rva=0;
    std::uint32_t matrix_identity=0;
    std::uint32_t matrix_fingerprint=0;
    std::uint32_t geometry_command=0;
    bool mixed_geometry_command=false;
    bool mixed_matrix_identity=false;
    bool mixed_matrix_fingerprint=false;
    std::array<std::array<float,3>,3> source_xyz{};
    // Internal ring identities (not game addresses) for batch-wide
    // source uniqueness. Never exported over log or Win32/Win64 IPC.
    std::array<std::size_t,3> capture_slots{
        static_cast<std::size_t>(-1),
        static_cast<std::size_t>(-1),
        static_cast<std::size_t>(-1)};
    // Three distinct, unambiguous matches are a correlation candidate;
    // they do NOT independently authenticate a world pass or camera units.
    bool Complete() const noexcept {
        return matched==3u && ambiguous==0u &&
               !mixed_matrix_identity && !mixed_matrix_fingerprint &&
               source_caller_rva!=0u;
    }
};
class ProjectDrawCorrelator final {
public:
    static constexpr std::size_t kCapacity=1024u;
    static constexpr std::size_t kBuckets=2048u;
    static constexpr float kMaxDeltaPixels=0.25f;
    // Source projected by one original D3D9 Draw cannot be recycled by a
    // later Draw in the SAME Present merely because its XY matches again.
    void RetireOriginalDraw(std::uint64_t epoch) noexcept {
        if(!epoch || epoch<epoch_)return;
        epoch_=epoch; ResetSamples();
    }
    void Capture(std::uint64_t epoch,std::uint32_t caller_rva,
                 const float source_xyz[3],
                 const float projected_xyz[3],
                 std::uint32_t matrix_identity=0u,
                 std::uint32_t matrix_fingerprint=0u,
                 std::uint32_t geometry_command=0u) noexcept {
        if(!epoch || epoch<epoch_ || !caller_rva || !source_xyz ||
           !projected_xyz)return;
        for(std::size_t i=0;i<3;++i) {
            if(!std::isfinite(source_xyz[i]) ||
               !std::isfinite(projected_xyz[i]) ||
               std::abs(source_xyz[i])>10000000.f ||
               std::abs(projected_xyz[i])>10000000.f)return;
        }
        // A new Present/Reset epoch prevents cached screen vertices from
        // being reinterpreted as current CPU-world points.
        if(epoch_!=epoch){
            epoch_=epoch;
            ResetSamples();
        }
        // Losing an earlier source sample would hide an ambiguity. Poison
        // the original Draw on capacity overflow instead of overwriting it.
        if(size_==kCapacity){overflow_=true;return;}
        Entry& entry=entries_[size_];
        for(std::size_t i=0;i<3;++i)entry.source[i]=source_xyz[i];
        entry.x=projected_xyz[0];
        entry.y=projected_xyz[1];
        entry.caller_rva=caller_rva;
        entry.matrix_identity=matrix_identity;
        entry.matrix_fingerprint=matrix_fingerprint;
        entry.geometry_command=geometry_command;
        entry.cell_x=Cell(entry.x);entry.cell_y=Cell(entry.y);
        auto& bucket=buckets_[Hash(entry.cell_x,entry.cell_y)];
        entry.next=bucket.generation==generation_?bucket.head:kCapacity;
        bucket={generation_,size_++};
    }
    std::uint32_t CommonGeometryCommand(std::uint64_t epoch)const noexcept{
        if(!epoch||epoch!=epoch_||overflow_||!size_)return 0u;
        const auto geometry=entries_[0].geometry_command;
        if(!geometry)return 0u;
        for(std::size_t i=1;i<size_;++i)if(entries_[i].geometry_command!=geometry)return 0u;
        return geometry;
    }
    ProjectedSourceJoin Match(std::uint64_t epoch,
                              const ProjectedDrawVertex* vertices,
                              std::size_t count) const noexcept {
        ProjectedSourceJoin result{};
        if(!epoch || epoch!=epoch_ || !vertices || count!=3u||overflow_)return result;
        std::array<std::size_t,3> chosen{
            kCapacity,kCapacity,kCapacity};
        std::uint32_t common_caller=0u;
        std::uint32_t common_matrix=0u;
        std::uint32_t common_fingerprint=0u;
        std::uint32_t common_geometry=0u;
        for(std::size_t v=0;v<count;++v){
            const auto& pos=vertices[v];
            if(!std::isfinite(pos.x)||!std::isfinite(pos.y)||
               std::abs(pos.x)>10000000.f||std::abs(pos.y)>10000000.f)return {};
            std::size_t match_index=kCapacity;
            unsigned hits=0u;
            // Exact same 0.25-pixel test, but only inspect the 3x3 adjacent
            // quantized cells. Hash collisions never change membership.
            const auto cx=Cell(pos.x),cy=Cell(pos.y);
            for(int dy=-1;dy<=1&&hits<2u;++dy)for(int dx=-1;dx<=1&&hits<2u;++dx){
                const auto x=cx+dx,y=cy+dy;
                const auto& bucket=buckets_[Hash(x,y)];
                if(bucket.generation!=generation_)continue;
                for(auto i=bucket.head;i<kCapacity;i=entries_[i].next){
                    const auto& sample=entries_[i];
                    if(sample.cell_x==x&&sample.cell_y==y&&
                       std::abs(sample.x-pos.x)<=kMaxDeltaPixels&&
                       std::abs(sample.y-pos.y)<=kMaxDeltaPixels){
                        ++hits;match_index=i;
                        if(hits>1u)break;
                    }
                }
            }
            if(hits>1u){++result.ambiguous;continue;}
            if(hits==0u)continue;
            bool reused=false;
            for(std::size_t j=0;j<v;++j)
                if(chosen[j]==match_index){reused=true;break;}
            if(reused){++result.ambiguous;continue;}
            chosen[v]=match_index;
            result.capture_slots[v]=match_index;
            const auto& sample=entries_[match_index];
            result.source_xyz[v]=sample.source;
            if(!result.matched){
                common_caller=sample.caller_rva;
                common_matrix=sample.matrix_identity;
                common_fingerprint=sample.matrix_fingerprint;
                common_geometry=sample.geometry_command;
            }else{
                if(common_caller!=sample.caller_rva)common_caller=0u;
                if(common_matrix!=sample.matrix_identity)
                    result.mixed_matrix_identity=true;
                // Detect in-place edits even when the active matrix pointer
                // and original CPU projection caller are unchanged.
                if(common_fingerprint!=sample.matrix_fingerprint)
                    result.mixed_matrix_fingerprint=true;
                // Command stream may legitimately advance while drawing
                // multiple polygons; record its diversity but do not
                // promote or reject gameplay-world ownership from it.
                if(common_geometry!=sample.geometry_command)
                    result.mixed_geometry_command=true;
            }
            ++result.matched;
        }
        result.source_caller_rva=common_caller;
        result.matrix_identity=result.mixed_matrix_identity?0u:common_matrix;
        result.matrix_fingerprint=
            result.mixed_matrix_fingerprint?0u:common_fingerprint;
        result.geometry_command=
            result.mixed_geometry_command?0u:common_geometry;
        return result;
    }
    // One bounded authentic Draw up to 256 triangles, not a sequence of
    // fabricated replays. The CPU source store can hold all 768 corners.
    static constexpr std::size_t kMaxJoinTriangles=
        kMaxOriginalProjectionSamples/3u;
    // Passive diagnostics stay at eight triangles; only a separately
    // authenticated world-source adapter may join all 256.
    static constexpr std::size_t kMaxDiagnosticJoinTriangles=8u;
    static_assert(kMaxOriginalProjectionSamples<=kCapacity);
    ProjectedTriangleBatchJoin MatchTriangleList(
        std::uint64_t epoch,const ProjectedDrawVertex* vertices,
        std::size_t vertex_count,
        const std::uint32_t* original_vertex_ids=nullptr,bool continuation=false) const noexcept {
        ProjectedTriangleBatchJoin batch{};
        // The same original CPU capture can be shared by an indexed,
        // strip or fan triangle ONLY for the same authentic source vertex.
        // With no index provenance, every expanded vertex is distinct.
        // No heap allocation and no original pointer/geometry exposure.
        std::array<std::uint8_t,kCapacity> visited{};
        std::array<std::uint32_t,kCapacity> source_vertex_ids{};
        // Reverse binding is equally important: one authentic original
        // vertex ID cannot borrow two DIFFERENT projector invocations.
        // At most 768 distinct IDs in 2048 slots. Full-key equality is
        // mandatory even when two source IDs hash to the same bucket.
        struct ReverseEntry {std::uint32_t id=0;std::uint16_t capture=0;};
        std::array<ReverseEntry,kBuckets> reverse{};
        const auto find_reverse=[&](std::uint32_t id)->ReverseEntry*{
            std::size_t at=(id*0x9e3779b1u)&(kBuckets-1u);
            for(std::size_t tries=0;tries<reverse.size();++tries){
                auto& item=reverse[at];
                if(!item.capture||item.id==id)return &item;
                at=(at+1u)&(kBuckets-1u);
            }
            return nullptr;
        };
        static_assert(kCapacity<65535u&&kMaxOriginalProjectionSamples<kBuckets);
        if(!vertices || !epoch || vertex_count<3u ||
           vertex_count%3u || vertex_count>3u*kMaxJoinTriangles)
            return batch;
        for(std::size_t i=0;i<vertex_count;i+=3u){
            const auto join=Match(epoch,vertices+i,3u);
            ++batch.inspected;
            if(join.Complete()){
                // All-or-nothing per-triangle slot ownership. Do not
                // accept three locally complete matches if any CPU
                // projector invocation already belonged to a DIFFERENT
                // vertex in this same original physical Draw.
                bool alias=false;
                for(std::size_t v=0;v<3u;++v) {
                    const auto slot=join.capture_slots[v];
                    const auto source_id=original_vertex_ids
                        ?original_vertex_ids[i+v]
                        :static_cast<std::uint32_t>(i+v);
                    if(slot>=kCapacity ||
                       (visited[slot] && source_vertex_ids[slot]!=source_id))
                        alias=true;
                    const auto* reverse_entry=find_reverse(source_id);
                    if(!reverse_entry||
                       (reverse_entry->capture&&reverse_entry->capture!=slot+1u))
                        alias=true;
                    // Also reject two distinct captures with the SAME
                    // original vertex ID inside the current triangle,
                    // before any of this triangle is committed.
                    for(std::size_t previous=0;previous<v;++previous) {
                        if((original_vertex_ids
                                ?original_vertex_ids[i+previous]
                                :static_cast<std::uint32_t>(i+previous))
                            ==source_id &&
                           join.capture_slots[previous]!=slot)
                            alias=true;
                    }
                }
                if(alias){
                    ++batch.alias_violations;
                    ++batch.ambiguous;
                    ++batch.partial;
                    continue;
                }
                for(std::size_t v=0;v<3u;++v) {
                    const auto slot=join.capture_slots[v];
                    if(visited[slot]) {
                        ++batch.legitimate_shared_vertices;
                    } else {
                        visited[slot]=1u;
                        source_vertex_ids[slot]=original_vertex_ids
                            ?original_vertex_ids[i+v]
                            :static_cast<std::uint32_t>(i+v);
                        // Commit only after all three vertex aliases
                        // were checked. Hash collisions never hide an ID.
                        auto* reverse_entry=find_reverse(source_vertex_ids[slot]);
                        if(!reverse_entry)return {};
                        *reverse_entry={source_vertex_ids[slot],
                            static_cast<std::uint16_t>(slot+1u)};
                        // One camera fit sample per authentic source vertex,
                        // while the expanded world triangles retain repeats.
                        auto& fit=batch.fit_samples[batch.fit_sample_count++];
                        fit.source_xyz=join.source_xyz[v];
                        fit.screen_xy={vertices[i+v].x,vertices[i+v].y};
                        ++batch.distinct_captures;
                    }
                }
                if(!batch.complete){
                    batch.common_source_caller_rva=join.source_caller_rva;
                    batch.common_matrix_identity=join.matrix_identity;
                    batch.common_matrix_fingerprint=join.matrix_fingerprint;
                    batch.common_geometry_command=join.geometry_command;
                }else{
                    if(batch.common_source_caller_rva!=join.source_caller_rva)
                        batch.common_source_caller_rva=0u;
                    if(batch.common_matrix_identity!=join.matrix_identity)
                        batch.mixed_matrix_identity=true;
                    if(batch.common_matrix_fingerprint!=join.matrix_fingerprint)
                        batch.mixed_matrix_fingerprint=true;
                    if(batch.common_geometry_command!=join.geometry_command)
                        batch.mixed_geometry_command=true;
                }
                for(std::size_t v=0;v<3u;++v) {
                    auto& dest=batch.camera_samples[batch.camera_sample_count++];
                    dest.source_xyz=join.source_xyz[v];
                    dest.screen_xy={vertices[i+v].x,vertices[i+v].y};
                }
                ++batch.complete;
            }else if(join.matched){
                ++batch.partial;
            }
            if(join.ambiguous)++batch.ambiguous;
            if(join.mixed_matrix_identity)batch.mixed_matrix_identity=true;
            if(join.mixed_matrix_fingerprint)batch.mixed_matrix_fingerprint=true;
            if(join.mixed_geometry_command)batch.mixed_geometry_command=true;
        }
        // A fitted camera needs at least six INDEPENDENT original CPU
        // projections. No offline report may claim a complete source
        // caller from a 2-triangle fan repeating only four samples.
        if(batch.distinct_captures<(continuation?3u:6u) || batch.alias_violations)
            batch.common_source_caller_rva=0u;
        return batch;
    }
private:
    static std::int32_t Cell(float x)noexcept{return static_cast<std::int32_t>(std::floor(double(x)*4.0));}
    static std::size_t Hash(std::int32_t x,std::int32_t y)noexcept{
        return ((std::uint32_t(x)*0x9e3779b1u)^(std::uint32_t(y)*0x85ebca6bu))&(kBuckets-1u);
    }
    struct Bucket{std::uint32_t generation=0;std::size_t head=kCapacity;};
    void ResetSamples()noexcept{
        size_=0;overflow_=false;
        if(++generation_==0u){for(auto& b:buckets_)b={};generation_=1u;}
    }
    struct Entry {
        std::array<float,3> source{};
        float x=0.f,y=0.f;
        std::uint32_t caller_rva=0u;
        std::uint32_t matrix_identity=0u;
        std::uint32_t matrix_fingerprint=0u;
        std::uint32_t geometry_command=0u;
        std::int32_t cell_x=0,cell_y=0;
        std::size_t next=kCapacity;
    };
    std::array<Entry,kCapacity> entries_{};
    std::array<Bucket,kBuckets> buckets_{};
    std::uint64_t epoch_=0u;
    std::size_t size_=0u;
    std::uint32_t generation_=1u;
    bool overflow_=false;
};
// ProjectVertexToScreen and IDirect3DDevice9::Draw callbacks on the
// same thread share one bounded witness; unrelated threads cannot join.
inline ProjectDrawCorrelator& ThreadProjectDrawCorrelator() noexcept {
    thread_local ProjectDrawCorrelator state{};
    return state;
}
inline std::atomic<std::uint64_t> g_project_draw_epoch{1u};
inline std::uint64_t CurrentProjectDrawEpoch() noexcept {
    return g_project_draw_epoch.load(std::memory_order_relaxed);
}
inline void NextProjectDrawEpoch() noexcept {
    g_project_draw_epoch.fetch_add(1u,std::memory_order_relaxed);
}
// Retire original CPU projection evidence at each PHYSICAL D3D9 Draw
// method exit, including secondary-device Draw. Never touch FFB/ticks.
struct ScopedOriginalDrawBoundary final {
    ScopedOriginalDrawBoundary() noexcept = default;
    ~ScopedOriginalDrawBoundary() noexcept {
        ThreadProjectDrawCorrelator().RetireOriginalDraw(CurrentProjectDrawEpoch());
    }
    ScopedOriginalDrawBoundary(const ScopedOriginalDrawBoundary&)=delete;
    ScopedOriginalDrawBoundary& operator=(const ScopedOriginalDrawBoundary&)=delete;
};
} // namespace m2vr::drawprobe
