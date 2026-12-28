#include "runtime/geo.h"
#include <bit>
#include <algorithm>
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
        const float origin=float(poly==&road ? 0 : poly==&shadow ? 10 :
                                 poly==&edge ? 20 : poly==&missing ? 30 : 40);
        for (int j=0;j<3;++j) { poly->v[j]={}; poly->v[j].p[0]=1; poly->v[j].x=origin+float(j==1 ? 4 : 0); poly->v[j].y=float(j==2 ? 4 : 0); }
    }
    road.z=300; shadow.z=299; shadow.texheader[0]=0x8000;
    edge.z=200; missing.z=180; sky.z=900;
    auto road_blend=road, shadow_blend=shadow, edge_blend=edge, extra=sky, sky_blend=sky;
    road_blend.z=280; shadow_blend.z=301; shadow_blend.luma=99;
    road_blend.v[0].x=1; shadow_blend.v[0].x=12; edge_blend.v[0].x=23; sky_blend.v[0].x=44;
    sky_blend.texheader[3]=1;
    using Key=rt::Geo::MotionPrimitive;
    const std::array<Key,5> native_keys{{{1,true},{2,true},{3,true},{4,true},{5,true}}};
    const std::array<Key,5> replay_keys{{{0,true},{1,true},{2,true},{3,false},{5,true}}};
    auto fixed=rt::Geo::motion_geometry({road,shadow,edge,missing,sky},native_keys,
                                       {extra,road_blend,shadow_blend,edge_blend,sky_blend},replay_keys);
    assert(fixed.size()==5 && fixed[0].z==300 && fixed[1].z==299 && fixed[1].luma==0);
    assert(fixed[0].v[0].x==1 && fixed[1].v[0].x==12);
    assert(fixed[2].v[0].x==20 && fixed[3].z==180 && fixed[4].v[0].x==40);
    assert(fixed[1].texheader[0]==0x8000);
    road_blend.center[0]=5;
    shadow_blend.v[0].p[0]=0;
    fixed=rt::Geo::motion_geometry({road,shadow,edge,missing,sky},native_keys,
                                   {extra,road_blend,shadow_blend,edge_blend,sky_blend},replay_keys);
    assert(fixed[0].v[0].x==0 && fixed[1].v[0].x==10);
    // Part of a road strip gets clipped. Its original endpoint doesn't
    // occur in the output of the clipper, but still anchors its neighbor.
    auto triangle=[](float x0,float y0,float x1,float y1,float x2,float y2) {
        rt::GeoPoly p{};
        p.num_vertices=3;
        p.v[0]={x0,y0,{1,0,0}}; p.v[1]={x1,y1,{1,0,0}}; p.v[2]={x2,y2,{1,0,0}};
        return p;
    };
    auto left=triangle(0,0,4,0,0,4);
    auto right=triangle(4,0,4,4,0,4);
    auto shifted=[](rt::GeoPoly p,float dx) {
        for (int k=0;k<3;++k) p.v[k].x+=dx;
        return p;
    };
    unsigned audit=0;
    auto right_clipped=right;
    right_clipped.v[2].x=2;
    const std::array<Key,2> pair{{{1,true},{2,true}}};
    auto clipped=pair;
    clipped[1].unclipped=false;
    clipped[1].clipped_corners=3;
    std::copy_n(right.v,3,clipped[1].corners.begin());
    fixed=rt::Geo::motion_geometry({left,right_clipped},clipped,
                                   {shifted(left,1),shifted(right,1)},pair,&audit);
    assert(fixed[0].v[0].x==1 && fixed[0].v[1].x==4 && fixed[0].v[2].x==0);
    assert(fixed[1].v[2].x==2);
    assert(audit==rt::Geo::SeamPinned);
    // Different interpolated positions at a shared native corner also pin it.
    fixed=rt::Geo::motion_geometry({left,right},pair,
                                   {shifted(left,1),shifted(right,2)},pair,&audit);
    assert(audit==(rt::Geo::SeamPinned|rt::Geo::SeamConflict));
    assert(fixed[0].v[1].x==4 && fixed[1].v[0].x==4);
    assert(fixed[0].v[2].x==0 && fixed[1].v[2].x==0);
    assert(fixed[0].v[0].x==1 && fixed[1].v[1].x==6);
    fixed=rt::Geo::motion_geometry({left,right},pair,
                                   {shifted(left,1),shifted(right,1)},pair,&audit);
    assert(audit==0);
    assert(fixed[0].v[1].x==5 && fixed[1].v[0].x==5);
    // Geometry that would fold after pinning falls back together.
    fixed=rt::Geo::motion_geometry({left,right_clipped},clipped,
                                   {shifted(left,5),shifted(right,5)},pair,&audit);
    assert(audit==(rt::Geo::SeamPinned|rt::Geo::GeometryFallback));
    assert(fixed[0].v[0].x==0 && fixed[1].v[2].x==2);
    right.texheader[0]=0x8000;
    fixed=rt::Geo::motion_geometry({left,right},pair,
                                   {shifted(left,1),shifted(right,1)},pair,&audit);
    assert(audit==rt::Geo::CheckerMoved);
    right.z=123;
    fixed=rt::Geo::motion_geometry({left,right},pair,
                                   {shifted(left,1),shifted(right,1)},pair,&audit,123);
    assert(audit==rt::Geo::SeamPinned && fixed[1].v[1].x==4 && fixed[0].v[1].x==4);
    std::puts("Actual arcade Geo: jump, object aliases, matrix/translation, isolated replay and OFF passed");
}
