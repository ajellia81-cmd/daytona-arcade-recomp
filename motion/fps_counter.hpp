#pragma once

namespace app {
struct FpsCounter {
    struct Rates { double presented=0, fresh=0, blended=0; };
    Rates rates{};
    double start=0, last=0;
    unsigned count=0, fresh=0, blended=0;

    void record(double time, bool new_picture, bool interpolated) {
        if (!(time>0) || time<=last) return;
        if (start==0 || time-last>.5) {
            *this={};
            start=last=time;
            return;
        }
        last=time;
        ++count;
        fresh+=new_picture;
        blended+=new_picture && interpolated;
        if (const double elapsed=time-start; elapsed>=.5) {
            rates={count/elapsed,fresh/elapsed,blended/elapsed};
            start=time;
            count=fresh=blended=0;
        }
    }
};
}
