#pragma once
#include "CoreMinimal.h"
#include "Containers/RingBuffer.h"
#include "Engine/TimerHandle.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "RenderCommandFence.h"
#include "Bosses/KronexBoss.h"
#include "SiegeAbilities.h"
#include "SiegeWorld.generated.h"

class UProceduralMeshComponent;
class UInstancedStaticMeshComponent;
class UStaticMesh;
class UStaticMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UMaterialParameterCollection;
class UHeterogeneousVolumeComponent;
class UCameraComponent;
class UTexture2D;
namespace SiegeHUDStyle { struct FEdgeDocks; }
class UFont;
class UPointLightComponent;
class USpotLightComponent;
class ULocalFogVolumeComponent;
class UParticleSystem;
class UParticleSystemComponent;
class UNiagaraComponent;
class UNiagaraSystem;
class USoundAttenuation;
class USoundConcurrency;
class USoundCue;
class USoundWave;
class UDirectionalLightComponent;
class USkyLightComponent;
class UExponentialHeightFogComponent;
class UAudioComponent;
class SWidget;
struct FConvexVolume;

enum class ESiegeDamageType : uint8 { Light, Medium, Powerful, Electric, Count };
enum class ESiegeArmorType : uint8 { Infantry, Heavy, Experimental, ProtectiveField, Count };

struct FSiegeTowerSpec {
    const TCHAR* Name;
    const TCHAR* Description;
    float Range,Reload,Damage,Splash;
    int32 Cost;
    FLinearColor Color;
    ESiegeDamageType DamageType;
    float ScatterRadius=0.f;
};

struct FSiegeOrc {
    static constexpr int32 KronexKind=4; // Kind 3 is reserved for older serialized tanks.
    static constexpr int32 TeslaHitsToStun=12;
    static constexpr float StunDuration=5.f,StunInterval=10.f;
    FVector2f Position=FVector2f::ZeroVector,Velocity=FVector2f::ZeroVector;
    FVector2f InfantryHeading=FVector2f::ZeroVector;
    int32 InfantrySpriteRow=INDEX_NONE;
    float BurnUntil=0.f;
    float Health=60, Phase=0, Slow=0;
    int32 Next=-1;
    bool Alive=true;
    int32 Kind=0,Id=0; // Infantry, Hunter, EDF gunship or Kronex.
    bool HasProtectiveField=false;
    uint8 TeslaCharge=0;
    float NextStunTime=0.f;
    ESiegeArmorType ArmorType() const {
        if(HasProtectiveField)return ESiegeArmorType::ProtectiveField;
        if(Kind==KronexKind)return ESiegeArmorType::Experimental;
        return Kind==0?ESiegeArmorType::Infantry:ESiegeArmorType::Heavy;
    }
    float StunTimeLeft(float Time) const {
        return FMath::Max(0.f,NextStunTime-Time-(StunInterval-StunDuration));
    }
    int32 TankLane=-1;
    TOptional<float> LastTrailX;
    double TravelDistance=0, LastRenderedTravelDistance=0;
    double KronexResumeDistance=0;
    int32 KronexTargetTowerId=0,KronexTowersBurned=0;
    float KronexWalkBlend=1.f;
    float KronexScanElapsed=0.f; // Road scan or tower scan, depending on the target ID.
    float KronexAimYaw=0.f,KronexAimPitch=0.f;
    bool KronexHoldingPosition=false,KronexFiring=false;
    float BossMaxHealth=0.f,BossNextSmoke=0.f,BossNextSpark=0.f;
    TOptional<FTransform> LastVehicleRenderTransform;
    float NextBurnSmokeTime=0;
};
struct FSiegePad {
    static constexpr float MaxHealth=1000.f;
    FVector Position;
    int32 Kind=-1, Level=1;
    float Cooldown=0, Aim=0;
    FRotator BarrelAim=FRotator::ZeroRotator;
    float Health=MaxHealth;
    bool Repairing=false;
    int32 NextShotSound=0;
    int32 NextMuzzle=0;
    UStaticMeshComponent* Head=nullptr;
    UStaticMeshComponent* Barrel=nullptr;
    TArray<UStaticMeshComponent*> Parts;
    int32 TowerId=0,Experience=0;
    double RankAnimationStart=-1.0;
    TOptional<FVector2f> ArtilleryOffset;
};

enum class ESiegeTowerCommand : uint8 { None, Sell, Repair };

struct FSiegeTowerModel {
    UStaticMesh* Base=nullptr;
    UStaticMesh* Head=nullptr;
    UStaticMesh* Barrel=nullptr;
    FVector BarrelPivot=FVector::ZeroVector;
    TArray<FVector3f, TInlineAllocator<4>> Muzzles;
};

USTRUCT()
struct FSiegeTowerShotSounds {
    GENERATED_BODY()

    UPROPERTY() TArray<TObjectPtr<USoundWave>> Variants;
};

struct FSiegeEffect {
    static constexpr int32 VioletLaserBeam=2;
    static constexpr int32 BlueLaserBeam=3;
    static constexpr int32 VioletLaserImpact=8;
    static constexpr int32 FortressImpact=9;
    static constexpr int32 RedLaserImpact=10;
    static constexpr int32 ArtilleryWake=12;
    static constexpr int32 Flamethrower=15;
    static constexpr int32 ArtilleryWave=16;
    static constexpr int32 ArtilleryMuzzle=17;
    static constexpr int32 MachineGunMuzzle=18;
    static constexpr int32 ElectricImpact=19;
    static constexpr int32 VeteranElectricImpact=20;
    static constexpr int32 TracerMuzzle=21;
    static constexpr int32 PulseShell=23, BluePulseShell=24, PulseMuzzle=25;
    static constexpr int32 GuardianImpact=28;
    static constexpr int32 PulseShellWake=29;
    static constexpr float CannonTracerLength=128.f;
    static constexpr float PulseMuzzleDuration=.87f;
    static constexpr float LaserImpactLifetime=.28f;
    static constexpr float LaserImpactCycle=.48f;
    static constexpr float LaserImpactFrameCount=30.f;
    static constexpr float RedLaserBeamLifetime=.17f;
    static constexpr float ArtilleryMuzzlePeakTime=.16f;
    static constexpr float ArtilleryMuzzleDuration=.52f;
    static constexpr float ArtilleryMuzzleSmokeDuration=1.65f;
    static constexpr float TracerMuzzleDuration=.13f;
    static constexpr float ArtillerySmokeLifetime=1.4f;
    static constexpr float HellcoreSmokeLifetime=62.f/30.f;

    FVector A,B;
    float Life=0, MaxLife=0;
    int32 Kind=0;
    float Damage=0;
    int32 TargetId=0;
    float Radius=0;
    int32 VisualId=0;
    int32 SourceTowerId=0;
    bool VeteranBeam=false;
    bool RetargetInfantry=false;
    bool VeteranArtillery=false;

    bool IsSustainedLaser() const { return (Kind==VioletLaserBeam||Kind==BlueLaserBeam)&&Damage>0; }
    bool IsElectricImpact() const { return Kind==ElectricImpact||Kind==VeteranElectricImpact; }
    bool IsEnergyImpact() const { return (Kind>=VioletLaserImpact&&Kind<=RedLaserImpact)||IsElectricImpact(); }
    bool IsPulseShell() const { return Kind==PulseShell||Kind==BluePulseShell; }
    static float LaserImpactFrame(float Age,float Cycle=LaserImpactCycle) {
        const float Frame=FMath::Fmod(FMath::Max(Age,0.f),Cycle)*(LaserImpactFrameCount/Cycle);
        return FMath::Min(Frame,LaserImpactFrameCount-.001f);
    }
};
struct FSiegeNumber {
    static constexpr float DamageDuration=.65f,RewardDuration=1.2f;
    FVector Position;
    int32 Damage,Reward;
    float DamageMultiplier=1.f;
    float Age=0.f;
    FBox InfantryRewardBounds{ForceInit};
};

