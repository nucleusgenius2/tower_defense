#pragma once

#include "Bosses/SiegeBoss.h"

class FKronexBoss final : public FSiegeBoss {
public:
    static constexpr int32 TurretPiece=3,GunPiece=4;
    static constexpr int32 HunterHealthMultiplier=20;
    static constexpr int32 TowerLimit=5;
    static constexpr float TowerDamagePerSecond=120.f;
    static constexpr float WalkBetweenScans=280.f;
    static constexpr float ScanSeconds=1.25f;
    static constexpr float TargetScanSeconds=.65f;
    static constexpr float MarchAcceleration=310.f;
    static constexpr float TurretYawSpeed=100.f,GunPitchSpeed=66.f;
    static constexpr uint64 LeftRearLeg=0x1e0ull;
    static constexpr uint64 RearDeckPlate=1ull<<29;
    static constexpr uint64 RightFrontLeg=0x1e00000ull;
    // The order matches the mesh groups in KronexWreck.bin.
    static constexpr uint64 WreckPartMasks[]={0,LeftRearLeg,RearDeckPlate,RightFrontLeg};

    static const FDamageSite DamageSites[DamageStageCount];
    static uint64 DetachedParts(int32 Stage);
};
