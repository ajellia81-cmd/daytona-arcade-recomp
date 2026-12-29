#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#include "ios_pacing.h"
#include "app/pacing.h"
#include "app/fps_counter.hpp"
#include <imgui.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

// A retained presentation handler owns its probe until Metal calls it.
// No callback dereferences a destroyed SDL window or window properties.
namespace {
struct MotionRow {
    long long generation, picture, source, metadata;
    double time, fraction;
};
struct MotionRows {
    std::array<MotionRow, 512> rows{};
    size_t size = 0;
    bool push(MotionRow row) {
        if (size == rows.size()) return false;
        rows[size++] = row;
        return true;
    }
};
}
@interface DaytonaPacingProbe : NSObject {
@public
    MotionRows motionRows;
    app::FpsCounter fps;
    unsigned long long motionDropped;
    bool captureMotion;
}
@property(nonatomic) uint64_t generation;
@property(nonatomic) uint64_t samples;
@property(nonatomic) double previous;
@property(nonatomic) double sum;
@property(nonatomic) double minimum;
@property(nonatomic) double maximum;
@property(nonatomic) double callbackInterval;
- (void)recordTime:(double)time generation:(long long)generation;
- (void)displayTick:(CADisplayLink *)link;
@end
@implementation DaytonaPacingProbe
- (void)recordTime:(double)time generation:(long long)generation {
    @synchronized(self) {
        if ((uint64_t)generation != self.generation || time <= 0) return;
        const double dt = time - self.previous;
        if (self.previous > 0 && dt > 0 && dt < 0.25) {
            self.samples++;
            self.sum += dt;
            self.minimum = std::min(self.minimum, dt);
            self.maximum = std::max(self.maximum, dt);
        }
        self.previous = time;
    }
}
- (void)displayTick:(CADisplayLink *)link {
    @synchronized(self) {
        self.callbackInterval = link.targetTimestamp - link.timestamp;
    }
}
@end

namespace {
DaytonaPacingProbe *probe;
CADisplayLink *displayLink;
SDL_Window *activeWindow;
int activeMode = -1;
bool activePlaying = false, nativeFallback = false;
uint64_t nextTick = 0, changedAt = 0, lastLog = 0;
FILE *logFile;
FILE *motionFile;
void flushMotion(bool closing = false) {
    if (!motionFile) return;
    MotionRows batch;
    unsigned long long dropped;
    @synchronized(probe) {
        if (closing) probe->captureMotion = false;
        batch.size = probe->motionRows.size;
        std::copy_n(probe->motionRows.rows.begin(), batch.size, batch.rows.begin());
        probe->motionRows.size = 0;
        dropped = probe->motionDropped;
    }
    for (size_t i = 0; i < batch.size; ++i) {
        const auto &r = batch.rows[i];
        const auto m = static_cast<unsigned long long>(r.metadata);
        static constexpr const char *reasons[] = {"off", "scene_filter", "no_capture", "warmup", "tick_gap",
            "raster_change", "too_few_matches", "camera_consensus", "camera_jump", "rotation_cut", "ready", "phase"};
        static constexpr const char *sceneReasons[] = {"none", "no_polygons", "multiple_windows", "low_coverage", "single_3d_scene"};
        const auto scene = unsigned((m >> 60) & 7);
        const auto state = unsigned((m >> 36) & 15);
        std::fprintf(motionFile, "%lld,%lld,%lld,%.9f,%u,%u,%u,%.8f,%u,%u,%u,%llu,%s,%u,%u,%s,%u,%u,%u,%u\n",
            r.generation, r.picture, r.source, r.time, unsigned((m >> 32) & 1),
            unsigned((m >> 33) & 1), unsigned((m >> 34) & 1), r.fraction,
            unsigned((m >> 35) & 1), unsigned((m >> 16) & 0xffff), unsigned(m & 0xffff), dropped,
            state < sizeof(reasons)/sizeof(*reasons) ? reasons[state] : "unknown",
            unsigned((m >> 40) & 255), unsigned((m >> 48) & 255),
            scene < sizeof(sceneReasons)/sizeof(*sceneReasons) ? sceneReasons[scene] : "unknown",
            unsigned((m >> 56) & 1), unsigned((m >> 57) & 1),
            unsigned((m >> 58) & 1), unsigned((m >> 59) & 1));
    }
    std::fflush(motionFile);
}
double requested = 0;
void resetProbe() {
    @synchronized(probe) {
        probe.generation++;
        probe->fps={};
        probe.samples = 0;
        probe.previous = probe.sum = probe.maximum = 0;
        probe.minimum = 1;
    }
    SDL_SetNumberProperty(SDL_GetWindowProperties(activeWindow), "daytona.pacing.generation", probe.generation);
}
}