struct FSiegeMissileWakePoint {
    static constexpr int32 RingSides=12;
    FVector Position;
    double Time;
    double Distance;
};

struct FSiegeAirTrail {
    FVector End;
    double StartX;
    double EndTime;
    float Speed;
};

struct FSiegeTankTrackSegment {
    static constexpr int32 RowSize = 4;
    FVector Corners[RowSize * 2];
    double BirthTime;
};

struct FSiegeTankDustPuff {
    FVector Origin;
    double BirthTime;
    float Strength, Seed;
};

struct FSiegeTankBurnSmoke {
    FVector Origin;
    float BirthTime, SideDrift;
};

USTRUCT()
struct FSiegeTankWreck {
    GENERATED_BODY()

    UPROPERTY() FTransform Transform;
    UPROPERTY() float ExpiresAt=0;
    UPROPERTY() int32 TankId=0;
    UPROPERTY() int32 KronexDamageStage=INDEX_NONE;
    float NextSmokeTime=0;
};

USTRUCT()
struct FSiegeKronexDebris {
    GENERATED_BODY()

    static constexpr float SettleDuration=.26f;
    UPROPERTY() int32 Piece=INDEX_NONE;
    UPROPERTY() int32 BossId=0;
    UPROPERTY() FTransform Pose;
    UPROPERTY() FVector Velocity=FVector::ZeroVector;
    UPROPERTY() FVector SpinAxis=FVector::UpVector;
    UPROPERTY() float SettleRemaining=0.f;
    UPROPERTY() bool Settled=false;
    float LastTime=0.f;
    float NextSmokeTime=0.f;
};

struct FSiegeTankBurnSprite {
    FTransform Transform;
    FVector2f FrameAndOpacity;
};

struct FSiegeFlamePuff {
    FVector Origin, Travel, Spread;
    float BirthTime, Seed;
};

struct FSiegeFlameStream {
    TArray<FSiegeFlamePuff, TInlineAllocator<32>> Puffs;
    float NextPuffTime = -1.f;
    int32 PuffIndex = 0;
};

struct FSiegeCameraInput {
    FIntPoint Size=FIntPoint::ZeroValue;
    FVector2D Cursor=FVector2D::ZeroVector, Keys=FVector2D::ZeroVector;
    bool HasCursor=false, Dragging=false, OtherMouseButton=false;
    float Wheel=0, Tilt=0;
};

UCLASS()
class ASiegeGameMode : public AGameModeBase {
    GENERATED_BODY()
public:
    ASiegeGameMode();
    virtual void BeginPlay() override;
    virtual void InitGame(const FString& MapName,const FString& Options,FString& ErrorMessage) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void Tick(float DeltaSeconds) override;

