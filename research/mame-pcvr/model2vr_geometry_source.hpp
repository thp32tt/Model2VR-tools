// SPDX-License-Identifier: GPL-2.0-or-later
// Independent metadata at the synchronous MAME HLE geometry command boundary.
#pragma once
#include <array>
#include <cmath>
#include <cstdint>

namespace model2vr_mame {
enum class GeometryKind : unsigned {Unknown=0, Object=1, Direct=2};
struct GeometrySource {
    GeometryKind kind=GeometryKind::Unknown;
    float focus_x=0,focus_y=0;
    std::array<float,12> matrix{};
    static GeometrySource Object(float x,float y,const float* m) noexcept {
        GeometrySource s;
        if(!m||!std::isfinite(x)||!std::isfinite(y)||x==0||y==0)return s;
        for(unsigned i=0;i<12;++i){
            if(!std::isfinite(m[i]))return {};
            s.matrix[i]=m[i];
        }
        s.kind=GeometryKind::Object;s.focus_x=x;s.focus_y=y;return s;
    }
    static GeometrySource Direct() noexcept {
        GeometrySource s;s.kind=GeometryKind::Direct;return s;
    }
};
class GeometryScope {
public:
    GeometryScope(GeometrySource& active,GeometrySource next,bool idle) noexcept
        :active_(active),previous_(active){active_=idle?next:GeometrySource{};}
    ~GeometryScope(){active_=previous_;}
    GeometryScope(const GeometryScope&)=delete;
    GeometryScope& operator=(const GeometryScope&)=delete;
private:
    GeometrySource& active_;
    GeometrySource previous_;
};
}
