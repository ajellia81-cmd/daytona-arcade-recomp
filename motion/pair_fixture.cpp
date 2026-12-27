#include "arcade_motion.hpp"
#include <cassert>
#include <cstdio>
static auto snapshot(float dx,unsigned base=0) {
    auto s=std::make_unique<rt::Geo::MotionSnapshot>();
    s->start=base*4;
    s->words[base]=0x0fu<<23;
    for(unsigned i=0;i<4;++i)
        s->objects.push_back({base+i+1,1,0,0,i,1,0,{1,0,0,0,1,0,0,0,1,dx,0,0}});
    return s;
}
int main(){
    std::array<uint32_t,0x8000> words{};
    auto geo=std::make_unique<rt::Geo>(std::vector<uint8_t>(8),std::vector<uint8_t>(8),words.data());
    app::ArcadeMotion m;
    m.push(1,snapshot(0)); assert(!m.picture(*geo,.5));
    m.push(2,snapshot(2)); assert(m.picture(*geo,.5));
    m.push(3,snapshot(30)); assert(!m.picture(*geo,.5));
    m.push(5,snapshot(31)); assert(!m.picture(*geo,.5));
    m.clear(); assert(!m.picture(*geo,.5));
    using M=app::ArcadeMotion;
    const auto state=[&] { return m.diagnostic() & 15; };
    m.push(1,snapshot(0)); assert(state()==M::Warmup);
    m.push(2,snapshot(2,0x4000)); assert(state()==M::Ready && m.picture(*geo,.5));
    assert(((m.diagnostic() >> 14) & 1023)==4);
    assert(!m.picture(*geo,1) && state()==M::InvalidPhase);
    m.push(3,snapshot(30)); assert(state()==M::CameraJump && !m.picture(*geo,.5));
    auto mismatch=snapshot(31,0x4000);
    for(auto &object:mismatch->objects) ++object.model;
    m.push(4,std::move(mismatch)); assert(state()==M::TooFewMatches && !m.picture(*geo,.5));
    m.push(5,nullptr); assert(state()==M::NoCapture);
    m.clear(M::FilteredScene); assert(state()==M::FilteredScene);
    std::puts("Pairing: continuity, cut, skipped tick, reset, relocation and status passed");
}