    float Height(float X,float Y) const;
    static constexpr float TerrainVertexStep = 6.25f;
    static float Edge(float X,int32 Side);
    float RoadCenter(float X,int32 Route=0) const;
    bool Walkable(float X,float Y,float Margin=0) const;
    bool IsSummerPass() const { return Mission == 2; }
    static constexpr int32 SnowMissionNumber=5;
    static constexpr int32 AvailableMissions[]={1,2,3,SnowMissionNumber};
    static constexpr bool IsAvailableMission(int32 Number) {
        for(int32 Available:AvailableMissions)if(Number==Available)return true;
        return false;
    }
    bool IsSnowMission() const { return Mission == SnowMissionNumber; }
    bool IsPassMission() const { return IsSummerPass() || IsSnowMission(); }
    bool IsDesertMission() const { return IsRockyDesert(); }
    bool IsRockyDesert() const { return Mission == 3; }
    float MissionLength() const { return FirstMissionLength * (Mission==1 ? 1.f : ExpandedMissionScale); }
    static constexpr float DesertWidthScale=1.25f;
    static constexpr double MinCameraZoom=3600.;
    static constexpr double MaxCameraZoom=9200.;
    static float DesertRoadCenter(float X,int32 Route);
    static double WidenDesertY(float X,double Y);
    static FVector2f DesertPadSite(int32 Index);
    static const TCHAR* MissionTitle(int32 Number);
    static constexpr int32 GuardianTower=0,FortressTower=2,SiegeLaserTower=4,TeslaTower=5,TracerTower=6,FlamethrowerTower=7;
    static constexpr int32 PulseTower=8;
    static constexpr int32 TowerTypes=PulseTower+1,MaxTowerLevel=4;
    // Guardian keeps its saved kind for towers built before it left the menu.
    static constexpr int32 BuildTowerKinds[]={TracerTower,1,FortressTower,3,SiegeLaserTower,TeslaTower,FlamethrowerTower,PulseTower};
    static constexpr int32 BuildTowerCount=UE_ARRAY_COUNT(BuildTowerKinds);
    static int32 TowerShotProfile(const FSiegePad& Pad){return Pad.Kind==TracerTower&&Pad.Level>=2?GuardianTower:Pad.Kind;}
    static constexpr int32 PulseBarrelCount=3;
    static constexpr float PulseShotInterval=.18f;
    static const FSiegeTowerSpec& TowerSpec(int32 Kind);
    static float DamageMultiplier(ESiegeDamageType DamageType,ESiegeArmorType ArmorType);
    static float TowerRange(int32 Kind,int32 Level=1){return TowerSpec(Kind).Range+(Level-1)*(Kind==FlamethrowerTower?75:100);}
    static float TowerDamage(int32 Kind,int32 Level){return TowerSpec(Kind).Damage*(1+(Level-1)*.65f);}
    static constexpr int32 VeteranKills=20,KillsPerBar=5;
    static bool IsVeteran(const FSiegePad& Pad){return Pad.Experience>=VeteranKills;}
    static int32 VeteranBars(const FSiegePad& Pad){return IsVeteran(Pad)?0:FMath::Clamp(Pad.Experience/KillsPerBar,0,3);}
    static float TowerDamage(const FSiegePad& Pad){return TowerDamage(Pad.Kind,Pad.Level)*(IsVeteran(Pad)?1.3f:1.f);}
    static float TowerReload(int32 Kind,int32 Level){return TowerSpec(Kind).Reload/(1+(Level-1)*.18f);}
    static int32 FortressBeamKind(const FSiegePad& Pad){return IsVeteran(Pad)?FSiegeEffect::VioletLaserBeam:FSiegeEffect::BlueLaserBeam;}
    static constexpr int32 LaserPulseCount=8;
    static constexpr float LaserPulseInterval=.5f,LaserDuration=LaserPulseInterval*LaserPulseCount;
    FVector WorldAt(float X,float Y,float Offset=0) const;
    static constexpr int32 TutorialWaveCount=30;
    static int32 TutorialWaveSize(int32 WaveNumber,bool PreviousPlan=false,bool PreviousBalance=false);
    int32 WavesLeft() const;
    float TimeUntilFirstWave() const;
    bool CanStartWave() const;
    void StartWave();
    bool HasActiveKronex() const;
    bool CanLaunchKronexAttack() const;
    void LaunchKronexAttack();
    bool CanPreviewFireLaser() const;
    void PreviewFireLaser();
    bool CanPreviewBlackSunLaser() const;
    void PreviewBlackSunLaser();
    bool CanPreviewTankShot() const;
    void PreviewTankShot();
    void SpawnHorde(int32 Count,bool AcrossMap=false,float InfantrySpawnAdvance=0.f,float EntryX=MapEntranceX+65.f);
    void StartBonusTankWave();
    void PutTankInLane(FSiegeOrc& Tank,int32 Lane);
    static bool IsTank(int32 Kind){return Kind==1;}
    static constexpr float TankMaxHealth(int32 Wave){return 550.f+Wave*90.f;}
    static constexpr float BonusTankHealth=600.f;
    static constexpr float TankGap=360.f;
    static constexpr float VehicleScaleMultiplier=1.25f;
    static constexpr float HunterScaleMultiplier=1.2f*VehicleScaleMultiplier;
    static constexpr float TankScale=2.5f*HunterScaleMultiplier;
    static constexpr float KronexScale=2.f;
    static constexpr float KronexHealth(int32 WaveNumber){return FKronexBoss::HunterHealthMultiplier*TankMaxHealth(WaveNumber);}
    static constexpr float KronexAttackRange=1650.f;
    static constexpr int32 KronexTowerLimit=FKronexBoss::TowerLimit;
    static constexpr float TankTrackOuter=41.f*HunterScaleMultiplier;
    static constexpr float TankTrailRear=24.8f*TankScale;
    bool Build(int32 Pad,int32 Kind);
    bool UsesTestRules() const {return TestMode||Stress;}
    bool CanAfford(int32 Cost) const {return UsesTestRules()||Gold>=Cost;}
    static int32 TowerCost(int32 Kind){return Kind>=0&&Kind<TowerTypes?TowerSpec(Kind).Cost:MAX_int32;}
    static bool CanTarget(int32 TowerKind,int32 EnemyKind){return (TowerKind==3)==(EnemyKind==2);}
    FVector EnemyLocation(const FSiegeOrc& Enemy) const;
    FVector LaserContact(const FSiegeOrc& Enemy,const FVector& Origin) const;
    void AddEnergyImpact(const FSiegeEffect& Beam,float Duration,float Age);
    void FadeEnergyImpact(const FSiegeEffect& Beam,float BeamAge,float FadeAge);
    FTransform TankTransform(const FSiegeOrc& Tank) const;
    void RefreshCombatMeshes();
    void BeginPlacement(int32 Kind);
    void CancelPlacement();
    void UpdatePlacement(FVector2D Screen,bool PointerInWorld);
    bool ConfirmPlacement();
    int32 FindPadAtScreen(FVector2D Screen,float Assist=28.f) const;
    static int32 UpgradeCost(int32 Level){return 100*Level;}
    static constexpr float FullRepairSeconds=12.f;
    static int32 SaleRefund(const FSiegePad& Pad);
    static int32 RepairCost(const FSiegePad& Pad);
    static float RepairSeconds(const FSiegePad& Pad);
    static FVector TowerStatusAnchor(const FSiegePad& Pad);
    ESiegeTowerCommand GetTowerCommand() const {return TowerCommand;}
    double GetTowerCommandStart() const {return TowerCommandStart;}
    void SetTowerCommand(ESiegeTowerCommand Command);
    void ApplyTowerCommand(int32 Pad);
    bool CanLearnAbility(ESiegeAbility Ability) const;
    bool LearnAbility(ESiegeAbility Ability);
    void SelectAbility(ESiegeAbility Ability);
    bool CastAbility(ESiegeAbility Ability,FVector2D Center=FVector2D::ZeroVector);
    void CancelAbilityInput();
    void DrawStrikeReticle(ESiegeAbility Ability,FVector2D Center);
    FSiegeAbilityProgress AbilityProgress;
    bool AbilityMenuOpen=false;
    ESiegeAbility AimedAbility=ESiegeAbility::None;
    double AbilityLearnedAt=-1.;
    void Upgrade(int32 Pad);
    void Sell(int32 Pad);
    void Reset();
    void RebuildNavigation();
    void Verify();
    void SetSpeed();
    void SetPaused(bool bPaused);
    void SetRainyWeather(bool bRain);
    bool IsRainyWeather() const { return WeatherCycleElapsed >= DayWeatherSeconds; }
    static constexpr double DayWeatherSeconds = 11 * 60.0;
    static constexpr double WeatherCycleSeconds = DayWeatherSeconds + 4 * 60.0;
    void ToggleMenu();
    void OpenMissionMenu();
    void SelectMission(int32 Number);
    void LeaveToFrontEnd();
    void OpenSaveMenu(bool Loading);
    bool SaveSlot(int32 Slot);
    bool LoadSlot(int32 Slot);
    FString SaveSlotPath(int32 Slot) const;
    void RefreshSaveSlots();
    void Damage(int32 Index,float Amount,int32 Kind,int32 SourceTowerId=0);
    int32 Cell(FVector2f P) const;
    bool ScreenToWorld(FVector2D Screen,FVector2D& Out) const;

    TArray<FSiegeOrc> Orcs;
    TArray<FSiegePad> Pads;
    TArray<FSiegeEffect> Effects;
    TMap<int32,TArray<FSiegeMissileWakePoint>> MissileWakes;
    double MissileWakeTime=0;
    int32 NextMissileWakeId=0;
    TArray<FSiegeNumber> Numbers;
    static constexpr int32 MaxLives=100;
    int32 Gold=600,Lives=MaxLives,Wave=0,Kills=0,Alive=0,Selected=-1,BuildKind=-1;
    int32 PlacementPad=-1;
    FVector PlacementPosition=FVector::ZeroVector;
    bool PlacementVisible=false,PlacementValid=false;
    int32 WaveRemaining=0,TotalSpawned=0,Leaks=0;
    int32 NextTowerId=1;
    float GameTime=0,Speed=1,SimMilliseconds=0,FrameMilliseconds=16;
    float SpawnClock=0,Intermission=0;
    bool Paused=false,Finished=false,Stress=false;
    bool BonusTankWave=false;
    bool MenuOpen=false;
    enum EMenuScreen { PauseMenu, SaveMenu, LoadMenu, ExitMenu, MissionMenu, MainMenu, LeaveMissionMenu };
    bool ChooseMissionAtStartup=false;
    int32 FrontEndMission=1;
    bool ReadyToPlay=false;
    int32 MenuScreen=0,MenuSlot=0;
    bool MenuConfirm=false;
    FString MenuMessage;
    TArray<FString> SaveSlotLabels;
    TArray<bool> SaveSlotExists;
    bool DesignPhoto=false;
    FString Notice;
    int32 PreviewTooltip=-1;
    FVector2D PreviewPointer=FVector2D(-1,-1);
    bool PreviewClick=false;
    float NoticeTime=0;

