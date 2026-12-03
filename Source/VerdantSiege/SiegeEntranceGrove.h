#pragma once
#include "CoreMinimal.h"

namespace SiegeEntranceGrove {
// The open green terrace just left of the first near-side build platform.
// A soft footprint joins the existing meadow without a rectangular boundary.
inline float Weight(FVector2f At) {
    const FVector2f P=(At-FVector2f(-220,1510))/FVector2f(640,850);
    return 1-FMath::SmoothStep(.28f,1.f,P.SizeSquared());
}
}
