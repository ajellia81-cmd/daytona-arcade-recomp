#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

namespace motion {
constexpr double hz = 57.52;
using Matrix = std::array<float, 12>;
struct Object { uint32_t model, texture; Matrix matrix; };
struct Snapshot {
    uint64_t frame, scene;
    double simulation_time;
    std::vector<Object> objects;
};
struct Sample { uint64_t older, newer; double display_time, fraction; };
inline std::optional<Sample> sample(const Snapshot& a, const Snapshot& b, double display) {
    const double step = b.simulation_time - a.simulation_time;
    if (a.scene != b.scene || b.frame <= a.frame || b.frame-a.frame != 1 ||
        !std::isfinite(display) || !std::isfinite(step) || step <= 0 ||
        display < b.simulation_time || display >= b.simulation_time + step)
        return {};
    return Sample{a.frame,b.frame,display,std::clamp((display-b.simulation_time)/step,0.,1.)};
}
inline bool finite(const Matrix& m) {
    return std::all_of(m.begin(),m.end(),[](float x){return std::isfinite(x);});
}
// Conservative first-stage matching: uniquely identified models only.
// Repeated models stay at the latest transform until camera-aware matching is available.
inline std::optional<size_t> unique(const std::vector<Object>& v,const Object& x) {
    std::optional<size_t> found;
    for(size_t i=0;i<v.size();++i)
        if(v[i].model==x.model && v[i].texture==x.texture) {
            if(found) return {};
            found=i;
        }
    return found;
}
using Shift = std::array<float,3>;
// A consensus translation is useful only when independent unique anchors agree.
inline std::optional<Shift> camera_shift(const Snapshot& a,const Snapshot& b,float tolerance=.1f) {
    std::vector<Shift> candidates;
    for(const auto& x:b.objects) {
        auto p=unique(a.objects,x);
        if(!p || !unique(b.objects,x) || !finite(x.matrix) || !finite(a.objects[*p].matrix))
            continue;
        const auto& y=a.objects[*p].matrix;
        candidates.push_back({x.matrix[9]-y[9],x.matrix[10]-y[10],x.matrix[11]-y[11]});
    }
    if(candidates.size()<3) return {};
    Shift median{};
    for(size_t k=0;k<3;++k) {
        std::vector<float> axis;
        for(const auto& c:candidates) axis.push_back(c[k]);
        auto middle=axis.begin()+axis.size()/2;
        std::nth_element(axis.begin(),middle,axis.end());
        median[k]=*middle;
    }
    size_t agrees=0;
    for(const auto& c:candidates) {
        float error=0;
        for(size_t k=0;k<3;++k) error=std::max(error,std::abs(c[k]-median[k]));
        agrees+=error<=tolerance;
    }
    return agrees>candidates.size()/2 ? std::optional<Shift>(median) : std::nullopt;
}
inline Matrix interpolate(const Matrix& a,const Matrix& b,float t) {
    if (!finite(a) || !finite(b) || !std::isfinite(t)) return b;
    for(size_t i=0;i<9;++i) if(std::abs(a[i]-b[i])>0.25f) return b;
    t=std::clamp(t,0.f,1.f);
    Matrix m;
    for(size_t i=0;i<m.size();++i) m[i]=std::lerp(a[i],b[i],t);
    return m;
}
}
