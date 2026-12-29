"""Apply only after the Build 11 iOS source customizations."""
from pathlib import Path
import sys
root=Path(sys.argv[1])
here=Path(__file__).resolve().parent
def edit(file,old,new):
    p=root/file if file.startswith(('extern/','platform/')) else root/'src'/file
    s=p.read_text()
    assert s.count(old)==1,(file,old,s.count(old))
    p.write_text(s.replace(old,new))
for f in ('motion.hpp','arcade_motion.hpp','fps_counter.hpp'):
    (root/'src/app'/f).write_bytes((here/f).read_bytes())
edit('runtime/m2_board.h','    Video &video() { return *video_; }','    Video &video() { return *video_; }\n    Geo &motion_geo() { return *geo_; }')
edit('runtime/video.h','    const std::vector<GeoPoly> &gpu_polys() const;', '''    const std::vector<GeoPoly> &gpu_polys() const;
    void set_render_polys(const std::vector<GeoPoly> *p) { render_polys_=p; }
    const std::vector<GeoPoly> &render_polys() const { return render_polys_ ? *render_polys_ : gpu_polys(); }''')
edit('runtime/video.h','    const std::vector<GeoPoly> *gpu_polys_ = nullptr;',
     '    const std::vector<GeoPoly> *gpu_polys_ = nullptr;\n    const std::vector<GeoPoly> *render_polys_ = nullptr;')
renderer='app/gpu/gpu_renderer.cpp'
edit(renderer,'    const std::vector<rt::GeoPoly> &polys = video.gpu_polys();','''    const auto &native_polys = video.gpu_polys();
    const auto &candidate_polys = video.render_polys();
    const auto &polys = candidate_polys.size() == native_polys.size() ? candidate_polys : native_polys;''')
edit(renderer,'        const rt::GeoPoly &poly = polys[i];', '''        const rt::GeoPoly &native_poly = native_polys[i];''')
edit(renderer,'''        if (poly.window > windows || poly.num_vertices < 3) continue;
        const int renderer = (poly.texheader[0] >> 13) & 3;''','''        if (native_poly.window > windows || native_poly.num_vertices < 3) continue;
        const int renderer = (native_poly.texheader[0] >> 13) & 3;''')
edit(renderer,'''        if (hud_dx && poly.z == hud_z) {''','''        const bool hud_candidate = hud_dx && native_poly.z == hud_z;
        if (hud_candidate) {
            const auto &poly = native_poly;''')
edit(renderer,'        // clip rectangle (Raster::render_one)', '''        // Keep both classification and geometry on the native tick for HUD.
        const auto &poly = hud_candidate ? native_poly : polys[i];
        // clip rectangle (Raster::render_one)''')
edit(renderer,'    const bool all_tiles = video.instance() != tile_instance_ || tile_generation < tile_generation_;','''    const bool new_scene = video.instance() != tile_instance_;
    const bool all_tiles = new_scene || tile_generation < tile_generation_;
    if (new_scene) texram_generation_ = ~0ull;''')
edit(renderer,'        tex_changed = mem.tex_generation != texram_generation_;','''        tex_changed = new_scene || mem.tex_generation != texram_generation_;''')
edit('app/pacing.h','    int frames(uint64_t now_ns);','''    int frames(uint64_t now_ns);
    // Render-only phase of the last arcade-clock step. Never feeds simulation.
    double clock_fraction() const { return pending_ * pacing_.game_hz / 1e9; }''')
edit('app/main.cpp','#include "app/pacing.h"','''#include "app/pacing.h"
#ifdef SDL_PLATFORM_IOS
#include "app/arcade_motion.hpp"
#endif''')
edit('app/main.cpp','    while (running) {','''#ifdef SDL_PLATFORM_IOS
    app::ArcadeMotion motion;
    bool motion_background = false;
    unsigned motion_scene_info = 0;
#endif
    while (running) {''')
edit('app/main.cpp','            if (e.type == SDL_EVENT_QUIT) running = false;', '''#ifdef SDL_PLATFORM_IOS
            if (e.type == SDL_EVENT_WILL_ENTER_BACKGROUND) { motion_background=true; motion.clear(); }
            if (e.type == SDL_EVENT_DID_ENTER_FOREGROUND) { motion_background=false; motion.clear(); }
#endif
            if (e.type == SDL_EVENT_QUIT) running = false;''')