    UPROPERTY() TObjectPtr<UCameraComponent> Camera;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Crowd;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Corpses;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> InfantryBurnFire;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> WeaponFX;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> MuzzleFX;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> LaserMuzzleFX;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> LaserImpactFX;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> ProjectileCores;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> NativeTracers;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> HellcoreProjectiles;
    FVector TracerAxis=FVector::ForwardVector,TracerScale=FVector::OneVector,TracerCenter=FVector::ZeroVector;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> CombatSmoke;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> TankDamageFire;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> TankDamageSmoke;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> FlamethrowerFire;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> FlamethrowerSmoke;
    UPROPERTY() TArray<TObjectPtr<UPointLightComponent>> FlamethrowerLights;
    TMap<int32, FSiegeFlameStream> FlamethrowerStreams;
    TRingBuffer<FSiegeTankBurnSmoke> TankBurnSmoke;
    static constexpr int32 TankBurnPointCount=3;
    bool bVehicleRenderTransformsMoved=false;
    bool bStrikeBombersMoved=false;
    TOptional<float> LastStrikeRenderTime;
    UPROPERTY() TObjectPtr<UMaterialInterface> VehicleDetailMaterial;
    bool IsVehicleMotionActive() const { return !Paused&&!MenuOpen&&!Finished; }
    void UpdateVehicleDetail();
    static constexpr float TankWreckBurnSeconds=15.f;
    static constexpr float TankWreckFadeSeconds=2.f;
    FVector HunterBurnPoints[TankBurnPointCount];
    TArray<FSiegeTankWreck> TankWrecks;
    void AddTankWreck(const FSiegeOrc& Unit,float PreviousHealth);
    using FWreckMeshes=TArray<UInstancedStaticMeshComponent*,TInlineAllocator<4>>;
    FWreckMeshes GetWreckMeshes(const FSiegeTankWreck& Wreck) const;
    void AddWreckInstances(const FSiegeTankWreck& Wreck);
    void AddTankBurn(int32 TankId,FVector2f Velocity,float& NextSmokeTime,const FVector (&Points)[TankBurnPointCount],
        const FQuat& Billboard,double TankFrontDepth,TArray<FSiegeTankBurnSprite>& Fire,float Strength);
    void DrawTankBurn(const FQuat& Billboard,const TArray<FSiegeTankBurnSprite>& Fire);
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> MissileWakeMesh;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> ArtilleryWaveMesh;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> StrikeVisuals;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> StrikeReticle;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> ShieldDome;
    void UpdateShieldDome();
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> StrikeBombers;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> StrikeBombs;
    FVector StrikeBomberHardpoints[3];
    UPROPERTY() TArray<TObjectPtr<UPointLightComponent>> StrikeLights;
    UPROPERTY() TArray<TObjectPtr<USpotLightComponent>> SunShaftLights;
    UPROPERTY() TArray<TObjectPtr<ULocalFogVolumeComponent>> SunShaftFog;
    UPROPERTY() TObjectPtr<USoundWave> BombReleaseSound;
    UPROPERTY() TObjectPtr<USoundWave> BombImpactSound;
    UPROPERTY() TObjectPtr<USoundWave> BlackSunChargeSound;
    UPROPERTY() TObjectPtr<USoundWave> BlackSunImpactSound;
    UPROPERTY() TObjectPtr<USoundCue> BlackSunOverheadLoop;
    UPROPERTY() TObjectPtr<UAudioComponent> BlackSunOverheadAudio;
    UPROPERTY() TArray<TObjectPtr<USoundWave>> BlackSunOverheadExplosionSounds;
    UPROPERTY() TObjectPtr<USoundWave> BlackSunFinalExplosionSound;
    double BlackSunNextExplosionAudioTime=0.;
    int32 BlackSunNextOverheadSound=0;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> AirTrailMesh;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> TankTrackMesh;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> TankDustMesh;
    TMap<int32, FSiegeAirTrail> AirTrails;
    TRingBuffer<FSiegeTankTrackSegment> TankTracks;
    TRingBuffer<FSiegeTankDustPuff> TankDust;
    double VehicleTrailTime = 0;
    static constexpr float CopterSpeed = 142.f;
    static constexpr float CopterAltitude = 330.f;
    static constexpr float CopterScale = 2.1f*VehicleScaleMultiplier*1.3f;
    static constexpr int32 CopterColumns = 3;
    static constexpr float CopterSpacing = 185.f;
    void PrimeVehicleTrailMaterials();
    void RecordVehicleTrail(FSiegeOrc& Unit, const FVector2f& NextPosition, float Dt);
    void DrawVehicleTrails();
    void ClearVehicleTrails();
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> TankBodies;
    UPROPERTY() TArray<TObjectPtr<UInstancedStaticMeshComponent>> TankShotPreviewMeshes;
    FVector TankShotMuzzle=FVector::ZeroVector,TankShotTarget=FVector::ZeroVector;
    float TankShotPreviewAge=-1.f;
    void ClearTankShotPreview();
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> HunterRoadWheels;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> HunterSprockets;
    FVector HunterAxles[8];
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> TankLensGlows;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> HunterWrecks;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Copters;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> CopterUpperRotors;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> CopterLowerRotors;
    FVector CopterRotorHubs[2];
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Missiles;
    UPROPERTY() TArray<TObjectPtr<UPointLightComponent>> CombatLights;
    UPROPERTY() TArray<TObjectPtr<ULocalFogVolumeComponent>> CombatVolumes;
    UPROPERTY() TObjectPtr<UParticleSystem> M5Lightning;
    UPROPERTY() TObjectPtr<UParticleSystem> M5LightningMuzzle;
    UPROPERTY() TObjectPtr<UParticleSystem> M5VeteranLightning;
    UPROPERTY() TObjectPtr<UParticleSystem> M5VeteranMuzzle;
    UPROPERTY() TArray<TObjectPtr<UParticleSystemComponent>> NativeParticles;
    TArray<int32> NativeParticleIds;
    TSet<int32> NativeParticlesUsed;
    int32 NativeVisualSerial=0;
    UPROPERTY() TArray<TObjectPtr<USpotLightComponent>> HeadlightLights;
    TArray<FVector> HeadlampOffsets;
    UPROPERTY() TArray<TObjectPtr<UMaterialInstanceDynamic>> CombatModelMaterials;
    UPROPERTY() TArray<TObjectPtr<UMaterialInstanceDynamic>> KronexMaterials;
    UPROPERTY() TArray<TObjectPtr<UInstancedStaticMeshComponent>> KronexMeshes;
    UPROPERTY() TArray<TObjectPtr<UInstancedStaticMeshComponent>> KronexWreckMeshes;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> KronexWreckMaterial;
    struct FKronexPiece {
        int32 Parent=INDEX_NONE;
        int32 Finish=0;
        FVector Pivot=FVector::ZeroVector;
        FVector Sole=FVector::ZeroVector;
        TArray<FVector3f> DebrisVertices;
    };
    TArray<FKronexPiece> KronexPieces;
    TArray<FTransform> KronexWalk;
    int32 KronexLoopStart=0,KronexFrameCount=0,KronexSampleRate=0;
    TMap<int32,TArray<FTransform>> KronexLastPose;
    TArray<FSiegeKronexDebris> KronexDebris;
    struct FBossSparkBurst {
        FVector Origin,Normal;
        float BirthTime;
    };
    TArray<FBossSparkBurst,TInlineAllocator<8>> BossSparkBursts;
    void SpawnBossSparks(const FTransform& Part,const FSiegeBoss::FDamageSite& Site);
    void OnKronexDamaged(const FSiegeOrc& Unit,float PreviousHealth);
    void AddKronexBurn(FSiegeOrc& Unit,const FQuat& Billboard,TArray<FSiegeTankBurnSprite>& Fire);
    void AddKronexDebrisBurn(const FQuat& Billboard,TArray<FSiegeTankBurnSprite>& Fire);
    static FVector KronexTowerContact(const FSiegePad& Tower);
    FRotator KronexRoadHeading(float X) const;
    int32 KronexTargetPad(const FSiegeOrc& Unit) const;
    bool AimKronex(FSiegeOrc& Unit,const FSiegePad* Target,float Dt) const;
    bool UpdateKronexAttack(FSiegeOrc& Unit,float Dt);
    void LoadKronex();
    void LoadKronexWreck();
    void RefreshKronex(bool bRenderMovement);
    void ResetKronexRender();
    FSiegeTowerModel TowerModels[TowerTypes];
    float TeslaModelScale=1.f;
    UMaterialInstanceDynamic* TowerMaterials[TowerTypes][MaxTowerLevel]={};
    UMaterialInstanceDynamic* VeteranTowerMaterials[MaxTowerLevel]={};
    UMaterialInstanceDynamic* VeteranFortressMaterial=nullptr;
    UPROPERTY() TArray<TObjectPtr<UTexture2D>> BuildPortraits;
    UPROPERTY() TArray<TObjectPtr<UTexture2D>> AbilityPortraits;
    UPROPERTY() TArray<TObjectPtr<UTexture2D>> CombatIcons;
    UPROPERTY() TArray<TObjectPtr<UObject>> Resources;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> GroundMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> RockMaterial;
    UPROPERTY() TObjectPtr<UTexture2D> SandBedrockControl;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> MeadowRockMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> StoneMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> MetalMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ConcreteMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> PlacementMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> CoverGrassMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> CoverShrubMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> GrassVolumeMaterial;

