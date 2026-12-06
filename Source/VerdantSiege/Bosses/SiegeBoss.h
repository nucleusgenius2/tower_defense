#pragma once

#include "CoreMinimal.h"

class FSiegeBoss {
public:
    struct FDamageSite {
        int32 Piece;
        FVector Offset;
        FVector Normal;
        uint64 DetachedParts=0;
    };

    static constexpr int32 DamageStageCount=7;

    static int32 DamageStage(float Health,float MaxHealth) {
        if(MaxHealth<=0.f)return 0;
        const float TenthLost=10.f*(1.f-FMath::Clamp(Health/MaxHealth,0.f,1.f));
        return FMath::Clamp(FMath::FloorToInt(TenthLost+.0001f)-2,0,DamageStageCount);
    }
};