edit('app/main.cpp','        const uint64_t now = SDL_GetTicksNS();','''        const uint64_t now = SDL_GetTicksNS();
#ifdef SDL_PLATFORM_IOS
        const bool motion_on = game && !in_launcher && !motion_background &&
            cfg.pace_motion && cfg.renderer == "hardware" && gpu.ok() &&
            cfg.draw_mode == 0 && pacer.pacing().mode == app::Pacing::Mode::Clock &&
            pacer.pacing().game_hz == kArcadeHz && refresh > 65;
        if (!motion_on) { motion.clear(); motion_scene_info=0; }
        if (game) game->board().motion_geo().capture_motion(motion_on);
#endif''')
edit('app/main.cpp','                game->run_frame(inputs);','''                game->run_frame(inputs);
#ifdef SDL_PLATFORM_IOS
                if (motion_on) {
                    auto snapshot=game->board().motion_geo().take_motion();
                    const bool scene = game->board().video().motion_scene(motion_scene_info);
                    if (scene)
                        motion.push(game->frames(),std::move(snapshot));
                    else motion.clear(app::ArcadeMotion::FilteredScene);
                }
#endif''')
edit('app/main.cpp','        if (new_frame && hardware) {','''#ifdef SDL_PLATFORM_IOS
        std::optional<std::vector<rt::GeoPoly>> motion_polys;
        if (motion_on) {
            const auto &video=game->board().video();
            const int hud_z=video.gpu_hud_shift() ? video.raster().hud_z() : -1;
            motion_polys=motion.picture(game->board().motion_geo(),float(pacer.clock_fraction()),hud_z);
        }
        struct RestorePolys {
            rt::Video *video=nullptr;
            ~RestorePolys() { if(video) video->set_render_polys(nullptr); }
        } restore_polys;
        if (motion_polys) {
            restore_polys.video=&game->board().video();
            restore_polys.video->set_render_polys(&*motion_polys);
            new_frame=true;
        }
        const bool motion_fresh = new_frame;
#endif
        if (new_frame && hardware) {''')
# The launcher can reset/destroy the current board later in the same iteration.
edit('app/main.cpp','        if (new_frame) {','''#ifdef SDL_PLATFORM_IOS
        if (restore_polys.video) {
            restore_polys.video->set_render_polys(nullptr);
            restore_polys.video=nullptr;
        }
#endif
        if (new_frame) {''')
edit('runtime/video.h','    int gpu_windows() const', '''    bool motion_scene(unsigned &info) {
        // At 4:3 screen_update skips the widescreen coverage calculation.
        // Only do this extra work when the iOS interpolation path requests it.
        const bool has_polys=gpu_polys_ && !gpu_polys_->empty();
        const auto windows=static_cast<unsigned>(gpu_windows_);
        if (!has_polys || windows > 1) {
            info=has_polys ? 2u : 1u;
            return false;
        }
        const int coverage=margin_ ? coverage_ :
            raster_.coverage_estimate(*gpu_polys_, gpu_windows_, crtc_x_, crtc_y_);
        info=coverage < 15 ? 3u : 4u;
        return coverage >= 15;
    }\n    int gpu_windows() const''')
edit('app/config.h','    bool pace_vrr = false;', '''#ifdef SDL_PLATFORM_IOS
    bool pace_motion = false;
    bool show_fps = false;
#endif
    bool pace_vrr = false;''')
edit('app/config.cpp','        else if (k == "pace_vrr") pace_vrr = v == "1";','''#ifdef SDL_PLATFORM_IOS
        else if (k == "pace_motion") pace_motion = v == "1";
        else if (k == "show_fps") show_fps = v == "1";
#endif
        else if (k == "pace_vrr") pace_vrr = v == "1";''')
edit('app/config.cpp','    f << "pace_vrr=" << (pace_vrr ? 1 : 0) << "\\n";','''#ifdef SDL_PLATFORM_IOS
    f << "pace_motion=" << (pace_motion ? 1 : 0) << "\\n";
    f << "show_fps=" << (show_fps ? 1 : 0) << "\\n";
#endif
    f << "pace_vrr=" << (pace_vrr ? 1 : 0) << "\\n";''')
edit('app/launcher.cpp','            if (ImGui::Checkbox("VRR pacing (iOS native request, experimental)", &cfg_.pace_vrr)) {','''            if (ImGui::Checkbox("3D motion interpolation (experimental)", &cfg_.pace_motion)) {
                if (cfg_.pace_motion) cfg_.pace_vrr = cfg_.pace_sync_display = false;
                cfg_.save();
            }
            ImGui::TextWrapped("Interpolates the 3D scene at the display cadence when above 65 Hz. Game remains at arcade speed.");
            if (ImGui::Checkbox("Show FPS counter", &cfg_.show_fps)) cfg_.save();
            ImGui::TextWrapped("Output counts display presentations. New counts newly drawn game frames. Blended counts new frames using motion interpolation.");
            ImGui::TextWrapped("Frame diagnostics: play briefly with interpolation off and on, then export daytona-motion.csv from Files > On My iPhone > Daytona USA. The CSV measures actual Metal presentations, new pictures, and interpolation separately.");
            if (ImGui::Checkbox("VRR pacing (iOS native request, experimental)", &cfg_.pace_vrr)) {''')