    static constexpr float TerrainCenterX=2400.f;
    static constexpr float DetailedHalfWidth=4800.f;
    static constexpr float MapEntranceX=0.f;
    static constexpr float Grid=25.f;
    static constexpr float FirstMissionLength=4800.f;
    static constexpr int32 MissionPadCount=18;
    static constexpr float ExpandedMissionScale=1.30f;
    // The full first-mission lowland peaks at 1329 cm between its two edges.
    static constexpr float SummerAsphaltHalfWidth=1330.f;
    static constexpr float SummerRoadWidening=SummerAsphaltHalfWidth-570.f;
    static constexpr float FirstNavHalfWidth=800.f;
    int32 NX=static_cast<int32>(FirstMissionLength/Grid),NY=64;
    float NavHalfWidth=FirstNavHalfWidth;
    TArray<int32> Distance,Heads;
    TArray<FVector2f> Directions,NextPositions;
    TArray<uint8> Blocked;
    TArray<FTransform> Transforms, PreviousCrowdTransforms;
    bool bInfantryRenderTransformsMoved=false;
    FQuat CrowdViewRotation=FQuat::Identity;
private:
    int32 Mission=1;
    int32 StartupSaveSlot=INDEX_NONE;
    bool MissionTravelPending=false;
    TSharedPtr<SWidget> MissionLoadingOverlay;
    void HideMissionLoadingOverlay();
    void OpenMission(int32 Number,int32 SaveSlotIndex=INDEX_NONE);
    float RouteEdge(float X,int32 Side) const;
    float SummerGroundHeight(float X,float Y) const;
    float SnowGroundHeight(float X,float Y) const;
    FVector2f SummerPadSite(int32 Index) const;
    void CreateSummerScenery();
    void CreateSnowTowerTerraces();
    void CreateSummerVegetation();
    static constexpr float DesertRoadWidening=1.30f;
    static constexpr float FormerDesertRoadHalfWidth=330.f*DesertWidthScale;
    static constexpr float DesertRoadHalfWidth=FormerDesertRoadHalfWidth*DesertRoadWidening;
    static constexpr float DesertOutsideShift=2.f*(DesertRoadHalfWidth-FormerDesertRoadHalfWidth);
    float TankLaneSpacing() const { return 185.f*(IsDesertMission()?DesertWidthScale*DesertRoadWidening:1.f); }
    static float DesertRoadElevation(float X,int32 Route);
    int32 GroundRouteAt(float X,float Y) const;
    bool TowerCanReachRoute(const FSiegePad& Pad,const FSiegeOrc& Enemy) const;
    float FlightAltitude() const { return IsDesertMission()?1450.f:CopterAltitude; }
    float DesertGroundHeight(float X,float Y) const;
    void CreateDesertScenery();
    void ReviewDesertCombat();
    TArray<FBox2D> SummerRockFootprints;
    void RenderMeadowPlants(TArray<FTransform>* Plants,TArray<float>* PlantShade);
    float InfantryColumnSpacing() const;
    static constexpr float CorpseLifetimeSeconds=15.f;
    static constexpr float CorpseFadeSeconds=2.f;
    static constexpr float InfantryBurnSeconds=1.6f;
    static constexpr float CorpseBurnSeconds=3.5f;
    TArray<float> CorpseExpirations;
    TArray<float> CorpseBurnExpirations;
    void UpdateInfantryCorpses();
    void DrawInfantryBurns(const FQuat& Billboard);
    static constexpr float TerrainRadius=20000.f;
    static constexpr int32 InfantryColumns=8;
    static constexpr float InfantrySpacing=48.f;
    static constexpr float InfantryMarchSpeed=106.f;
    static constexpr int32 FirstPreviousExpandedWave=9,FirstPreviousAirWave=28;
    static constexpr float RoadSpawnX=-1800.f;
    static constexpr float WaveSpawnLimitX=MapEntranceX-250.f;
    enum class EWaveFormation : uint8 { Infantry, Tanks, GroundConvoy, CombinedConvoy, Aircraft };
    struct FWaveDefinition {
        int32 Size;
        EWaveFormation Formation;
        int32 GroundRankSize=0;
        int32 HunterCount=0;
        float RankSpacing=0.f;
    };
    struct FWaveRank {
        int32 Size;
        float Spacing,Depth,Speed;
        float Interval() const { return Spacing/Speed; }
    };
    static const FWaveDefinition TutorialWaves[TutorialWaveCount];
    static FWaveDefinition TutorialWaveDefinition(int32 WaveNumber,bool PreviousBalance);
    float InfantryFileOffset(int32 Column) const;
    void AddCombatNumber(FVector Position,int32 Damage,int32 Reward,bool GroupInfantryReward=false,float DamageMultiplier=1.f);
    void RegisterSpawnedEnemies(int32 First);
    EWaveFormation WaveFormation() const;
    FWaveRank WaveRank(EWaveFormation Formation) const;
    bool IsRoadConvoy() const;
    float CopterFlightSpeed() const;
    bool GetCameraFrustum(FConvexVolume& Frustum) const;
    TOptional<float> FindHiddenRoadEntry(float StartX,float FormationDepth) const;
    bool HasExitedView(const FSiegeOrc& Unit,const FConvexVolume& Frustum) const;
    float WaveEntryX=WaveSpawnLimitX;
    void SpawnWaveRank(EWaveFormation Formation,int32 Count,float RankX);
    void SpawnCopterRank(int32 Count,float X,float Health);
    void SpawnTestCopters();
    void SpawnKronex(float X);
    void SpawnWaveUnits(float Dt);
    void UpdateWaveProgress(float Dt);
    bool LegacyWaveSpawns=false;
    bool PreviousWavePlan=false;
    bool PreviousWaveBalance=false;
    bool InfantryOnlyWave=false;
    int32 LastCopterColumn=INDEX_NONE;
    float LastCopterRowX=0.f;
    void PutCopterInFormation(FSiegeOrc& Copter,float FirstRowX);
    static constexpr int32 TerrainTileQuads=128;
    TArray<float> TerrainColumns,TerrainRows;
    UPROPERTY() TArray<TObjectPtr<UProceduralMeshComponent>> TerrainTiles;
    void CreateTerrain();
    void CreateFoundation(FVector Position);
    void CreateTowerTerrace(FVector Position,float HalfLength,float HalfWidth,float Yaw=0.f);
    void CreateScenery();
    void CreateMaterials();
    void LoadCombatExplosions();
#if WITH_EDITOR
    bool CombatExplosionsCompiling();
#endif
    void SpawnTankExplosion(const FSiegeOrc& Tank);
    void SpawnTowerExplosion(const FSiegePad& Tower);
    void SpawnKronexExplosion(const FSiegeOrc& Unit);
    void SpawnCopterExplosion(FVector Position);
    void SpawnCopterMissileImpact(FVector Position);
    void SpawnPulseImpact(FVector Position,float Age);
    void SpawnArtilleryExplosion(FVector Position, bool bVeteran, float WaveAge = 0.f);
    void SpawnArtilleryDust(FVector Position,float Age,bool bVeteran=false,float ScaleOverride=0.f,float PlaybackRate=1.f,bool bGrounded=true);
    void UpdateArtilleryDust(float Dt);
    struct FGroundCrater {
        TWeakObjectPtr<UProceduralMeshComponent> Mesh;
        float CreatedAt;
    };
    UPROPERTY() TObjectPtr<UMaterialInterface> GroundCraterMaterial;
    TArray<FGroundCrater> GroundCraters;
    void SpawnGroundCrater(FVector Position,float Radius);
    void UpdateGroundCraters();
    void ClearGroundCraters();
    void SpawnCombatExplosion(UNiagaraSystem* System,FVector Position,float ScaleOverride=0.f,
        float PlaybackOverride=0.f,float EmissionOverride=0.f,bool bVioletSunContact=false);
    void ActivateCombatExplosion(UNiagaraComponent* Component, float EmissionWindow, float PlaybackRate,
        bool bStopImmediately = false);
    struct FFireLaserShot;
    void LoadFireLaserPreview();
    UStaticMeshComponent* CreateFireLaserCore(UStaticMesh* Mesh, UMaterialInterface* Material, FName Name);
    FFireLaserShot LaunchFireLaserShot(const FVector& Start, const FVector& End, const FVector& Impact,
        float LaunchAge, float Scale, float TrailScaleMultiplier = 1.f, bool bViolet = false);
    bool AdvanceFireLaserShot(FFireLaserShot& Shot, float Age, bool bCompactImpact=false);
    void SpawnFireLaserImpact(const FFireLaserShot& Shot, bool bCompactImpact);
    void DrawFireLaserShot(UStaticMeshComponent& Core, const FFireLaserShot& Shot, float Age);
    void UpdateFireLaserPreview(float Dt);
    void ClearFireLaserPreview();
    void UpdateBlackSunLaserPreview(float Dt);
    void DrawBlackSunOverheadBeams();
    void ClearBlackSunOverheadBeams();
    void DrawBlackSunLaserCores();
    void LaunchBlackSunLaser(const FVector& Origin, const FVector& Target, float LaunchAge, int32 GroundRay);
    UNiagaraComponent* SpawnFireLaserEffect(UNiagaraSystem* System, const FVector& Position,
        const FRotator& Rotation, float Scale, float EmissionWindow, bool bViolet=false);
    void SpawnSupportImpact(ESiegeAbility Ability,FVector Position,int32 Index);
    static constexpr int32 SunContactTintDataIndex=8;
    void SpawnSunBeamBursts(FSiegeAbilityArea& Area,float Age,bool bVioletPreview=false);
    void SpawnSunContact(FVector Position,int32 Index,bool bOrbital,float Strength=1.f,bool bViolet=false);
    bool PlayBlackSunPreviewExplosion(USoundWave* Sound,FVector Position,float Volume);
    void UpdateBlackSunOverheadAudio(const FVector& Contact,float Strength);
    void PlayCombatSound(USoundWave* Sound, FVector Position, float Volume) const;
    void LoadTowerShotSounds();
    void PlayTowerShot(FSiegePad& Pad, FVector Muzzle) const;
    void UpdateKronexBeamAudio(int32 UnitId,const FVector& Muzzle);
    void StopKronexBeamAudio(TConstArrayView<int32> Keep={});
    void UpdateCombatExplosionClock(float PreviousSpeed = 0.f);
    void ClearCombatExplosions();
    UFUNCTION() void OnCombatExplosionFinished(UNiagaraComponent* Component);
    UPROPERTY() TArray<TObjectPtr<UNiagaraSystem>> TankExplosionSystems;
    UPROPERTY() TObjectPtr<UNiagaraSystem> TowerExplosion;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> FireLaserCore;
    UPROPERTY() TObjectPtr<UMaterialInterface> BlackSunLaserCoreMaterial;
    UPROPERTY() TObjectPtr<UNiagaraSystem> FireLaserProjectile;
    UPROPERTY() TObjectPtr<UNiagaraSystem> FireLaserSmoke;
    UPROPERTY() TObjectPtr<UNiagaraSystem> FireLaserSparks;
    UPROPERTY() TObjectPtr<UNiagaraSystem> FireLaserImpact;
    UPROPERTY() TObjectPtr<UNiagaraSystem> BlackSunLaserImpact;
    UPROPERTY() TObjectPtr<UNiagaraSystem> BlackSunOverheadBeam;
    UPROPERTY() TObjectPtr<UNiagaraSystem> BlackSunOverheadHit;
    UPROPERTY() TObjectPtr<UMaterialParameterCollection> BlackSunBeamParameters;
    UPROPERTY() TArray<TObjectPtr<UNiagaraComponent>> BlackSunOverheadBeams;
    UPROPERTY() TArray<TObjectPtr<UNiagaraComponent>> BlackSunOverheadHits;
    UPROPERTY() TObjectPtr<UNiagaraSystem> FireLaserShockwave;
    static constexpr float FireLaserFlightDuration = .56f;
    static constexpr float FireLaserEffectScale = 1.65f;
    static constexpr float FireLaserImpactScaleMultiplier = 1.2f;
    static constexpr float BlackSunLaserEffectScale = .5f * FireLaserEffectScale;
    static constexpr float BlackSunLaserParticleScaleMultiplier = .512f * .8f;
    static constexpr float BlackSunAirImpactScaleMultiplier = .75f;
    struct FFireLaserShot {
        FVector Start, End, Impact;
        FRotator Heading;
        float LaunchAge, Scale;
        TWeakObjectPtr<UNiagaraComponent> Trail;
        int32 GroundRay = INDEX_NONE;

