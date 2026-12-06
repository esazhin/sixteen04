// fmodels.cpp - list sst-filters++ models and their LP configurations (to pick Sixteen04's FILTER MODEL list).
#include <cstdio>
#include <cstdint>
#include <cmath>
#include "sst/filters++.h"
namespace sfpp = sst::filtersplusplus;
int main()
{
    for (auto m : sfpp::Filter::availableModels())
    {
        std::printf("%s\n", sfpp::toString(m).c_str());
        for (auto& c : sfpp::Filter::availableModelConfigurations(m, true))
            if (c.pt == sfpp::Passband::LP || c.pt == sfpp::Passband::UNSUPPORTED)
                std::printf("    %s\n", c.toString().c_str());
    }
}
