// fxparams.cpp - print the Surge effects' parameters (names, ranges, defaults) for mapping Sixteen04's FX onto them.
#include <cstdio>
#include <memory>
#include <cstdint>
#include <cmath>
#include "sst/effects/ConcreteConfig.h"
#include "sst/effects/Reverb2.h"
#include "sst/effects/Delay.h"
namespace sfx = sst::effects;
template <typename FX> void dump(const char* nm)
{
    auto gs = sfx::core::ConcreteConfig::GlobalStorage(48000); auto es = sfx::core::ConcreteConfig::EffectStorage();
    auto fx = std::make_unique<FX>(&gs, &es, nullptr);
    std::printf("== %s (%d params)\n", nm, FX::numParams);
    for (int i = 0; i < FX::numParams; ++i) { auto p = fx->paramAt(i); std::printf("  %2d %-22s min %8.3f max %8.3f def %8.3f  %s\n", i, p.name.c_str(), p.minVal, p.maxVal, p.defaultVal, p.unit.c_str()); }
}
int main() { dump<sfx::reverb2::Reverb2<sfx::core::ConcreteConfig>>("Reverb2"); dump<sfx::delay::Delay<sfx::core::ConcreteConfig>>("Delay"); }
