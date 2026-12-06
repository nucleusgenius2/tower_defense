#pragma once

#include "CoreMinimal.h"
#include "SiegeAbilities.generated.h"

UENUM()
enum class ESiegeAbility : uint8 {
    Bounty, AreaRepair, Shield, SupplyDrop, TimeStop,
    Artillery, Bombardment, NuclearStrike, BlackSun,
    Count, None=255
};

inline constexpr int32 SiegeAbilityCount=int32(ESiegeAbility::Count);

struct FSiegeAbilitySpec {
    const TCHAR* Name;
    const TCHAR* ShortName;
    const TCHAR* Description;
    ESiegeAbility Previous;
    int32 Cost;
    float Cooldown,Radius,Duration,Power;
    int32 Impacts=0;
    float ImpactInterval=0.f;
};

const FSiegeAbilitySpec& SiegeAbilitySpec(ESiegeAbility Ability);

USTRUCT()
struct FSiegeLearnedAbility {
    GENERATED_BODY()
    UPROPERTY() ESiegeAbility Ability=ESiegeAbility::None;
    UPROPERTY() float ReadyAt=0.f;
};

USTRUCT()
struct FSiegeAbilityArea {
    GENERATED_BODY()
    UPROPERTY() ESiegeAbility Ability=ESiegeAbility::None;
    UPROPERTY() FVector2D Center=FVector2D::ZeroVector;
    UPROPERTY() float StartedAt=0.f;
    UPROPERTY() int32 ImpactsDone=0;
};

USTRUCT()
struct FSiegeAbilityProgress {
    GENERATED_BODY()
    UPROPERTY() TArray<FSiegeLearnedAbility> Learned;
    UPROPERTY() TArray<FSiegeAbilityArea> Areas;
    UPROPERTY() float TimeStopUntil=0.f;

    const FSiegeLearnedAbility* Find(ESiegeAbility Ability) const;
    int32 AvailableXP(int32 Kills) const;
    bool IsValid(float GameTime,int32 Kills) const;
};
