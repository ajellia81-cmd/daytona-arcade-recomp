#include "arcade_motion.hpp"
#include <cassert>
#include <cstdio>
static auto snapshot(float dx) {
    auto s=std::make_unique<rt::Geo::MotionSnapshot>();
    s->start=0;
    s->words[0]=0x0fu<<23;
    for(unsigned i=0;i<4;++i)
        s->objects.push_back({i,1,0,0,i,1,0,{1,0,0,0,1,0,0,0,1,dx,0,0}});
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
    std::puts("Pairing: continuity, cut, skipped tick and reset passed");
}
