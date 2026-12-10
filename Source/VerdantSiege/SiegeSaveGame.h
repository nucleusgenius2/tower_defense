#pragma once
#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "SiegeWorld.h"
#include "SiegeSaveGame.generated.h"

USTRUCT()
struct FSiegeSavedOrc {
    GENERATED_BODY()
    UPROPERTY() FVector2D Position=FVector2D::ZeroVector;
    UPROPERTY() FVector2D Velocity=FVector2D::ZeroVector;
    UPROPERTY() float Health=0;
    UPROPERTY() float Phase=0;
    UPROPERTY() float Slow=0;
    UPROPERTY() float BurnUntil=0.f;
    UPROPERTY() double KronexTravelDistance=0.;
    UPROPERTY() double KronexResumeDistance=0.;
    UPROPERTY() int32 KronexTargetTowerId=0;
    UPROPERTY() int32 KronexTowersBurned=0;
    UPROPERTY() float KronexWalkBlend=1.f;
    UPROPERTY() float KronexScanElapsed=0.f;
    UPROPERTY() float KronexAimYaw=0.f;
    UPROPERTY() float KronexAimPitch=0.f;
    UPROPERTY() bool KronexFiring=false;
    UPROPERTY() float BossMaxHealth=0.f;
    UPROPERTY() bool Alive=false;
    UPROPERTY() int32 Kind=0;
    UPROPERTY() int32 Id=0;
    UPROPERTY() int32 TankLane=-1;
    UPROPERTY() bool HasProtectiveField=false;
    UPROPERTY() uint8 TeslaCharge=0;
    UPROPERTY() float NextStunTime=0.f;
};

USTRUCT()
struct FSiegeSavedPad {
    GENERATED_BODY()
    UPROPERTY() int32 Kind=-1;
    UPROPERTY() int32 Level=1;
    UPROPERTY() float Cooldown=0;
    UPROPERTY() float Aim=0;
    UPROPERTY() FRotator BarrelAim=FRotator::ZeroRotator;
    UPROPERTY() int32 NextMuzzle=0;
    UPROPERTY() int32 TowerId=0;
    UPROPERTY() int32 Experience=0;
    UPROPERTY() float Health=FSiegePad::MaxHealth;
    UPROPERTY() bool Repairing=false;
};

USTRUCT()
struct FSiegeSavedEffect {
    GENERATED_BODY()
    UPROPERTY() FVector A=FVector::ZeroVector;
    UPROPERTY() FVector B=FVector::ZeroVector;
    UPROPERTY() float Life=0;
    UPROPERTY() float MaxLife=0;
    UPROPERTY() int32 Kind=0;
    UPROPERTY() float Damage=0;
    UPROPERTY() int32 TargetId=0;
    UPROPERTY() float Radius=0;
    UPROPERTY() int32 SourceTowerId=0;
    UPROPERTY() bool VeteranBeam=false;
    UPROPERTY() bool RetargetInfantry=false;
    UPROPERTY() bool VeteranArtillery=false;
};

UCLASS()
class USiegeSaveGame : public USaveGame {
    GENERATED_BODY()
public:
    static constexpr int32 UnifiedLaserVersion=14;
    static constexpr int32 TutorialWavePlanVersion=15;
    static constexpr int32 KronexVersion=16;
    static constexpr int32 KronexWeaponVersion=17;
    static constexpr int32 KronexScanVersion=18;
    static constexpr int32 KronexTargetScanVersion=19;
    static constexpr int32 ArmorVersion=20;
    static constexpr int32 AbilityVersion=21;
    static constexpr int32 WaveBalanceVersion=22;
    static constexpr int32 PulseTowerVersion=24;
    static constexpr int32 PulseSingleShotVersion=25;
    static constexpr int32 MissionVersion=26;
    static constexpr int32 DesertWidthVersion=27;
    static constexpr int32 DesertRoadWidthVersion=28;
    static constexpr int32 AncientValleyMissionVersion=29;
    static constexpr int32 SnowMissionVersion=30;
    static constexpr int32 CurrentVersion=SnowMissionVersion;
    UPROPERTY() int32 Version=CurrentVersion;
    UPROPERTY() int32 Mission=1;
    UPROPERTY() int32 NextTowerId=1;
    UPROPERTY() int32 Gold=600;
    UPROPERTY() int32 Lives=100;
    UPROPERTY() int32 Wave=0;
    UPROPERTY() int32 Kills=0;
    UPROPERTY() FSiegeAbilityProgress AbilityProgress;
    UPROPERTY() int32 WaveRemaining=0;
    UPROPERTY() int32 LastCopterColumn=INDEX_NONE;
    UPROPERTY() float LastCopterRowX=0.f;
    UPROPERTY() int32 TotalSpawned=0;
    UPROPERTY() int32 Leaks=0;
    UPROPERTY() float GameTime=0;
    UPROPERTY() double WeatherCycleElapsed=0.0;
    UPROPERTY() double RainAmount=0.0;
    UPROPERTY() double SurfaceWetness=0.0;
    UPROPERTY() float Speed=1;
    UPROPERTY() float SpawnClock=0;
    UPROPERTY() float WaveEntryX=0;
    UPROPERTY() float Intermission=0;
    UPROPERTY() bool Paused=false;
    UPROPERTY() bool Finished=false;
    UPROPERTY() bool Stress=false;
    UPROPERTY() bool BonusTankWave=false;
    UPROPERTY() bool LegacyWaveSpawns=false;
    UPROPERTY() bool PreviousWavePlan=false;
    UPROPERTY() bool PreviousWaveBalance=false;
    UPROPERTY() bool InfantryOnlyWave=false;
    UPROPERTY() FVector CameraFocus=FVector::ZeroVector;
    UPROPERTY() FRotator CameraOrbit=FRotator::ZeroRotator;
    UPROPERTY() double CameraZoom=7000;
    UPROPERTY() TArray<FSiegeSavedPad> Pads;
    UPROPERTY() TArray<FSiegeSavedOrc> Orcs;
    UPROPERTY() TArray<FSiegeSavedEffect> Effects;
    UPROPERTY() TArray<FTransform> Corpses;
    UPROPERTY() TArray<float> CorpseExpirations;
    UPROPERTY() TArray<float> CorpseBurnExpirations;
    UPROPERTY() TArray<FSiegeTankWreck> TankWrecks;
    UPROPERTY() TArray<FSiegeKronexDebris> KronexDebris;
};