namespace app {
void ios_pacing_update(SDL_Window *window, int mode, bool playing) {
    if (!probe) {
        activeWindow = window;
        probe = [DaytonaPacingProbe new];
        displayLink = [CADisplayLink displayLinkWithTarget:probe selector:@selector(displayTick:)];
        [displayLink addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
        SDL_SetPointerProperty(SDL_GetWindowProperties(window), "daytona.pacing.probe", (__bridge void *)probe);
        const char *documents = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS);
        if (documents) {
            std::string path = std::string(documents) + "daytona-pacing.csv";
            logFile = std::fopen(path.c_str(), "a");
            std::string motionPath = std::string(documents) + "daytona-motion.csv";
            motionFile = std::fopen(motionPath.c_str(), "w");
            if (motionFile) {
                std::fputs("generation,picture_id,source_tick,presented_s,option_on,eligible,fresh_picture,blend_fraction,hardware_renderer,output_width,output_height,buffer_dropped_total,blend_state,captured_objects,matched_objects,scene_check,seam_pinned,seam_conflict,native_geometry_fallback,checker_moved\n", motionFile);
                std::fflush(motionFile);
                @synchronized(probe) { probe->captureMotion = true; }
            }
            if (logFile) std::fprintf(logFile, "session,mode,playing,requested_hz,displaylink_hz,presentation_samples,presentation_mean_ms,min_ms,max_ms,metal_request_fallback,hardware_vrr_verified\n");
        }
    }
    const uint64_t now = SDL_GetTicksNS();
    if (mode != activeMode || playing != activePlaying) {
        activeMode = mode;
        activePlaying = playing;
        nativeFallback = false;
        nextTick = 0;
        changedAt = now;
        resetProbe();
        UIWindow *native = (__bridge UIWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, nullptr);
        const float maximum = float(native.screen.maximumFramesPerSecond ?: 60);
        requested = mode == 2 && playing ? std::min(double(maximum), kArcadeFrameHz) : maximum;
        // These are preferences, never claims about the panel's real refresh.
        displayLink.preferredFrameRateRange = CAFrameRateRangeMake(float(requested), float(requested), float(requested));
    }
    double mean, minimum, maximum, callback;
    uint64_t samples;
    @synchronized(probe) {
        samples = probe.samples;
        mean = samples ? probe.sum / samples : 0;
        minimum = probe.minimum;
        maximum = probe.maximum;
        callback = probe.callbackInterval;
    }
    // A fixed-refresh panel may quantize a 17.38 ms minimum to 25 or 33 ms.
    // Do not leave the player at that lower rate: remove the Metal hold and
    // retain wall-clock arcade timing, with honest fallback status.
    if (mode == 2 && playing && !nativeFallback && now - changedAt > 3000000000ULL &&
        samples >= 30 && mean > 1.04 / kArcadeFrameHz) {
        nativeFallback = true;
        resetProbe();
        nextTick = 0;
    }
    const double duration = mode == 2 && playing && !nativeFallback ? 1.0 / kArcadeFrameHz : 0;
    SDL_SetFloatProperty(SDL_GetWindowProperties(window), "daytona.pacing.minimum_duration", float(duration));
    if (now - lastLog >= 1000000000ULL) {
        lastLog = now;
        flushMotion();
        if (logFile) {
            std::fprintf(logFile, "%llu,%d,%d,%.5f,%.3f,%llu,%.4f,%.4f,%.4f,%d,0\n",
                (unsigned long long)(now / 1000000), mode, playing, requested, callback > 0 ? 1 / callback : 0,
                (unsigned long long)samples, mean * 1000, samples ? minimum * 1000 : 0, maximum * 1000, nativeFallback);
            std::fflush(logFile);
        }
    }
}
void ios_pacing_wait() {
    if (activeMode != 2 || !activePlaying || nativeFallback) { nextTick = 0; return; }
    const uint64_t now = SDL_GetTicksNS();
    const uint64_t step = uint64_t(std::llround(1e9 / kArcadeFrameHz));
    if (!nextTick || now > nextTick + step) nextTick = now;
    if (nextTick > now) SDL_DelayPrecise(nextTick - now);
    nextTick += step;
}
std::string ios_pacing_status() {
    if (!probe) return "iOS pacing: waiting for samples";
    double mean, callback;
    uint64_t samples;
    @synchronized(probe) {
        samples = probe.samples;
        mean = samples ? probe.sum / samples : 0;
        callback = probe.callbackInterval;
    }
    char text[512];
    std::snprintf(text, sizeof text,
        "%s; requested %.2f Hz, display-link %.2f Hz; Metal presentations %.2f/s (%llu samples). %s Hardware VRR not verified. Diagnostics: Files > Daytona USA > daytona-pacing.csv",
        activeMode == 1 ? "60 fps sync (+4.3% game speed)" : activeMode == 2 ? "57.52 fps native pacing request" : "57.52 fps arcade clock",
        requested, callback > 0 ? 1 / callback : 0, mean > 0 ? 1 / mean : 0, (unsigned long long)samples,
        nativeFallback ? "Minimum-duration request fell below target; using arcade clock fallback." : "iOS chooses actual refresh.");
    return text;
}
void ios_draw_fps_counter() {
    if (!probe) return;
    FpsCounter::Rates rates;
    @synchronized(probe) {
        if (CACurrentMediaTime()-probe->fps.last <= .5) rates=probe->fps.rates;
    }
    char values[128];
    if (rates.presented>0)
        std::snprintf(values,sizeof values,"Output %.1f FPS  |  New %.1f  |  Blended %.1f",
                      rates.presented,rates.fresh,rates.blended);
    else std::snprintf(values,sizeof values,"FPS: waiting for presentation samples");

    // Place above gameplay controls, within the landscape safe area.
    UIEdgeInsets inset=UIEdgeInsetsZero;
    if (activeWindow) {
        UIWindow *native=(__bridge UIWindow *)SDL_GetPointerProperty(
            SDL_GetWindowProperties(activeWindow),SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER,nullptr);
        if (native) inset=native.safeAreaInsets;
    }
    const auto *vp=ImGui::GetMainViewport();
    const auto size=ImGui::CalcTextSize(values);
    const ImVec2 p(vp->Pos.x+float(inset.left)+10, vp->Pos.y+float(inset.top)+8);
    auto *draw=ImGui::GetForegroundDrawList();
    draw->AddRectFilled(p,ImVec2(p.x+size.x+16,p.y+size.y+10),IM_COL32(0,0,0,198),5);
    draw->AddText(ImVec2(p.x+8,p.y+5),IM_COL32(255,255,255,255),values);
}
void ios_pacing_close() {
    [displayLink invalidate];
    displayLink = nil;
    if (activeWindow) SDL_ClearProperty(SDL_GetWindowProperties(activeWindow), "daytona.pacing.probe");
    flushMotion(true);
    if (motionFile) std::fclose(motionFile);
    motionFile = nullptr;
    probe = nil; // in-flight Metal blocks retain the old object safely
    if (logFile) std::fclose(logFile);
    logFile = nullptr;
    activeWindow = nullptr;
}
}
