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
    UPROPERTY() bool bLearnedForTesting=false;
};

USTRUCT()
struct FSiegeAbilityArea {
    GENERATED_BODY()
    UPROPERTY() ESiegeAbility Ability=ESiegeAbility::None;
    UPROPERTY() FVector2D Center=FVector2D::ZeroVector;
    UPROPERTY() float StartedAt=0.f;
    UPROPERTY() int32 ImpactsDone=0;
    UPROPERTY() bool FlightSequence=false;
    UPROPERTY() int32 CuesPlayed=0;
    UPROPERTY() int32 SunGroundContacts=0;
    UPROPERTY() int32 SunBeamBursts=0;
    UPROPERTY() bool bExpandedSun=false;
};

namespace SiegeStrike {
    inline constexpr float ShellFlight=2.85f;
    inline constexpr float ShellSalvoInterval=.32f;
    inline constexpr float BombFlight=.98f;
    inline constexpr float BomberExitAge=6.25f;
    inline constexpr int32 BomberSmokeSection=5;
    inline constexpr int32 BomberFlameSection=6;
    inline constexpr int32 SunShaftTextureSection=7;
    inline constexpr float SunCharge=210.f/30.f;
    inline constexpr float SunImpact=SunCharge+8.f/30.f;
    inline constexpr float SunOriginalRadius=780.f;
    inline constexpr float SunRadius=1.30f*SunOriginalRadius;
    inline constexpr int32 SunInnerRayCount=50;
    inline constexpr int32 SunGroundRayCount=85;
    inline constexpr int32 SunAirRayCount=46;
    inline constexpr float SunAirSalvoDuration=3.2f;
    inline constexpr float SunRayInterval=3.20f/(SunInnerRayCount-1);
    inline constexpr float SunFirstRayDelay=.16f;
    inline constexpr float SunOuterTravel=1.22f;
    inline constexpr float SunRayFadeStart=.27f;
    inline constexpr float SunRayTail=1.60f;
    inline constexpr float SunLegacyDarkenStart=3.37f;
    inline constexpr float SunLegacyDarkenEnd=4.25f;
    inline constexpr float SunDarkenStart=SunFirstRayDelay+(SunGroundRayCount-1)*SunRayInterval+SunOuterTravel+.60f;
    inline constexpr float SunDarkenEnd=SunDarkenStart+.88f;
    inline constexpr float SunOrbitalSplashRadius=170.f;
    inline constexpr float SunGroundSplashRadius=205.f;
    inline constexpr float SunHold=180.f/30.f;
    inline constexpr float SunFade=45.f/30.f;
    inline constexpr float SunCoreHeight=180.f;
    inline constexpr float SunCraterRadius=360.f;
    inline constexpr float SunBeamSkyHeight=3200.f;
    inline constexpr int32 SunBeamCount=6;
    inline constexpr float SunBeamBurstInterval=.42f;
    inline constexpr int32 SunBeamBurstCount=15;
    inline constexpr float SupportSmokeLifetime=5.5f;

    bool HasSequence(ESiegeAbility Ability);
    float ImpactTime(const FSiegeAbilityArea& Area,int32 Index);
    float Duration(const FSiegeAbilityArea& Area);
    float AreaRadius(const FSiegeAbilityArea& Area);
    FVector2D Target(ESiegeAbility Ability,FVector2D Center,int32 Index);
    float ImpactRadius(ESiegeAbility Ability,int32 Index);
    int32 BombPlane(int32 Index);
    FTransform BomberTransform(FVector Ground,int32 Plane,float Age);
    float SunCoreRadius(float Charge);
    FVector2D SunBeamContact(FVector2D Center,float Charge,int32 Beam,float& Strength);
    inline float SunBeamImpactTime(int32 Burst) { return .38f+Burst*SunBeamBurstInterval; }
    float SunRayLaunch(int32 Ray);
    float SunRayHit(int32 Ray);
    FVector2D SunRayTarget(FVector2D Center,int32 Ray);
    FVector SunAirDirection(int32 Ray);
    inline int32 SunRayCount(const FSiegeAbilityArea& Area) { return Area.bExpandedSun?SunGroundRayCount:SunInnerRayCount; }
}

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
