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
    static Key relative_key(const S& s,const O& x) {
        // Model 2 read_start is a byte address; the decoder slot is a word
        // index after reading the opcode. A relocated list keeps relative
        // command positions. Keep the complete draw signature in the key.
        auto k=key(x);
        std::get<0>(k)=(x.slot - ((s.start & 0x1ffffu)/4)) & 0x7fffu;
        return k;
    }
    static Key signature(const O& x) {
        auto k=key(x);
        std::get<0>(k)=0; // Draw signature without its physical slot.
        return k;
    }
    std::unique_ptr<S> current_;
    std::vector<O> start_, work_;
    uint64_t frame_ = 0;
    bool valid_ = false;
public:
    enum Status : unsigned { Off, FilteredScene, NoCapture, Warmup, TickGap, RasterChange,
        TooFewMatches, NoCameraConsensus, CameraJump, RotationCut, Ready, InvalidPhase, PartialLocal };
private:
    Status status_ = Warmup;
    Status ready_status_ = Ready;
    unsigned objects_ = 0, matches_ = 0;
public:
    void clear(Status why=Off) {
        current_.reset(); start_.clear(); work_.clear(); valid_=false;
        status_=why; objects_=matches_=0;
    }
    uint64_t diagnostic() const {
        return unsigned(status_) | (uint64_t(std::min(objects_,1023u)) << 4)
            | (uint64_t(std::min(matches_,1023u)) << 14);
    }
    void push(uint64_t frame, std::unique_ptr<S> next) {
        valid_=false;
        matches_=0;
        if(!next) { clear(NoCapture); return; }
        objects_=static_cast<unsigned>(next->objects.size());
        status_=!current_ ? Warmup : frame!=frame_+1 ? TickGap : RasterChange;
        if(current_ && frame==frame_+1 && current_->wide_margin==next->wide_margin &&
           current_->raster.master_z_clip==next->raster.master_z_clip) {
            const bool relocated=(current_->start & 0x1ffffu)!=(next->start & 0x1ffffu);
            const auto match_key=[&](const S& s,const O& x) {
                return relocated ? relative_key(s,x) : key(x);
            };
            std::map<Key,const O*> by_key;
            for(const auto& x:current_->objects) {
                auto [it, fresh]=by_key.emplace(match_key(*current_,x),&x);
                if(!fresh) it->second=nullptr;
            }
            std::map<Key,unsigned> uses;
            for(const auto& x:next->objects) ++uses[match_key(*next,x)];
            // First pair by exact command identity. Then recover commands
            // shifted by a list insertion/removal, only for signatures that
            // occur exactly once on both sides. Never guess for repeated cars.
            std::map<Key,const O*> previous_unique;
            std::map<Key,unsigned> next_uses;
            for(const auto& x:current_->objects) {
                auto [it,fresh]=previous_unique.emplace(signature(x),&x);
                if(!fresh) it->second=nullptr;
            }
            for(const auto& x:next->objects) ++next_uses[signature(x)];
            motion::Snapshot a{},b{};
            start_=next->objects;
            unsigned n=0;
            for(auto& x:start_) {
                const auto k=match_key(*next,x);
                auto it=by_key.find(k);
                const O* old=it!=by_key.end() && uses[k]==1 ? it->second : nullptr;
                if(!old && next_uses[signature(x)]==1) {
                    const auto unique=previous_unique.find(signature(x));
                    if(unique!=previous_unique.end()) old=unique->second;
                }
                if(!old || !motion::finite(old->matrix) || !motion::finite(x.matrix)) continue;
                const auto& y=old->matrix;
                a.objects.push_back({n,0,y}); b.objects.push_back({n++,0,x.matrix});
                x.matrix=y;
            }
            matches_=n;
            auto camera=n>=3 ? motion::camera_shift(a,b) : std::nullopt;
            // Allow a small spread during turns (translation is only an
            // approximation), only when most of the display list matched.
            if(!camera && n>=8 && n*4>=next->objects.size()*3)
                camera=motion::camera_shift(a,b,.35f);
            if(n<3 || n<next->objects.size()/2) status_=TooFewMatches;
            else {
                // A turn can give distant objects different apparent
                // translations even when the scene remains continuous.
                // Keep the cut check, then use a tighter per-object limit
                // if those translations do not agree.
                unsigned stable=0, local=0;
                for(size_t i=0;i<a.objects.size();++i) {
                    const auto& old=a.objects[i].matrix;
                    const auto& now=b.objects[i].matrix;
                    bool rotation_ok=true, local_ok=true;
                    for(unsigned j=0;j<9;++j) {
                        const float delta=std::abs(old[j]-now[j]);
                        rotation_ok &= delta<=.25f;
                        local_ok &= delta<=.08f;
                    }
                    for(unsigned j=9;j<12;++j) local_ok &= std::abs(old[j]-now[j])<=8.f;
                    stable+=rotation_ok;
                    local+=local_ok;
                }
                if(stable<=n/2) status_=RotationCut;
                else if(camera && !std::all_of(camera->begin(),camera->end(),[](float v){return std::abs(v)<=8.f;}))
                    status_=CameraJump;
                else if(!camera && local<=n/2) status_=NoCameraConsensus;
                else {
                    bool moving=false;
                    for(size_t i=0;i<start_.size();++i) {
                        auto& src=start_[i].matrix;
                        const auto& dst=next->objects[i].matrix;
                        const float rotation_limit=camera ? .25f : .08f;
                        bool safe=motion::finite(src) && motion::finite(dst);
                        for(unsigned j=0;j<9;++j) safe &= std::abs(dst[j]-src[j])<=rotation_limit;
                        for(unsigned j=9;j<12;++j)
                            safe &= std::abs(dst[j]-src[j]-(camera ? (*camera)[j-9] : 0.f))<=8.f;
                        if(!safe) src=dst;
                        else moving |= src!=dst;
                    }
                    valid_=moving;
                    ready_status_=camera ? Ready : PartialLocal;
                    status_=valid_ ? ready_status_ : NoCameraConsensus;
                }
            }
        }
        current_=std::move(next);
        frame_=frame;
    }
    std::optional<std::vector<rt::GeoPoly>> picture(const rt::Geo& geo,float t) {
        if(!valid_) return {};
        if(!std::isfinite(t) || t<0 || t>=1) { status_=InvalidPhase; return {}; }
        status_=ready_status_;
        work_=current_->objects;
        for(size_t i=0;i<work_.size();++i)
            work_[i].matrix=motion::interpolate(start_[i].matrix,work_[i].matrix,t);
        return geo.replay_motion(*current_,work_);
    }
};
}