        FVector PositionAt(float Age) const {
            return FMath::Lerp(Start, End, FMath::Clamp((Age - LaunchAge) / FireLaserFlightDuration, 0.f, 1.f));
        }
    };
    FFireLaserShot FireLaserShot{};
    float FireLaserAge = -1.f;
    static constexpr float BlackSunLaserCoreHeight = 460.f;
    static constexpr float BlackSunBeamGroundDepth = 40.f;
    static constexpr int32 BlackSunLaserAirRayCount = 12;
    static constexpr int32 BlackSunLaserGroundRayCount = 22;
    static constexpr int32 BlackSunLaserRayCount = BlackSunLaserAirRayCount + BlackSunLaserGroundRayCount;
    static constexpr float BlackSunLaserLaunchInterval = .085f;
    static constexpr float BlackSunLaserSalvoDuration = (BlackSunLaserRayCount-1) * BlackSunLaserLaunchInterval;
    static constexpr float BlackSunLaserFinalImpact = BlackSunLaserSalvoDuration + FireLaserFlightDuration;
    static constexpr float BlackSunLaserDarkenStart = BlackSunLaserFinalImpact + .60f;
    static constexpr float BlackSunLaserDarkenEnd = BlackSunLaserDarkenStart + SiegeStrike::SunDarkenEnd - SiegeStrike::SunDarkenStart;
    UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> BlackSunLaserCores;
    FSiegeAbilityArea BlackSunLaserArea;
    TArray<FFireLaserShot> BlackSunLaserShots;
    float BlackSunLaserAge = -1.f;
    int32 BlackSunNextAirRay = 0;
    int32 BlackSunNextGroundRay = 0;
    UPROPERTY() TArray<TObjectPtr<UNiagaraSystem>> KronexExplosionSystems;
    UPROPERTY() TObjectPtr<UNiagaraSystem> ArtilleryExplosion;
    UPROPERTY() TObjectPtr<UNiagaraSystem> ArtilleryGroundWave;
    UPROPERTY() TObjectPtr<UNiagaraSystem> VeteranArtilleryExplosion;
    UPROPERTY() TSubclassOf<AActor> ArtilleryDustClass;
    UPROPERTY() TObjectPtr<UDirectionalLightComponent> ArtilleryDustLight;
    UPROPERTY() TMap<TObjectPtr<UHeterogeneousVolumeComponent>, float> ActiveArtilleryDust;
    UPROPERTY() TObjectPtr<UNiagaraSystem> CopterFireball;
    UPROPERTY() TObjectPtr<UNiagaraSystem> CopterFireballAlternate;
    UPROPERTY() TObjectPtr<UNiagaraSystem> CopterMissileFireball;
    UPROPERTY() TArray<TObjectPtr<USoundWave>> TankDeathSounds;
    UPROPERTY() TObjectPtr<USoundWave> ArtilleryImpactSound;
    UPROPERTY() TObjectPtr<USoundWave> AirDefenseImpactSound;
    UPROPERTY() TObjectPtr<USoundWave> LaserImpactSound;
    UPROPERTY() TObjectPtr<USoundWave> VioletLaserShot;
    UPROPERTY() TObjectPtr<USoundWave> KronexBeamLoop;
    UPROPERTY() TMap<int32,TObjectPtr<UAudioComponent>> KronexBeamAudio;
    UPROPERTY() TObjectPtr<USoundWave> ElectricImpactSound;
    UPROPERTY() TObjectPtr<USoundWave> InfantryDeathSound;
    UPROPERTY() TObjectPtr<USoundWave> CopterDeathSound;
    UPROPERTY() TObjectPtr<USoundAttenuation> ExplosionSoundAttenuation;
    UPROPERTY() TObjectPtr<USoundConcurrency> ExplosionSoundConcurrency;
    UPROPERTY() TMap<int32, FSiegeTowerShotSounds> TowerShotSounds;
    UPROPERTY() TObjectPtr<USoundConcurrency> TowerShotConcurrency;
    UPROPERTY() TObjectPtr<USoundConcurrency> MachineGunShotConcurrency;
    int32 NextTankDeathSound = 0;
    UPROPERTY() TMap<TObjectPtr<UNiagaraComponent>, FTimerHandle> ActiveCombatExplosions;
    FRandomStream TankExplosionRandom;
    FRandomStream CopterExplosionRandom;
    FRandomStream PulseImpactRandom;
    void CreateWeather();
    void CreatePuddles(const TArray<float>& Columns,const TArray<float>& Rows,const TArray<FVector>& Surface);
    void UpdateWeather(float DeltaSeconds);
    void ApplyWeather(double NewRainAmount, double NewSurfaceWetness);
    static constexpr double RainBuildUpSeconds = 30.0;
    static constexpr double SurfaceSoakSeconds = 40.0;
    friend void SiegeVerifyMenuUI(ASiegeGameMode& Game);
    UPROPERTY() TObjectPtr<UDirectionalLightComponent> WeatherSun;
    UPROPERTY() TObjectPtr<USkyLightComponent> WeatherSky;
    UPROPERTY() TObjectPtr<UExponentialHeightFogComponent> WeatherFog;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> RainMesh;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> RainMaterial;
    UPROPERTY() TArray<TObjectPtr<UAudioComponent>> RainAudioLayers;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> PuddleMesh;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> PuddleMaterial;
    double WeatherCycleElapsed = 0.0;
    double RainAmount = 0.0;
    double SurfaceWetness = 0.0;
    void CreateTower(int32 Index);
    void CreateTower(FSiegePad& Pad);
    static const TCHAR* TowerModelId(int32 Kind);
    void LoadTowerModels();
    void CreateTowerMaterials(UMaterialInterface* GrayParent, UMaterialInterface* BlueParent);
    UMaterialInstanceDynamic* TowerMaterial(const FSiegePad& Pad) const;
    FVector TowerMuzzle(const FSiegePad& Pad, int32 Index) const;
    static constexpr double TowerTurnRate=240.; // Degrees per simulation second.
    bool TurnTower(FSiegePad& Pad,const FVector& Target,float Dt,double TurnRate=TowerTurnRate);
    bool TurnTowerBarrel(FSiegePad& Pad,const FRotator& Desired,float Dt);
    FVector AimTowerBarrel(FSiegePad& Pad,int32 MuzzleIndex,const FVector& Target);
    FRotator TowerBarrelRotation(const FSiegePad& Pad,int32 MuzzleIndex,const FVector& Target) const;
    void FirePulseTower(FSiegePad& Pad,const FVector& Destination,float Dt);
    void ApplyTowerBarrelAim(const FSiegePad& Pad) const;
    static FVector TowerShotDirection(int32 Kind,const FVector& Origin,const FVector& Target,float Progress=0.f);
    void Simulate(float Dt);
    void UpdateCrowd();
    int32 FindTowerTarget(const FSiegePad& Pad,bool InfantryOnly=false) const;
    FVector TowerAimPoint(FSiegePad& Pad,const FSiegeOrc& Enemy) const;
    void UpdateTowers(float Dt);
    void FireVerificationTowers(float Dt);
    void UpdateTowerHealth(float Dt);
    void ApplyEnemyDamage(int32 Index,float Amount,ESiegeDamageType Type,int32 SourceTowerId=0);
    void UpdateAbilities();
    void ImpactAbility(const FSiegeAbilityArea& Area,int32 Impact);
    void ApplySunBlastDamage(const FSiegeAbilityArea& Area,FVector2D Center,float Radius,float PowerScale);
    FVector SunRayContact(FVector2D Center,int32 Ray) const;
    FVector SunRayContact(FVector Origin,FVector2D Target) const;
    void PrimeStrikeMaterials();
    void DrawStrikeEffects();
    float ShieldDamageMultiplier(const FSiegePad& Pad) const;
    bool EnemiesStopped() const {return AbilityProgress.TimeStopUntil>GameTime;}
    void VerifyAbilities(TFunctionRef<void(const TCHAR*,bool)> Check);
    void ReviewAbilities();
    bool Repair(int32 Pad);
    void ClearTower(int32 Pad);
    ESiegeTowerCommand TowerCommand=ESiegeTowerCommand::None;
    double TowerCommandStart=0.;
    static constexpr float FlameEmissionTime = .26f;
    FVector FlamethrowerEnd(const FSiegePad& Pad) const;
    void FireFlamethrower(const FSiegePad& Pad,const FVector& Muzzle);
    void DrawFlamethrowers();
    void UpdateSustainedLaser(FSiegeEffect& Effect,int32 Target,float Dt);
    void UpdateTankHeadlights();
    void UpdateWeaponFX(float Dt);
    void LoadNativeWeapons();
    void AdvanceNativeWeapon(UParticleSystemComponent& Component,float Dt);
    void RenderNativeWeapon(FSiegeEffect& Effect,FVector At,FQuat Rotation,bool Muzzle=false);
    void FinishNativeWeapons();
    void CreateCombatMeshes();
    void VerifyCombat(TFunctionRef<void(const TCHAR*,bool)> Check);
    void ReviewCombat();
    void ReviewWeaponLighting();
    void VerifyVeterancy(TFunctionRef<void(const TCHAR*,bool)> Check);
    void ReviewVeterancy();
    void UpdateCamera(APlayerController& PC,float Dt);
    static FKey CameraLetterKey(const FKey& Letter,uint32 ScanCode);
    static void ReadCameraKeyboard(const APlayerController& PC,FSiegeCameraInput& Input);
    void ApplyCameraInput(const FSiegeCameraInput& Input,float Dt);
    void ClampCameraFocus();
    FVector CameraPointOnPlane(FVector2D Cursor,FIntPoint Size,double Z) const;
    void VerifyCamera(TFunctionRef<void(const TCHAR*,bool)> Check);
    void VerifyRoadExit(TFunctionRef<void(const TCHAR*,bool)> Check);
    void VerifyMenu(TFunctionRef<void(const TCHAR*,bool)> Check);
    void VerifyMissionSelection();
    void VerifyVegetationMotion();
    FVector CameraFocus{TerrainCenterX,0,0};
    FRotator CameraOrbit=FRotator::ZeroRotator;
    double CameraZoom=0;
    bool CameraDragging=false;
    FVector CameraDragAnchor=FVector::ZeroVector;
    FIntPoint CameraDragSize=FIntPoint::ZeroValue;
    void PrepareGroundCover();
    bool CanGrowAt(FVector2f Position, float Radius, float HighlandSlopeLimit = 25.f) const;
    int32 CreateMeadowTrees(TArray<FVector2f>& Positions, TArray<float>& WoodlandRadii);
    void CreateMeadowCoverage();
    void CreateGrassVolume(TConstArrayView<FColor> Coverage);
    void CheckVegetation(int32& SandOverlaps, int32& BlockedOverlaps, int32& LowlandOverlaps, int32& Trees, int32& RockVariants) const;
    FLinearColor GroundCoverAt(float X, float Y) const;
    static float SandCoverageAt(float X, float Y, const FLinearColor& Cover);
    static float OriginalSandCoverageAt(float X,float Y,const FLinearColor& Cover);
    void PrepareForestMountains();
    static FVector2f ForestMountainAt(float X,float Y);
    float ForestMountainMaxHeight=0,ForestMountainMaxSlope=0;
    void PrepareTerrainControl();
    void PrepareSandBedrock();
    static FVector2f SandBedrockAt(float X,float Y);
    static float SandRockEdgeWeight(float X,float Y);
    static float SandMountainProgressAt(float X,float Y);
    void CreateVegetation();
    UStaticMeshComponent* Piece(FName Mesh,FVector Position,FVector Scale,UMaterialInstanceDynamic* Material,FRotator Rotation=FRotator::ZeroRotator);
    float VerifyClock=0;
    bool TestMode=false,VerifyMode=false,Verified=false;
    bool StartupFenceQueued=false;
    int32 StartupStableFrames=0;
    FRenderCommandFence StartupRenderFence;
    FSiegePad PlacementGhost;
    TArray<uint8> GroundCoverCells;
    int32 EligibleCoverCells=0, DenseCoverCells=0;
    int32 ShaderCoverBefore=0, ShaderCoverAfter=0;
    int32 ExpandedRealGrassClumps=0,OpenFormerShaderCells=0;
    int32 PlainGrassSamples=0;
    float StonyGrassCoverage=0;
    FVector StonyGrassReviewFocus=FVector(2400,1200,300);
    FVector DenseStandReviewFocus=FVector(2450,1650,300);
    FVector ShrubCanopyReviewFocus=FVector(2450,1550,300);
    FVector PadReviewFocus=FVector(3600,-1650,300);
    FVector SandInlayReviewFocus=FVector(3650,-1740,300);
    FVector SandOutcropReviewFocus=FVector(3000,-1950,300);
    FVector BedrockReviewFocus=FVector(3900,-1650,300);
    FVector FarSandRockReviewFocus=FVector(6000,-3000,500);
    FVector NearSideMountainReviewFocus=FVector(3000,3000,500);
    FVector SandPebbleReviewFocus=FVector(1500,1650,300);
    FVector GreenMountainReviewFocus=FVector(5200,-3000,500);
    FVector2f BedrockZoneFractions=FVector2f::ZeroVector;
    TArray<FVector2f> SandRockSites;
    int32 ApprovedInlaySamples=0,ChangedApprovedInlaySamples=0;
    int32 AbsorbedSandInlays=0;
    int32 AddedSandOutcrops=0;
    float AddedSandOutcropMaxRise=0;
    int32 ChangedSandMountainSamples=0;
    FVector2f OriginalBedrockZoneFractions=FVector2f::ZeroVector;
    float SandMountainMaxSlope=0;
    void CreateSandPebbles();
    UPROPERTY() TArray<TObjectPtr<UMaterialInstanceDynamic>> SandPebbleMaterials;
    TArray<float> Samples;
};