edit('app/launcher.cpp','                if (cfg_.pace_vrr) cfg_.pace_sync_display = false;',
     '                if (cfg_.pace_vrr) cfg_.pace_sync_display = cfg_.pace_motion = false;')
edit('app/launcher.cpp','                if (cfg_.pace_sync_display) cfg_.pace_vrr = false;',
     '                if (cfg_.pace_sync_display) cfg_.pace_vrr = cfg_.pace_motion = false;')
edit('app/main.cpp','            ImGui::Render();', """#ifdef SDL_PLATFORM_IOS
            if (cfg.show_fps && game && !in_launcher && !motion_background) app::ios_draw_fps_counter();
#endif
            ImGui::Render();""")
edit('app/main.cpp','cfg.draw_mode == 0 && pacer.pacing()', 'cfg.draw_mode == 0 && !cfg.pace_vrr && !cfg.pace_sync_display && pacer.pacing()')
# Label the submission before SDL registers the presentation callback.
edit('app/main.cpp','        SDL_SubmitGPUCommandBuffer(cmd);','''#ifdef SDL_PLATFORM_IOS
        static uint64_t motion_picture_id = 0;
        const auto motion_props = SDL_GetWindowProperties(window);
        const bool motion_measure = game && !in_launcher && !motion_background && swap;
        SDL_SetNumberProperty(motion_props, "daytona.motion.picture", motion_measure ? ++motion_picture_id : 0);
        SDL_SetNumberProperty(motion_props, "daytona.motion.source", motion_measure ? game->frames() : 0);
        SDL_SetFloatProperty(motion_props, "daytona.motion.fraction",
                             motion_measure && motion_fresh && hardware && motion_polys ? float(pacer.clock_fraction()) : -1.f);
        // Immutable submission metadata: width/height use 16 bits each; flags above.
        const long long metadata = (static_cast<long long>(sw & 0xffff) << 16) | (sh & 0xffff)
            | (static_cast<long long>(cfg.pace_motion) << 32)
            | (static_cast<long long>(motion_on) << 33)
            | (static_cast<long long>(motion_fresh) << 34)
            | (static_cast<long long>(hardware) << 35)
            | (static_cast<long long>(motion.diagnostic()) << 36)
            | (static_cast<long long>(motion_scene_info) << 60);
        SDL_SetNumberProperty(motion_props, "daytona.motion.metadata", metadata);
#endif
        SDL_SubmitGPUCommandBuffer(cmd);''')
metal='extern/sdl3/src/gpu/metal/SDL_gpu_metal.m'
# Keep the existing pacing handler; extend its arguments using per-command
# values copied into the block rather than reading properties on completion.
edit(metal,'- (void)recordTime:(double)time generation:(long long)generation;',
     '- (void)recordTime:(double)time generation:(long long)generation picture:(long long)picture source:(long long)source fraction:(double)fraction metadata:(long long)metadata;')
edit(metal,'            if (probe) {\n                [windowData->drawable addPresentedHandler:', '''            const long long picture = SDL_GetNumberProperty(props, "daytona.motion.picture", 0);
            const long long source = SDL_GetNumberProperty(props, "daytona.motion.source", 0);
            const double fraction = SDL_GetFloatProperty(props, "daytona.motion.fraction", -1.f);
            const long long metadata = SDL_GetNumberProperty(props, "daytona.motion.metadata", 0);
            if (probe) {
                [windowData->drawable addPresentedHandler:''')
edit(metal,'[probe recordTime:drawable.presentedTime generation:generation];',
     '[probe recordTime:drawable.presentedTime generation:generation picture:picture source:source fraction:fraction metadata:metadata];')
edit('platform/mobile/ios/ios_pacing.mm','- (void)recordTime:(double)time generation:(long long)generation;',
     '- (void)recordTime:(double)time generation:(long long)generation picture:(long long)picture source:(long long)source fraction:(double)fraction metadata:(long long)metadata;')
edit('platform/mobile/ios/ios_pacing.mm','- (void)recordTime:(double)time generation:(long long)generation {',
     '- (void)recordTime:(double)time generation:(long long)generation picture:(long long)picture source:(long long)source fraction:(double)fraction metadata:(long long)metadata {')
edit('platform/mobile/ios/ios_pacing.mm','        self.previous = time;', '''        self.previous = time;
        if (picture > 0)
            fps.record(time, (metadata & (1LL << 34)) != 0, fraction >= 0);
        if (picture > 0 && captureMotion && !motionRows.push({generation, picture, source, metadata, time, fraction}))
            ++motionDropped;''')
