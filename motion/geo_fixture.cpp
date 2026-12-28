#include "runtime/geo.h"
#include <bit>
#include <cassert>
#include <cstdio>
int main() {
    auto words = std::make_unique<std::array<uint32_t,0x8000>>();
    auto &w = *words;
    w[0]=0x80000000u|32u*4u; // jump to word 32 with arcade address rules
    w[32]=0x0bu<<23;
    for (unsigned i=0;i<12;++i) w[33+i]=std::bit_cast<uint32_t>(i==0||i==4||i==8 ? 1.f : 0.f);
    w[45]=0x0cu<<23; w[46]=std::bit_cast<uint32_t>(2.f);
    w[49]=0x11u<<23; w[52]=0x800000u; w[53]=1;
    w[54]=0x01u<<23; w[57]=0x800000u; w[58]=1;
    w[59]=0x0fu<<23;
    auto owner=std::make_unique<rt::Geo>(std::vector<uint8_t>(64),std::vector<uint8_t>(64),w.data());
    owner->capture_motion(true);
    owner->parse(0);
    auto snap=owner->take_motion();
    assert(snap && snap->objects.size()==2);
    assert(snap->objects[0].slot==50 && snap->objects[1].slot==55);
    assert(snap->objects[0].matrix[0]==1 && snap->objects[0].matrix[9]==2);
    w[0]=0x0fu<<23;
    auto overrides=snap->objects;
    overrides[0].matrix[9]=3;
    owner->replay_motion(*snap,overrides);
    assert(w[0]==(0x0fu<<23) && snap->objects[0].matrix[9]==2);
    owner->capture_motion(false);
    owner->parse(0);
    assert(!owner->take_motion());
    // A coplanar overlay must not change depth order or disappear just
    // because the blended decode culled/reordered an adjacent primitive.
    rt::GeoPoly road{}, shadow{}, edge{}, missing{}, sky{};
    for (auto *poly : {&road, &shadow, &edge, &missing, &sky}) {
        poly->num_vertices=3;
        for (int j=0;j<3;++j) { poly->v[j]={}; poly->v[j].p[0]=1; }
    }
    road.z=300; shadow.z=299; shadow.texheader[0]=0x8000;
    edge.z=200; missing.z=180; sky.z=900;
    auto road_blend=road, shadow_blend=shadow, edge_blend=edge, extra=sky, sky_blend=sky;
    road_blend.z=280; shadow_blend.z=301; shadow_blend.luma=99;
    road_blend.v[0].x=1; shadow_blend.v[0].x=2; edge_blend.v[0].x=3; sky_blend.v[0].x=4;
    sky_blend.texheader[3]=1;
    using Key=rt::Geo::MotionPrimitive;
    const std::array<Key,5> native_keys{{{1,true},{2,true},{3,true},{4,true},{5,true}}};
    const std::array<Key,5> replay_keys{{{0,true},{1,true},{2,true},{3,false},{5,true}}};
    auto fixed=rt::Geo::motion_geometry({road,shadow,edge,missing,sky},native_keys,
                                       {extra,road_blend,shadow_blend,edge_blend,sky_blend},replay_keys);
    assert(fixed.size()==5 && fixed[0].z==300 && fixed[1].z==299 && fixed[1].luma==0);
    assert(fixed[0].v[0].x==1 && fixed[1].v[0].x==2);
    assert(fixed[2].v[0].x==0 && fixed[3].z==180 && fixed[4].v[0].x==0);
    assert(fixed[1].texheader[0]==0x8000);
    road_blend.center[0]=5;
    shadow_blend.v[0].p[0]=0;
    fixed=rt::Geo::motion_geometry({road,shadow,edge,missing,sky},native_keys,
                                   {extra,road_blend,shadow_blend,edge_blend,sky_blend},replay_keys);
    assert(fixed[0].v[0].x==0 && fixed[1].v[0].x==0);
    std::puts("Actual arcade Geo: jump, object aliases, matrix/translation, isolated replay and OFF passed");
}