UCLASS()
class ASiegeHUD : public AHUD {
    GENERATED_BODY()
public:
    virtual void DrawHUD() override;
private:
    ASiegeGameMode* Game=nullptr;
    UPROPERTY() TObjectPtr<UFont> UIFont;
    UPROPERTY() TObjectPtr<UTexture2D> RepairIconTexture;
    UPROPERTY() TObjectPtr<UTexture2D> SellIconTexture;
    UPROPERTY() TObjectPtr<UTexture2D> AbilityPlusTexture;
    float Scale=1;
    bool WasClick=false;
    FVector2D Mouse;
    void Text(const FString& Value,float X,float Y,float Size,FLinearColor Color,bool Center=false,bool Bold=false);
    void Rect(float X,float Y,float W,float H,FLinearColor Color);
    void Frame(float X,float Y,float W,float H,FLinearColor Accent,float Opacity=.9f);
    void ControlSurface(float X,float Y,float W,float H,FLinearColor Accent,bool Hover,bool Active,bool Enabled=true);
    void CommandTileSurface(const FBox2D& Bounds,bool Hover,bool Active);
    void Meter(float X,float Y,float W,float H,float Fraction,FLinearColor Fill);
    void ResourceBar();
    void VeteranMarkers();
    void TowerStatusBars();
    void EnemyStatus(float Height,bool InspectHoveredEnemy);
    void DrawCombatIcon(int32 Index,FVector2D Center,float Size);
    void TowerCommandCursor(int32 HoverPad);
    void CommandIcon(ESiegeTowerCommand Command,const FVector2D& Center,float Size,FLinearColor Ink);
    void AbilityPlus(const FVector2D& Center,float Size,FLinearColor Ink);
    void AbilityPortrait(ESiegeAbility Ability,const FBox2D& Bounds,float Dim,bool Highlight=false,bool FitFrame=false);
    bool HandleAbilityInput(const SiegeHUDStyle::FEdgeDocks& Docks,bool PointerInWorld,FVector2D Screen);
    void AbilityDock(const SiegeHUDStyle::FEdgeDocks& Docks);
    void AbilityMenu(const SiegeHUDStyle::FEdgeDocks& Docks);
    void AbilityWorldEffects(bool PointerInWorld,FVector2D Screen);
    void DrawAbilityArea(FVector2D Center,float Radius,FLinearColor Color,float Fill);
    void EscapeMenu(float Height);
    void FrontEndMenu(float Height);
    bool MenuButton(const FString& Label,float X,float Y,float Width,float Height,bool Danger=false,bool Enabled=true,bool Selected=false);
    bool Button(const FString& Label,float X,float Y,float W,float H,bool Active=false);
    void DrawTowerRange(FVector Position,float Radius,float Opacity);
};
