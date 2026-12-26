#pragma once
#include "runtime/geo.h"
#include "motion.hpp"
#include <map>
#include <tuple>
namespace app {
class ArcadeMotion {
    // Object identities come from the arcade decoder, not XBLA addresses.
    using O = rt::Geo::MotionObject;
    using S = rt::Geo::MotionSnapshot;
    using Key = std::tuple<uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t>;
    static Key key(const O& x) {
        return {x.slot,x.opcode,x.texture_points,x.texture_header,x.model,x.count,x.mode};
    }
    std::unique_ptr<S> current_;
    std::vector<O> start_, work_;
    uint64_t frame_ = 0;
    bool valid_ = false;
public:
    void clear() { current_.reset(); start_.clear(); work_.clear(); valid_=false; }
    void push(uint64_t frame, std::unique_ptr<S> next) {
        valid_=false;
        if(!next) { clear(); return; }
        if(current_ && frame==frame_+1 && current_->wide_margin==next->wide_margin &&
           current_->raster.master_z_clip==next->raster.master_z_clip) {
            std::map<Key,const O*> by_key;
            for(const auto& x:current_->objects) {
                auto [it, fresh]=by_key.emplace(key(x),&x);
                if(!fresh) it->second=nullptr;
            }
            std::map<Key,unsigned> uses;
            for(const auto& x:next->objects) ++uses[key(x)];
            motion::Snapshot a{},b{};
            start_=next->objects;
            unsigned n=0;
            for(auto& x:start_) {
                const auto k=key(x);
                auto it=by_key.find(k);
                if(it==by_key.end() || !it->second || uses[k]!=1) continue;
                const auto& y=it->second->matrix;
                if(!motion::finite(y) || !motion::finite(x.matrix)) continue;
                a.objects.push_back({n,0,y}); b.objects.push_back({n++,0,x.matrix});
                x.matrix=y;
            }
            auto camera=motion::camera_shift(a,b);
            valid_=camera && next->objects.size()>=3 && n>=next->objects.size()/2 &&
                std::all_of(camera->begin(),camera->end(),[](float v){return std::abs(v)<=8.f;});
            if(valid_) {
                // Reject a large camera rotation before rendering any interpolated object.
                unsigned stable=0;
                for(size_t i=0;i<a.objects.size();++i) {
                    bool ok=true;
                    for(unsigned j=0;j<9;++j)
                        ok &= std::abs(a.objects[i].matrix[j]-b.objects[i].matrix[j]) <= .25f;
                    stable+=ok;
                }
                valid_=stable>n/2;
            }
            if(valid_) for(size_t i=0;i<start_.size();++i) {
                const auto& dst=next->objects[i].matrix;
                for(unsigned j=9;j<12;++j)
                    if(std::abs(dst[j]-start_[i].matrix[j]-(*camera)[j-9])>8.f) {
                        start_[i].matrix=dst; break;
                    }
            }
        }
        current_=std::move(next);
        frame_=frame;
    }
    std::optional<std::vector<rt::GeoPoly>> picture(const rt::Geo& geo,float t) {
        if(!valid_ || !std::isfinite(t) || t<0 || t>=1) return {};
        work_=current_->objects;
        for(size_t i=0;i<work_.size();++i)
            work_[i].matrix=motion::interpolate(start_[i].matrix,work_[i].matrix,t);
        return geo.replay_motion(*current_,work_);
    }
};
}
