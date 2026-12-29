#include "fps_counter.hpp"
#include <cassert>
#include <cmath>

int main() {
    app::FpsCounter counter;
    for (int i=0;i<=60;++i) {
        const double t=1+i/120.;
        counter.record(t,i%3!=0,i%3==1);
        counter.record(t,true,true); // same drawable timestamp
    }
    counter.record(1.49,true,true); // delayed callback
    assert(std::abs(counter.rates.presented-120)<.001);
    assert(std::abs(counter.rates.fresh-80)<.001);
    assert(std::abs(counter.rates.blended-40)<.001);
    counter.record(3,false,false);
    assert(counter.rates.presented==0);
    for (int i=1;i<=30;++i) counter.record(3+i/60.,true,false);
    assert(std::abs(counter.rates.presented-60)<.001 && counter.rates.fresh==60);
    assert(counter.rates.blended==0);
}
