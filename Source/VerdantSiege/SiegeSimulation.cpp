#include "SiegeWorld.h"
#include "SiegeMissionLoading.h"
#include "SiegeVehicleRender.h"
#include "SiegeHUDStyle.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Particles/ParticleSystemComponent.h"
#include "ConvexVolume.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "UnrealClient.h"
#include "Async/ParallelFor.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/PlatformTime.h"
#include "HAL/IConsoleManager.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif
#if WITH_EDITOR
#include "ShaderCompiler.h"
#include "AssetCompilingManager.h"
#endif

namespace {
constexpr float InfantrySpriteScale = .96f;
constexpr int32 KillRewardByKind[] = {50, 400, 250, 0, 1200}; // Kind 3 is reserved for old saves.
constexpr int32 MaxCombatNumbers = 130;
constexpr float InfantryRewardWindow = .35f;
constexpr double InfantryRewardRadius = 400.0;
constexpr float OpeningPreparationTime=10.f;

struct FConvoySlot {
    float X,Y;
};

constexpr float ConvoySpacing=480.f;
constexpr float OpeningInfantrySpacing=360.f;
constexpr float FirstConvoySpacing=330.f;
constexpr float ConvoySpacingPerExtraUnit=12.f;
constexpr float CombinedConvoySpacing=400.f;
constexpr float CombinedConvoySpacingStep=35.f;
constexpr float ConvoyAircraftOffset=90.f;
constexpr float KronexRearOffset=235.f;
constexpr int32 ConvoyTankSlots=2;
constexpr float TankInfantryClearanceX=36.f*ASiegeGameMode::TankScale+37.5f;
constexpr float TankInfantryClearanceY=16.f*ASiegeGameMode::TankScale+32.f;
constexpr FConvoySlot ConvoySlots[]={
    {0,-200},{-18,200},
    {10,-76},{-25,78},{21,-23},{-18,25},{-58,-17},{-88,24},
    {-132,-89},{-150,93},{-187,-153},{-219,-106},{-181,145},{-236,160},
    {-244,-19},{-277,69},{-285,-131},{-320,109},
};

int32 LegacyWaveUnitKind(int32 Spawned) {
    const int32 Slot=Spawned%24;
    return Slot==8||Slot==20?2:Slot==15?1:0;
}
}
void SiegeVerifyMenuUI(ASiegeGameMode& Game);

ASiegeGameMode::ASiegeGameMode() {
    PrimaryActorTick.bCanEverTick=true;HUDClass=ASiegeHUD::StaticClass();DefaultPawnClass=nullptr;
    Crowd=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Horde"));
    Crowd->SetCollisionEnabled(ECollisionEnabled::NoCollision);Crowd->SetCastShadow(false);Crowd->NumCustomDataFloats=4;
    Crowd->SetLightingChannels(true,false,true);
    Crowd->SetMobility(EComponentMobility::Movable);
    Crowd->SetHasPerInstancePrevTransforms(true);
    Crowd->SetRemoveSwap();
    Corpses=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Corpses"));
    Corpses->SetCollisionEnabled(ECollisionEnabled::NoCollision);Corpses->SetCastShadow(false);Corpses->NumCustomDataFloats=2;
    Corpses->SetRemoveSwap();
    WeaponFX=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("SourceWeaponEffects"));WeaponFX->SetCollisionEnabled(ECollisionEnabled::NoCollision);WeaponFX->SetCastShadow(false);WeaponFX->NumCustomDataFloats=2;
    MuzzleFX=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("TechFrontMuzzleEffects"));
    LaserMuzzleFX=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("LaserMuzzleEffects"));
    LaserImpactFX=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("LaserImpactEffects"));
    for (auto* Layer : {MuzzleFX.Get(), LaserMuzzleFX.Get(), LaserImpactFX.Get()}) {
        Layer->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Layer->SetCanEverAffectNavigation(false);
        Layer->SetCastShadow(false);
        Layer->NumCustomDataFloats=3;
    }
    ProjectileCores=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("SolidProjectileCores"));ProjectileCores->SetCollisionEnabled(ECollisionEnabled::NoCollision);ProjectileCores->SetCastShadow(false);ProjectileCores->NumCustomDataFloats=1;
    NativeTracers=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("NewTracerProjectiles"));NativeTracers->SetCollisionEnabled(ECollisionEnabled::NoCollision);NativeTracers->SetCastShadow(false);
    HellcoreProjectiles=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("HellcoreProjectiles"));
    HellcoreProjectiles->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    HellcoreProjectiles->SetCanEverAffectNavigation(false);
    HellcoreProjectiles->SetCastShadow(false);
    CombatSmoke=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("CombatSmoke"));CombatSmoke->NumCustomDataFloats=2;
    TankDamageFire=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("TankDamageFire"));
    TankDamageSmoke=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("TankDamageSmoke"));
    InfantryBurnFire=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("InfantryBurnFire"));
    FlamethrowerFire=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("FlamethrowerFire"));
    FlamethrowerSmoke=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("FlamethrowerSmoke"));
    for (auto* Layer : {TankDamageFire.Get(), TankDamageSmoke.Get(), FlamethrowerFire.Get(), FlamethrowerSmoke.Get(), InfantryBurnFire.Get()}) {
        Layer->NumCustomDataFloats=2;
        Layer->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Layer->SetCanEverAffectNavigation(false);
        Layer->SetCastShadow(false);
    }
    TankDamageSmoke->SetTranslucentSortPriority(1);
    MissileWakeMesh=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("EDFMissileWake"));
    ArtilleryWaveMesh=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("ArtilleryPressureWaves"));
    StrikeVisuals=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("SupportStrikeEffects"));
    StrikeReticle=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("SupportStrikeReticle"));
    AirTrailMesh=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("CopterAirTrail"));
    TankTrackMesh=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("TankTrackMarks"));
    TankDustMesh=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("TankTrackDust"));
    for(auto* Mesh : {MissileWakeMesh.Get(),ArtilleryWaveMesh.Get(),StrikeVisuals.Get(),StrikeReticle.Get(),
                      AirTrailMesh.Get(),TankTrackMesh.Get(),TankDustMesh.Get()}) {
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetCanEverAffectNavigation(false);
        Mesh->SetCastShadow(false);
    }
    TankTrackMesh->SetTranslucentSortPriority(-1);
    StrikeReticle->SetTranslucentSortPriority(2);
    ShieldDome=CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ProtectiveFieldDome"));
    ShieldDome->SetMobility(EComponentMobility::Movable);
    ShieldDome->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ShieldDome->SetCanEverAffectNavigation(false);
    ShieldDome->SetCastShadow(false);
    ShieldDome->SetVisibility(false);
    StrikeBombers=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("VirexSupportBombers"));
    StrikeBombs=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("VirexAircraftBombs"));
    for(auto* Part:{StrikeBombers.Get(),StrikeBombs.Get()}) {
        Part->SetMobility(EComponentMobility::Movable);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCanEverAffectNavigation(false);
    }
    SiegeVehicleRender::Configure(*StrikeBombers,SiegeVehicleRender::ArmorMotionIndex);
    StrikeBombs->SetCastShadow(false);
    TankBodies=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("HunterTanks"));
    TankBodies->SetLightingChannels(true,false,true);
    HunterRoadWheels=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("HunterRoadWheels"));
    HunterSprockets=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("HunterSprockets"));
    TankLensGlows=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("HunterLensGlows"));
    TankLensGlows->SetCastShadow(false);
    HunterWrecks=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("HunterWrecks"));
    HunterWrecks->SetLightingChannels(true,false,true);
    HunterWrecks->NumCustomDataFloats=1;
    Copters=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("AirborneCopters"));
    CopterUpperRotors=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("CopterUpperRotors"));
    CopterLowerRotors=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("CopterLowerRotors"));
    for(auto* Part : {TankBodies.Get(),HunterRoadWheels.Get(),HunterSprockets.Get(),Copters.Get(),
                     CopterUpperRotors.Get(),CopterLowerRotors.Get()}) {
        Part->SetLightingChannels(true,false,true);
        SiegeVehicleRender::Configure(*Part,SiegeVehicleRender::ArmorMotionIndex);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCanEverAffectNavigation(false);
    }
    Missiles=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("EDFAAMissiles"));
    for(auto* C:{CombatSmoke.Get(),TankBodies.Get(),TankLensGlows.Get(),HunterWrecks.Get(),Missiles.Get()}){C->SetCollisionEnabled(ECollisionEnabled::NoCollision);C->SetCanEverAffectNavigation(false);}
    CombatSmoke->SetCastShadow(false);Missiles->SetCastShadow(false);
}

void ASiegeGameMode::InitGame(const FString& MapName,const FString& Options,FString& ErrorMessage) {
    Super::InitGame(MapName,Options,ErrorMessage);
    const TCHAR* CommandLine=FCommandLine::Get();
    int32 LaunchMission=0;
    FParse::Value(CommandLine,TEXT("SiegeMission="),LaunchMission);
    const int32 Requested=UGameplayStatics::GetIntOption(Options,TEXT("SiegeMission"),LaunchMission);
    const bool MissionRequested=IsAvailableMission(Requested);
    Mission=MissionRequested?Requested:1;
    StartupSaveSlot=UGameplayStatics::GetIntOption(Options,TEXT("SiegeLoad"),INDEX_NONE);
    if(Mission!=1) {
        NX=FMath::CeilToInt(MissionLength()/Grid);
        NavHalfWidth=IsDesertMission()?1675.f*DesertWidthScale+DesertOutsideShift:FirstNavHalfWidth*2.f+200.f;
        NY=FMath::RoundToInt(2.f*NavHalfWidth/Grid);
        CameraFocus=IsDesertMission()?FVector(MissionLength()*.5f,-145.*DesertWidthScale,100.):
            FVector(MissionLength()*.5f,-510.,110.);
    }
    const bool Review=FParse::Param(CommandLine,TEXT("SiegeVerify"))||FParse::Param(CommandLine,TEXT("SiegeReview"))||
        FParse::Param(CommandLine,TEXT("SiegeVegetationMotion"))||FParse::Param(CommandLine,TEXT("SiegeCombatReview"))||
        FParse::Param(CommandLine,TEXT("SiegeLightReview"))||FParse::Param(CommandLine,TEXT("SiegeVeteranReview"))||
        FParse::Param(CommandLine,TEXT("SiegeMenuReview"))||FParse::Param(CommandLine,TEXT("SiegeAbilityReview"))||
        FParse::Param(CommandLine,TEXT("SiegeStress"))||FCString::Strifind(CommandLine,TEXT("-SiegeStartupScreenshot="));
    ChooseMissionAtStartup=!MissionRequested&&!Review;
    if(ChooseMissionAtStartup) {
        MenuOpen=true;
        MenuScreen=MainMenu;
    }
}

void ASiegeGameMode::BeginPlay() {
    Super::BeginPlay();
    auto* PC=GetWorld()->GetFirstPlayerController();
    PC->bShowMouseCursor=true;
    AddTickPrerequisiteActor(PC);
    FInputModeGameAndUI Input;Input.SetHideCursorDuringCapture(false);PC->SetInputMode(Input);
    if(auto* Viewport=GetWorld()->GetGameViewport()) Viewport->SetMouseCaptureMode(EMouseCaptureMode::CaptureDuringMouseDown);
    if(ChooseMissionAtStartup) {
        ReadyToPlay=true;
        UE_LOG(LogTemp,Display,TEXT("Verdant Siege main menu ready before loading a mission."));
        return;
    }
    using SiegeMissionLoading::EStage;
    SiegeMissionLoading::SetTravelStage(EStage::Assets);
    // Stabilize subpixel terrain and vegetation during camera movement.
    // Apply these settings after user scalability settings.
    for(auto Setting:{TPair<const TCHAR*,float>(TEXT("r.AntiAliasingMethod"),AAM_TSR),
        {TEXT("r.TSR.History.ScreenPercentage"),200},
        {TEXT("r.Tonemapper.Sharpen"),.2f},
        {TEXT("r.Velocity.EnableVertexDeformation"),1},
        {TEXT("r.ScreenPercentage"),100},{TEXT("r.SecondaryScreenPercentage.GameViewport"),100},
        {TEXT("r.DynamicRes.OperationMode"),0},{TEXT("r.MaxAnisotropy"),16},
        {TEXT("r.MotionBlurQuality"),0},{TEXT("r.DepthOfFieldQuality"),0},
        {TEXT("r.SceneColorFringeQuality"),0},{TEXT("r.VolumetricFog"),1},
        {TEXT("r.VolumetricFog.GridPixelSize"),12},{TEXT("r.VolumetricFog.GridSizeZ"),96},
        {TEXT("r.VolumetricFog.TemporalReprojection"),0},{TEXT("r.LocalFogVolume.RenderIntoVolumetricFog"),1},
        {TEXT("r.LocalFogVolume.TileMaxInstanceCount"),64},{TEXT("r.LocalFogVolume.GlobalStartDistance"),10}}) {
        if(auto* Variable=IConsoleManager::Get().FindConsoleVariable(Setting.Key))Variable->Set(Setting.Value,ECVF_SetByCode);
    }
    SetActorHiddenInGame(false);
    auto* Plane=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Plane.Plane"));Crowd->SetStaticMesh(Plane);Corpses->SetStaticMesh(Plane);WeaponFX->SetStaticMesh(Plane);CombatSmoke->SetStaticMesh(Plane);
    MuzzleFX->SetStaticMesh(Plane);
    LaserMuzzleFX->SetStaticMesh(Plane);
    LaserImpactFX->SetStaticMesh(Plane);
    for (auto* Layer : {TankDamageFire.Get(), TankDamageSmoke.Get(), FlamethrowerFire.Get(), FlamethrowerSmoke.Get(), InfantryBurnFire.Get()}) {
        Layer->SetStaticMesh(Plane);
    }
    TankLensGlows->SetStaticMesh(Plane);
    CreateMaterials();CreateCombatMeshes();LoadNativeWeapons();LoadCombatExplosions();
    SiegeMissionLoading::SetTravelStage(EStage::Terrain);
    CreateTerrain();CreateScenery();
    if(!IsDesertMission())CreateVegetation();
    if(Mission==1)CreateSandPebbles();
    SiegeMissionLoading::SetTravelStage(EStage::World);
    RebuildNavigation();
    CreateWeather();
    auto* View=GetWorld()->SpawnActor<AActor>();Camera=NewObject<UCameraComponent>(View);View->SetRootComponent(Camera);Camera->RegisterComponent();
    Camera->ProjectionMode=ECameraProjectionMode::Perspective;Camera->FieldOfView=IsDesertMission()?52.f:47.f;Camera->bConstrainAspectRatio=false;
    Camera->bOverrideAspectRatioAxisConstraint=true;Camera->SetAspectRatioAxisConstraint(AspectRatio_MaintainXFOV);
    const FVector Eye=IsDesertMission()?CameraFocus+FVector(1490,5460,7175):
        IsPassMission()?CameraFocus+FVector(875,4650,7550):FVector(3150,4000,5700);
    const FVector Offset=Eye-CameraFocus;
    CameraOrbit=Offset.Rotation();
    CameraZoom=Offset.Size();
    Camera->SetWorldLocationAndRotation(Eye,(-Offset).Rotation());
    Camera->PostProcessSettings.bOverride_AutoExposureMethod=true;Camera->PostProcessSettings.AutoExposureMethod=EAutoExposureMethod::AEM_Manual;
    Camera->PostProcessSettings.bOverride_AutoExposureBias=true;Camera->PostProcessSettings.AutoExposureBias=0;
    Camera->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure=true;Camera->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure=false;
    Camera->PostProcessSettings.bOverride_VignetteIntensity=true;Camera->PostProcessSettings.VignetteIntensity=.18f;
    Camera->PostProcessSettings.bOverride_BloomIntensity=true;Camera->PostProcessSettings.BloomIntensity=.65f;
    Camera->PostProcessSettings.bOverride_BloomThreshold=true;Camera->PostProcessSettings.BloomThreshold=1.5f;
    Camera->PostProcessSettings.bOverride_MotionBlurAmount=true;Camera->PostProcessSettings.MotionBlurAmount=0;
    Camera->PostProcessSettings.bOverride_DepthOfFieldScale=true;Camera->PostProcessSettings.DepthOfFieldScale=0;
    Camera->PostProcessSettings.bOverride_SceneFringeIntensity=true;Camera->PostProcessSettings.SceneFringeIntensity=0;
    Camera->PostProcessSettings.bOverride_AmbientOcclusionIntensity=true;Camera->PostProcessSettings.AmbientOcclusionIntensity=.8f;
    Camera->PostProcessSettings.bOverride_AmbientOcclusionRadius=true;Camera->PostProcessSettings.AmbientOcclusionRadius=95;
    PC->SetViewTarget(View);
    PrimeStrikeMaterials();
#if WITH_EDITOR
    // Draw the shared shot materials in view so the first preview has all three layers.
    const FVector ShotWarmupPosition=WorldAt(CameraFocus.X,CameraFocus.Y,120.f);
    const FQuat ShotWarmupRotation=FRotationMatrix::MakeFromXZ(Camera->GetRightVector(),-Camera->GetForwardVector()).ToQuat();
    const FTransform ShotWarmup(ShotWarmupRotation,ShotWarmupPosition,FVector(.3));
    for(auto* Layer : {WeaponFX.Get(),MuzzleFX.Get(),CombatSmoke.Get()})Layer->AddInstance(ShotWarmup);
    // Prime the fireball, volume and mesh decal shaders while the loading screen is visible.
    for (UNiagaraSystem* System : TankExplosionSystems) {
        SpawnCombatExplosion(System, WorldAt(CameraFocus.X, CameraFocus.Y, 75.f));
    }
    SpawnArtilleryDust(WorldAt(CameraFocus.X, CameraFocus.Y, 0.f), .2f);
    SpawnGroundCrater(WorldAt(CameraFocus.X,CameraFocus.Y,0.f),57.f);
#endif
    Notice=TEXT("Выберите башню в меню, наведите на платформу и нажмите ЛКМ.");NoticeTime=9;
    VerifyMode=FParse::Param(FCommandLine::Get(),TEXT("SiegeVerify"))||FParse::Param(FCommandLine::Get(),TEXT("SiegeReview"))
        ||FParse::Param(FCommandLine::Get(),TEXT("SiegeVegetationMotion"))||FParse::Param(FCommandLine::Get(),TEXT("SiegeCombatReview"))||FParse::Param(FCommandLine::Get(),TEXT("SiegeLightReview"))||FParse::Param(FCommandLine::Get(),TEXT("SiegeVeteranReview"));
    TestMode=!VerifyMode&&!FParse::Param(FCommandLine::Get(),TEXT("SiegeMenuReview"))&&
        !FParse::Param(FCommandLine::Get(),TEXT("SiegeMissionReview"))&&!FParse::Param(FCommandLine::Get(),TEXT("SiegeAbilityReview"))
        &&FParse::Param(FCommandLine::Get(),TEXT("SiegeTest"));
    if(FParse::Param(FCommandLine::Get(),TEXT("SiegeVerify"))) {
        if(auto* Limit=IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS")))Limit->Set(0.f,ECVF_SetByCode);
    }
    if(FParse::Param(FCommandLine::Get(),TEXT("SiegeStress"))) {Stress=true;SpawnHorde(8000,true);}
    int32 ConcretePads=0;
    TInlineComponentArray<UProceduralMeshComponent*> Foundations(this);
    for(const auto* Mesh:Foundations)ConcretePads+=Mesh->ComponentHasTag(TEXT("ConcreteFoundation"))?1:0;
    UE_LOG(LogTemp,Display,TEXT("Verdant Siege ready: mission %d, %d concrete platforms, %.0f cm length and %d navigation cells."),
        Mission,ConcretePads,MissionLength(),NX*NY);
    SiegeMissionLoading::SetTravelStage(EStage::Rendering);
}

void ASiegeGameMode::HideMissionLoadingOverlay() {
    if(!MissionLoadingOverlay)return;
    if(auto* Viewport=GetWorld()->GetGameViewport())
        Viewport->RemoveViewportWidgetContent(MissionLoadingOverlay.ToSharedRef());
    MissionLoadingOverlay.Reset();
}

int32 ASiegeGameMode::Cell(FVector2f P) const {
    int32 X=FMath::Clamp(FMath::FloorToInt((P.X-MapEntranceX)/Grid),0,NX-1),Y=FMath::Clamp(FMath::FloorToInt((P.Y+NavHalfWidth)/Grid),0,NY-1);return Y*NX+X;
}

void ASiegeGameMode::RebuildNavigation() {
    Distance.Init(MAX_int32,NX*NY);Blocked.SetNum(NX*NY);Directions.Init(FVector2f(0,0),NX*NY);Heads.Init(-1,NX*NY);
    TArray<int32> Queue;Queue.Reserve(NX*NY);
    for(int32 Y=0;Y<NY;++Y)for(int32 X=0;X<NX;++X) {
        int32 I=Y*NX+X;float WX=MapEntranceX+(X+.5f)*Grid,WY=(Y+.5f)*Grid-NavHalfWidth;
        Blocked[I]=!Walkable(WX,WY,21);
        if(!Blocked[I] && X==NX-3) {Distance[I]=0;Queue.Add(I);}
    }
    // One goal field for the whole horde. No per-unit A* searches.
    const int32 DX[]={1,-1,0,0},DY[]={0,0,1,-1};
    for(int32 Q=0;Q<Queue.Num();++Q) {
        int32 I=Queue[Q],X=I%NX,Y=I/NX;
        for(int32 D=0;D<4;++D) {
            int32 XX=X+DX[D],YY=Y+DY[D];if(XX<0||XX>=NX||YY<0||YY>=NY)continue;
            int32 J=YY*NX+XX;if(Blocked[J]||Distance[J]!=MAX_int32)continue;
            Distance[J]=Distance[I]+1;Queue.Add(J);
        }
    }
    for(int32 Y=1;Y<NY-1;++Y)for(int32 X=1;X<NX-1;++X) {
        int32 I=Y*NX+X;if(Blocked[I]||Distance[I]==MAX_int32)continue;
        FVector2f V(0,0);int32 Best=Distance[I];
        for(int32 DY2=-1;DY2<=1;++DY2)for(int32 DX2=-1;DX2<=1;++DX2) {
            if(!DX2&&!DY2)continue;int32 J=(Y+DY2)*NX+X+DX2;
            if(Blocked[J] || (DX2&&DY2&&(Blocked[Y*NX+X+DX2]||Blocked[(Y+DY2)*NX+X])))continue;
            if(Distance[J]<Best){Best=Distance[J];V=FVector2f(DX2,DY2);}else if(Distance[J]==Best)V+=FVector2f(DX2,DY2);
        }
        Directions[I]=V.GetSafeNormal();
    }
}

float ASiegeGameMode::InfantryColumnSpacing() const {
    return InfantrySpacing*(IsDesertMission()?DesertWidthScale:IsPassMission()?2.f:1.f);
}

float ASiegeGameMode::InfantryFileOffset(int32 Column) const {
    return (Column-(InfantryColumns-1)*.5f)*InfantryColumnSpacing();
}

void ASiegeGameMode::SpawnHorde(int32 Count,bool AcrossMap,float InfantrySpawnAdvance,float EntryX) {
    const bool RegularWave=!Stress&&Wave>0;
    int32 InfantrySlot=0;
    const int32 First=Orcs.Num();
    FRandomStream Rng(519+TotalSpawned);
    for(int32 I=0;I<Count;++I) {
        if(Orcs.Num()>=16000)break;
        FSiegeOrc O;O.Phase=Rng.FRandRange(0,80);O.Health=60+Wave*7;O.Id=TotalSpawned+1;
        const int32 Route=IsDesertMission()?TotalSpawned%2:0;
        if(RegularWave&&LegacyWaveSpawns) {
            O.Kind=LegacyWaveUnitKind(TotalSpawned);
            O.Health=O.Kind==1?TankMaxHealth(Wave):O.Kind==2?140+Wave*22:O.Health;
        }
        if(O.Kind==0&&RegularWave&&!AcrossMap) {
            const int32 Column=IsDesertMission()?InfantryColumns/4+(InfantrySlot%InfantryColumns)/2:InfantrySlot%InfantryColumns;
            const float X=EntryX+InfantrySpawnAdvance-(InfantrySlot/InfantryColumns)*InfantrySpacing;
            O.Position={X,RoadCenter(X,Route)+InfantryFileOffset(Column)};
            ++InfantrySlot;
        } else if(O.Kind==2&&!AcrossMap) {
            // A camera move can expose a partially filled row from an old save's wave.
            const float RowX=LastCopterRowX-(LastCopterColumn==CopterColumns-1?CopterSpacing:0.f);
            if(EntryX<MapEntranceX&&LastCopterColumn!=INDEX_NONE&&RowX>EntryX&&
                (RowX>=MapEntranceX||FindHiddenRoadEntry(RowX,0.f)!=TOptional<float>(RowX)))LastCopterColumn=INDEX_NONE;
            PutCopterInFormation(O,EntryX);
        } else if(O.Kind==1&&!AcrossMap&&EntryX<MapEntranceX) {
            O.Position={EntryX,RoadCenter(EntryX,Route)};
            PutTankInLane(O,(TotalSpawned/24)%3);
        } else {
            bool FoundSpawn=false;
            for(int32 Try=0;Try<200;++Try) {
                const float X=AcrossMap?Rng.FRandRange(55,MissionLength()-300.f):MapEntranceX+Rng.FRandRange(45,110);
                const float Width=IsDesertMission()?DesertWidthScale:IsPassMission()?2.f:1.f;
                const float Spread=IsDesertMission()?DesertRoadHalfWidth-25.f:400.f*Width;
                const float Offset=AcrossMap?Rng.FRandRange(-Spread,Spread):Rng.FRandRange(-105,105)*Width;
                const float Y=AcrossMap&&!IsDesertMission()?Offset:RoadCenter(X,Route)+Offset;
                O.Position=FVector2f(X,Y);
                const int32 C=Cell(O.Position);
                FoundSpawn=!Blocked[C]&&Distance[C]!=MAX_int32&&Walkable(X,Y,21);
                if(FoundSpawn)break;
            }
            if(!FoundSpawn)continue;
            if(IsTank(O.Kind))PutTankInLane(O,(TotalSpawned/24)%3);
        }
        Orcs.Add(O);++Alive;++TotalSpawned;
    }
    RegisterSpawnedEnemies(First);
}

void ASiegeGameMode::RegisterSpawnedEnemies(int32 First) {
    TArray<FTransform> Added;
    Added.Reserve(Orcs.Num()-First);
    for(int32 I=First;I<Orcs.Num();++I) {
        const auto& O=Orcs[I];
        Added.Emplace(FRotator::ZeroRotator,WorldAt(O.Position.X,O.Position.Y,17),FVector(InfantrySpriteScale));
    }
    Crowd->AddInstances(Added,false,false);
    for(int32 I=First;I<Orcs.Num();++I)Crowd->SetCustomDataValue(I,0,Orcs[I].Phase,false);
    Crowd->MarkRenderStateDirty();
}

const ASiegeGameMode::FWaveDefinition ASiegeGameMode::TutorialWaves[TutorialWaveCount]={
    { 56,EWaveFormation::Infantry},
    { 64,EWaveFormation::Infantry},
    { 72,EWaveFormation::Infantry},
    { 74,EWaveFormation::GroundConvoy, 7, 1},
    { 78,EWaveFormation::GroundConvoy, 8, 4,470.f},
    { 80,EWaveFormation::GroundConvoy, 8, 5,440.f},
    { 85,EWaveFormation::GroundConvoy, 8, 6,410.f},
    { 90,EWaveFormation::GroundConvoy, 9, 7,420.f},
    { 98,EWaveFormation::GroundConvoy, 9, 8},
    {104,EWaveFormation::GroundConvoy, 9, 9},
    {112,EWaveFormation::GroundConvoy, 9,10},
    { 20,EWaveFormation::Tanks,ConvoyTankSlots,20,480.f},
    {120,EWaveFormation::GroundConvoy,10,11},
    {132,EWaveFormation::GroundConvoy,11,12},
    {144,EWaveFormation::GroundConvoy,12,13},
    {156,EWaveFormation::GroundConvoy,13,14},
    {169,EWaveFormation::GroundConvoy,13,15},
    {182,EWaveFormation::GroundConvoy,14,17},
    {195,EWaveFormation::GroundConvoy,15,19},
    { 38,EWaveFormation::Tanks,ConvoyTankSlots,38,320.f},
    {221,EWaveFormation::GroundConvoy,17,23},
    {234,EWaveFormation::GroundConvoy,18,26},
    {252,EWaveFormation::GroundConvoy,18,28},
    {270,EWaveFormation::GroundConvoy,18,30},
    {288,EWaveFormation::GroundConvoy,18,32},
    { 58,EWaveFormation::Tanks,ConvoyTankSlots,58,285.f},
    {324,EWaveFormation::GroundConvoy,18,36},
    {399,EWaveFormation::CombinedConvoy},
    {420,EWaveFormation::CombinedConvoy},
    {442,EWaveFormation::CombinedConvoy},
};

ASiegeGameMode::FWaveDefinition ASiegeGameMode::TutorialWaveDefinition(int32 WaveNumber,bool PreviousBalance) {
    // Let an already saved wave finish with the size and formation it started with.
    if(PreviousBalance) switch(WaveNumber) {
    case 5: return {76,EWaveFormation::GroundConvoy,7,2};
    case 6: return {80,EWaveFormation::GroundConvoy,8,3};
    case 7: return {85,EWaveFormation::GroundConvoy,8,4};
    case 8: return {90,EWaveFormation::GroundConvoy,9,5};
    case 9: return {98,EWaveFormation::GroundConvoy,9,6};
    case 10:return {104,EWaveFormation::GroundConvoy,9,7};
    case 11:return {112,EWaveFormation::GroundConvoy,9,8};
    case 12:return {117,EWaveFormation::GroundConvoy,10,9};
    case 13:return {120,EWaveFormation::GroundConvoy,10,10};
    case 14:return {132,EWaveFormation::GroundConvoy,11,11};
    case 15:return {144,EWaveFormation::GroundConvoy,12,12};
    case 16:return {156,EWaveFormation::GroundConvoy,13,13};
    case 20:return {208,EWaveFormation::GroundConvoy,16,21};
    case 26:return {306,EWaveFormation::GroundConvoy,18,34};
    }
    return TutorialWaves[WaveNumber-1];
}

int32 ASiegeGameMode::TutorialWaveSize(int32 WaveNumber,bool PreviousPlan,bool PreviousBalance) {
    if(WaveNumber<1||WaveNumber>TutorialWaveCount)return 0;
    if(!PreviousPlan)return TutorialWaveDefinition(WaveNumber,PreviousBalance).Size;
    if(WaveNumber<FirstPreviousExpandedWave)return 48+(WaveNumber-1)*8;
    if(WaveNumber<FirstPreviousAirWave)return (3+(WaveNumber-FirstPreviousExpandedWave)/2)*UE_ARRAY_COUNT(ConvoySlots);
    return (2+WaveNumber-FirstPreviousAirWave)*CopterColumns;
}

ASiegeGameMode::EWaveFormation ASiegeGameMode::WaveFormation() const {
    if(Stress||BonusTankWave||LegacyWaveSpawns||Wave<1||Wave>TutorialWaveCount)return EWaveFormation::Infantry;
    if(!PreviousWavePlan)return TutorialWaveDefinition(Wave,PreviousWaveBalance).Formation;
    if(Wave>=FirstPreviousAirWave)return EWaveFormation::Aircraft;
    return InfantryOnlyWave?EWaveFormation::Infantry:EWaveFormation::GroundConvoy;
}

ASiegeGameMode::FWaveRank ASiegeGameMode::WaveRank(EWaveFormation Formation) const {
    constexpr int32 GroundRankSize=UE_ARRAY_COUNT(ConvoySlots);
    constexpr float GroundRankDepth=-ConvoySlots[GroundRankSize-1].X+9.f;
    switch(Formation) {
    case EWaveFormation::Tanks: {
        const FWaveDefinition Plan=TutorialWaveDefinition(Wave,PreviousWaveBalance);
        return {ConvoyTankSlots,Plan.RankSpacing,-ConvoySlots[ConvoyTankSlots-1].X,InfantryMarchSpeed};
    }
    case EWaveFormation::GroundConvoy: {
        if(PreviousWavePlan)return {GroundRankSize,ConvoySpacing,GroundRankDepth,InfantryMarchSpeed};
        const FWaveDefinition Plan=TutorialWaveDefinition(Wave,PreviousWaveBalance);
        const int32 Size=Plan.GroundRankSize;
        const float DefaultSpacing=Size<InfantryColumns?FirstConvoySpacing:
            ConvoySpacing-(GroundRankSize-Size)*ConvoySpacingPerExtraUnit;
        float Depth=0.f;
        for(int32 I=0;I<Size;++I)Depth=FMath::Max(Depth,-ConvoySlots[I].X);
        return {Size,Plan.RankSpacing>0.f?Plan.RankSpacing:DefaultSpacing,Depth+9.f,InfantryMarchSpeed};
    }
    case EWaveFormation::CombinedConvoy:
        return {GroundRankSize+CopterColumns,CombinedConvoySpacing+(TutorialWaveCount-Wave)*CombinedConvoySpacingStep,
            GroundRankDepth,InfantryMarchSpeed};
    case EWaveFormation::Aircraft: return {CopterColumns,CopterSpacing,0.f,CopterSpeed};
    default: {
        const bool OpeningInfantry=Wave>=1&&Wave<=3&&!PreviousWavePlan&&!LegacyWaveSpawns;
        return {InfantryColumns,OpeningInfantry?OpeningInfantrySpacing:InfantrySpacing,0.f,InfantryMarchSpeed};
    }
    }
}

bool ASiegeGameMode::IsRoadConvoy() const {
    const EWaveFormation Formation=WaveFormation();
    return Formation==EWaveFormation::Tanks||Formation==EWaveFormation::GroundConvoy||Formation==EWaveFormation::CombinedConvoy;
}

float ASiegeGameMode::CopterFlightSpeed() const {
    return WaveFormation()==EWaveFormation::CombinedConvoy?InfantryMarchSpeed:CopterSpeed;
}

bool ASiegeGameMode::GetCameraFrustum(FConvexVolume& Frustum) const {
    int32 Width=0,Height=0;
    GetWorld()->GetFirstPlayerController()->GetViewportSize(Width,Height);
    if(Width<=0||Height<=0)return false;

    const double TanHalfX=FMath::Tan(FMath::DegreesToRadians(Camera->FieldOfView*.5));
    const double TanHalfY=TanHalfX*Height/Width;
    const FVector Forward=Camera->GetForwardVector();
    const FVector Right=Camera->GetRightVector();
    const FVector Up=Camera->GetUpVector();
    const FVector InwardNormals[]={Forward,Forward*TanHalfX+Right,Forward*TanHalfX-Right,
        Forward*TanHalfY+Up,Forward*TanHalfY-Up};
    const FVector Eye=Camera->GetComponentLocation();
    for(const FVector& Normal:InwardNormals)Frustum.Planes.Emplace(Eye,-Normal.GetSafeNormal());
    Frustum.Init();
    return true;
}

TOptional<float> ASiegeGameMode::FindHiddenRoadEntry(float StartX,float FormationDepth) const {
    FConvexVolume Frustum;
    if(!GetCameraFrustum(Frustum))return {};

    // Bound the road lanes, full models and any rows behind the entry point.
    const FVector Extent(250.+FormationDepth*.5,IsDesertMission()?1640.*DesertWidthScale+DesertOutsideShift:IsPassMission()?720.:500.,IsDesertMission()?850.:400.);
    const float TerrainCenter=IsDesertMission()?MissionLength()*.5f:TerrainCenterX;
    const float MinX=TerrainCenter-TerrainRadius+FormationDepth+250.f;
    if(StartX<MinX)return {};
    const FVector Center(StartX-FormationDepth*.5,0.,IsDesertMission()?720.:300.);
    float NearestEntry=-MAX_flt;
    for(const FPlane& Plane:Frustum.Planes) {
        const double NearestPoint=Plane.PlaneDot(Center)-FVector::DotProduct(Plane.GetNormal().GetAbs(),Extent);
        if(NearestPoint>0.)return StartX;
        if(Plane.X>=0.)continue;
        // Leave room outside the frustum for the full models on the next frame.
        const double EntryX=StartX-NearestPoint/Plane.X;
        if(EntryX>MinX)NearestEntry=FMath::Max(NearestEntry,static_cast<float>(EntryX)-25.f);
    }
    return NearestEntry>=MinX?TOptional<float>(NearestEntry):TOptional<float>();
}

bool ASiegeGameMode::HasExitedView(const FSiegeOrc& Unit,const FConvexVolume& Frustum) const {
    FVector Center=EnemyLocation(Unit);
    if(Unit.Kind==0) {
        const FVector Up=Camera->GetUpVector();
        Center=WorldAt(Unit.Position.X,Unit.Position.Y,4)+Up*42.;
        const FVector Extent=(Camera->GetRightVector().GetAbs()+Up.GetAbs())*(50.*InfantrySpriteScale);
        return !Frustum.IntersectBox(Center,Extent);
    }
    // Include the Hunter's hull and wheels, the copter's spinning rotors and Kronex's gun and stride.
    if(IsTank(Unit.Kind))return !Frustum.IntersectBox(Center,FVector(145,85,110));
    if(Unit.Kind==2)return !Frustum.IntersectBox(Center+FVector(0,0,40),FVector(80,96,44));
    return !Frustum.IntersectSphere(Center,360.f);
}

void ASiegeGameMode::SpawnWaveRank(EWaveFormation Formation,int32 Count,float RankX) {
    if(Formation==EWaveFormation::Aircraft) {
        SpawnCopterRank(Count,RankX,140+Wave*22);
        return;
    }
    if(Formation==EWaveFormation::Infantry) {
        SpawnHorde(Count,false,0.f,RankX);
        return;
    }

    const int32 First=Orcs.Num();
    const int32 RankSize=WaveRank(Formation).Size;
    const int32 GroundCount=FMath::Min(Count,static_cast<int32>(UE_ARRAY_COUNT(ConvoySlots)));
    const int32 Group=(TutorialWaveSize(Wave,PreviousWavePlan,PreviousWaveBalance)-WaveRemaining)/RankSize;
    const int32 Route=IsDesertMission()?(Group+Wave)%2:0;
    int32 RankTanks=Wave<=3?0:ConvoyTankSlots;
    if(Formation==EWaveFormation::GroundConvoy&&!PreviousWavePlan) {
        const FWaveDefinition Plan=TutorialWaveDefinition(Wave,PreviousWaveBalance);
        const int32 FullRanks=Plan.Size/RankSize;
        // Round cumulative Hunter counts to spread them across complete ranks with infantry escorts.
        const int32 Half=FullRanks/2;
        RankTanks=Count==RankSize?
            ((Group+1)*Plan.HunterCount+Half)/FullRanks-(Group*Plan.HunterCount+Half)/FullRanks:0;
    }
    const float Side=Group%2==0?1.f:-1.f;
    FRandomStream Rng(519+TotalSpawned);
    for(int32 I=0;I<GroundCount;++I) {
        FSiegeOrc O;
        O.Id=++TotalSpawned;
        O.Phase=Rng.FRandRange(0,80);
        const auto& Slot=ConvoySlots[I];
        const bool bTank=I<RankTanks;
        O.Kind=bTank?1:0;
        O.Health=bTank?TankMaxHealth(Wave):60+Wave*7;
        const float X=RankX+Slot.X+(bTank?0.f:Rng.FRandRange(-9,9));
        const float OffsetY=I<ConvoyTankSlots&&!bTank?Slot.Y*.62f:Slot.Y;
        const float LaneScale=IsPassMission()?2.f:1.f;
        const float Y=RoadCenter(X,Route)+Side*OffsetY*LaneScale+(bTank?0.f:Rng.FRandRange(-8,8));
        O.Position={X,Y};
        Orcs.Add(O);++Alive;
    }
    RegisterSpawnedEnemies(First);
    if(Count>GroundCount)SpawnCopterRank(Count-GroundCount,RankX-ConvoyAircraftOffset,140+Wave*22);
}

void ASiegeGameMode::SpawnCopterRank(int32 Count,float X,float Health) {
    const int32 First=Orcs.Num();
    FRandomStream Rng(519+TotalSpawned);
    const float FlightSpeed=CopterFlightSpeed();
    for(int32 I=0;I<Count;++I) {
        auto& Copter=Orcs.AddDefaulted_GetRef();
        Copter.Id=++TotalSpawned;
        Copter.Phase=Rng.FRandRange(0,80);
        Copter.Kind=2;
        Copter.Health=Health;
        Copter.Position={X,(I-(CopterColumns-1)*.5f)*CopterSpacing};
        Copter.Velocity={FlightSpeed,0.f};
        ++Alive;
    }
    RegisterSpawnedEnemies(First);
}

void ASiegeGameMode::SpawnTestCopters() {
    constexpr int32 Count=2*CopterColumns;
    if(Finished||Stress||Orcs.Num()+Count>16000)return;

    const TOptional<float> StartX=FindHiddenRoadEntry(RoadSpawnX,CopterSpacing);
    if(!StartX)return;
    const float Health=2.f*TowerDamage(3,1);
    SpawnCopterRank(CopterColumns,*StartX,Health);
    SpawnCopterRank(CopterColumns,*StartX-CopterSpacing,Health);
    SetPaused(false);
    Notice=FString::Printf(TEXT("Тестовый вылет: %d вертолётов EDF."),Count);
    NoticeTime=5.f;
}

void ASiegeGameMode::SpawnWaveUnits(float Dt) {
    const EWaveFormation Formation=WaveFormation();
    const FWaveRank Rank=WaveRank(Formation);
    const float Interval=Rank.Interval();
    SpawnClock+=Dt;
    if(WaveRemaining<=0||SpawnClock<Interval)return;

    const bool bKronexFinale=Wave==TutorialWaveCount&&Formation==EWaveFormation::CombinedConvoy&&!PreviousWavePlan;
    const float FormationDepth=Rank.Depth+(Dt+Interval)*Rank.Speed;
    const TOptional<float> Entry=FindHiddenRoadEntry(WaveEntryX,FormationDepth);
    if(!Entry) {
        SpawnClock=Interval;
        return;
    }
    // Keep following ranks behind the existing formation if the view opens up again.
    WaveEntryX=*Entry;
    while(WaveRemaining>0&&SpawnClock>=Interval) {
        SpawnClock-=Interval;
        // Simulate advances the entire tick, so place the rank at its scheduled time within it.
        const float Advance=(SpawnClock-Dt)*Rank.Speed;
        int32 Count=FMath::Min(WaveRemaining,Rank.Size);
        if(LegacyWaveSpawns) {
            Count=0;
            int32 Infantry=0;
            while(Count<WaveRemaining&&Infantry<InfantryColumns) {
                Infantry+=LegacyWaveUnitKind(TotalSpawned+Count)==0;
                ++Count;
            }
            SpawnHorde(Count,false,Advance,WaveEntryX);
        } else if(bKronexFinale&&WaveRemaining==1) {
            SpawnKronex(WaveEntryX+Advance-KronexRearOffset);
        } else {
            if(bKronexFinale) Count=FMath::Min(Count,WaveRemaining-1);
            SpawnWaveRank(Formation,Count,WaveEntryX+Advance);
        }
        WaveRemaining-=Count;
    }
}

void ASiegeGameMode::PutCopterInFormation(FSiegeOrc& Copter,float FirstRowX) {
    if(LastCopterColumn==INDEX_NONE) {
        LastCopterColumn=0;
        LastCopterRowX=FirstRowX;
    } else {
        LastCopterColumn=(LastCopterColumn+1)%CopterColumns;
        if(LastCopterColumn==0)LastCopterRowX-=CopterSpacing;
    }
    Copter.Position={LastCopterRowX,(LastCopterColumn-(CopterColumns-1)*.5f)*CopterSpacing};
    Copter.Velocity=FVector2f(CopterSpeed,0.f);
}

bool ASiegeGameMode::CanStartWave() const {
    return Wave<TutorialWaveCount&&!Finished&&!Stress&&!BonusTankWave&&WaveRemaining==0&&Alive==0;
}

int32 ASiegeGameMode::WavesLeft() const {
    const bool InProgress=WaveRemaining>0||(!BonusTankWave&&Alive>0);
    return FMath::Clamp(TutorialWaveCount-Wave+int32(InProgress),0,TutorialWaveCount);
}

float ASiegeGameMode::TimeUntilFirstWave() const {
    return FMath::Max(0.f,OpeningPreparationTime-SpawnClock);
}

void ASiegeGameMode::StartWave() {
    if(!CanStartWave())return;
    ++Wave;
    LegacyWaveSpawns=false;
    PreviousWavePlan=false;
    PreviousWaveBalance=false;
    InfantryOnlyWave=false;
    WaveRemaining=TutorialWaveSize(Wave);
    WaveEntryX=WaveSpawnLimitX;
    SpawnClock=WaveRank(WaveFormation()).Interval();
    Intermission=0;
    LastCopterColumn=INDEX_NONE;
    NoticeTime=0;
}

void ASiegeGameMode::UpdateWaveProgress(float Dt) {
    if(Stress||Finished)return;
    if(Lives<=0){Finished=true;return;}
    if(WaveRemaining>0||Alive>0) {
        Intermission=0;
        return;
    }
    if(BonusTankWave) {
        BonusTankWave=false;Notice=TEXT("Дополнительная волна танков завершена.");NoticeTime=5;Intermission=1;
    }
    if(Wave==0) {
        SpawnClock+=Dt;
        if(TimeUntilFirstWave()==0.f)StartWave();
        return;
    }
    if(Intermission==0){Gold+=85+Wave*15;Intermission=1;}
    if(Wave>=TutorialWaveCount){Finished=true;NoticeTime=0;return;}
    StartWave();
}

bool ASiegeGameMode::Build(int32 Pad,int32 Kind) {
    if(!Pads.IsValidIndex(Pad)||Kind<0||Kind>=TowerTypes||Pads[Pad].Kind>=0||Finished)return false;
    const int32 Cost=TowerCost(Kind);
    if(!CanAfford(Cost)){Notice=TEXT("Недостаточно долларов для этой башни.");NoticeTime=2;return false;}
    if(!UsesTestRules())Gold-=Cost;
    Pads[Pad].Kind=Kind;Pads[Pad].Level=1;Pads[Pad].Cooldown=.1f;Pads[Pad].NextShotSound=0;
    Pads[Pad].Aim=0;Pads[Pad].BarrelAim=FRotator::ZeroRotator;Pads[Pad].NextMuzzle=0;
    Pads[Pad].Health=FSiegePad::MaxHealth;Pads[Pad].Repairing=false;
    Pads[Pad].TowerId=NextTowerId++;Pads[Pad].Experience=0;CreateTower(Pad);return true;
}
void ASiegeGameMode::Upgrade(int32 Pad) {
    if(!Pads.IsValidIndex(Pad)||Finished)return;auto& P=Pads[Pad];
    if(P.Kind<0||P.Level>=MaxTowerLevel)return;const int32 Cost=UpgradeCost(P.Level);
    if(!CanAfford(Cost)){Notice=TEXT("Недостаточно долларов для улучшения.");NoticeTime=2;return;}
    if(!UsesTestRules())Gold-=Cost;
    ++P.Level;
    if(P.Kind==TracerTower&&P.Level==2)P.NextShotSound=0;
    if(P.Kind!=FortressTower)CreateTower(Pad);
    Notice=FString::Printf(TEXT("%s: улучшение %d / 3"),TowerSpec(P.Kind).Name,P.Level-1);NoticeTime=3;
}
void ASiegeGameMode::Reset() {
    CancelPlacement();
    SetTowerCommand(ESiegeTowerCommand::None);
    CancelAbilityInput();
    AbilityProgress={};
    ShieldDome->SetVisibility(false);
    StrikeVisuals->SetMeshSectionVisible(SiegeStrike::BomberFlameSection,false);
    AbilityLearnedAt=-1.;
    StopKronexBeamAudio();
    ClearCombatExplosions();
    ClearGroundCraters();
    for(auto C:NativeParticles){C->DeactivateSystem();C->ResetParticles(true);C->SetVisibility(false);}
    NativeParticleIds.Init(0,NativeParticles.Num());NativeParticlesUsed.Reset();
    Orcs.Reset();Crowd->ClearInstances();TankBodies->ClearInstances();Copters->ClearInstances();Corpses->ClearInstances();CorpseExpirations.Reset();Effects.Reset();Numbers.Reset();
    ResetKronexRender();
    BossSparkBursts.Reset();
    CorpseBurnExpirations.Reset();InfantryBurnFire->ClearInstances();
    for (auto* Part : {HunterRoadWheels.Get(), HunterSprockets.Get(), CopterUpperRotors.Get(), CopterLowerRotors.Get()})
        Part->ClearInstances();
    TankLensGlows->ClearInstances();
    MissileWakes.Reset();MissileWakeTime=0;NextMissileWakeId=0;
    ClearVehicleTrails();
    bVehicleRenderTransformsMoved=false;
    bStrikeBombersMoved=false;
    LastStrikeRenderTime.Reset();
    UpdateVehicleDetail();
    HunterWrecks->ClearInstances();
    for(const auto& Mesh:KronexWreckMeshes) Mesh->ClearInstances();
    TankWrecks.Reset();
    TankBurnSmoke.Reset();
    TankDamageFire->ClearInstances();
    TankDamageSmoke->ClearInstances();
    UpdateWeaponFX(0);BonusTankWave=LegacyWaveSpawns=PreviousWavePlan=PreviousWaveBalance=InfantryOnlyWave=false;
    LastCopterColumn=INDEX_NONE;LastCopterRowX=0.f;
    WaveEntryX=WaveSpawnLimitX;
    for(int32 I=0;I<Pads.Num();++I)ClearTower(I);
    NextTowerId=1;
    WeatherCycleElapsed=0.0;
    Gold=600;Lives=MaxLives;Wave=Kills=Alive=WaveRemaining=TotalSpawned=Leaks=0;Finished=Stress=Paused=MenuOpen=false;Speed=1;Selected=-1;SpawnClock=Intermission=0;
}
void ASiegeGameMode::SetSpeed(){const float PreviousSpeed=Speed;Speed=Speed==1?2:Speed==2?3:1;UpdateCombatExplosionClock(PreviousSpeed);}

void ASiegeGameMode::AddCombatNumber(FVector Position,int32 Damage,int32 Reward,bool GroupInfantryReward,float DamageMultiplier) {
    if(Reward==0&&Numbers.Num()==MaxCombatNumbers)return;
    if(Reward>0&&GroupInfantryReward) {
        FSiegeNumber* Group=nullptr;
        double NearestDistanceSquared=FMath::Square(InfantryRewardRadius);
        for(FSiegeNumber& Number:Numbers) {
            if(!Number.InfantryRewardBounds.IsValid||Number.Age>=InfantryRewardWindow)continue;
            const double DistanceSquared=FVector::DistSquared2D(Position,Number.Position);
            if(DistanceSquared<NearestDistanceSquared) {
                NearestDistanceSquared=DistanceSquared;
                Group=&Number;
            }
        }
        if(Group) {
            Group->Reward+=Reward;
            Group->InfantryRewardBounds+=Position;
            Reward=0;
        }
    }
    if(Damage<=0&&Reward<=0)return;
    if(Reward>0&&Numbers.Num()==MaxCombatNumbers) {
        const int32 DamageOnly=Numbers.IndexOfByPredicate([](const FSiegeNumber& Number){return Number.Reward==0;});
        Numbers.RemoveAt(DamageOnly==INDEX_NONE?0:DamageOnly,1,EAllowShrinking::No);
    }
    if(Numbers.Num()==MaxCombatNumbers)return;
    FSiegeNumber& Number=Numbers.Add_GetRef({Position,Damage,Reward,DamageMultiplier});
    if(Reward>0&&GroupInfantryReward)Number.InfantryRewardBounds+=Position;
}

void ASiegeGameMode::Damage(int32 I,float Amount,int32 Kind,int32 SourceTowerId) {
    if(!Orcs.IsValidIndex(I)||Amount<=0.f)return;
    auto& O=Orcs[I];
    if(!O.Alive||!CanTarget(Kind,O.Kind))return;
    if(IsDesertMission()&&SourceTowerId>0) {
        const auto* Source=Pads.FindByPredicate([SourceTowerId](const FSiegePad& Pad){return Pad.TowerId==SourceTowerId;});
        if(Source&&!TowerCanReachRoute(*Source,O))return;
    }
    if(O.Kind==0&&Kind==FlamethrowerTower)O.BurnUntil=GameTime+InfantryBurnSeconds;
    ApplyEnemyDamage(I,Amount,TowerSpec(Kind).DamageType,SourceTowerId);
}

void ASiegeGameMode::ApplyEnemyDamage(int32 I,float Amount,ESiegeDamageType DamageType,int32 SourceTowerId) {
    auto& O=Orcs[I];
    const ESiegeArmorType ArmorType=O.ArmorType();
    const float Multiplier=DamageMultiplier(DamageType,ArmorType);
    Amount*=Multiplier;
    const float PreviousHealth=O.Health;
    int32 Actual=FMath::Min(FMath::CeilToInt(O.Health),FMath::RoundToInt(Amount));O.Health-=Amount;
    if(O.Kind==FSiegeOrc::KronexKind&&O.Health>0.f)OnKronexDamaged(O,PreviousHealth);
    const bool bKilled=O.Health<=0;
    if(!bKilled&&DamageType==ESiegeDamageType::Electric&&ArmorType==ESiegeArmorType::Experimental&&GameTime>=O.NextStunTime) {
        if(++O.TeslaCharge==FSiegeOrc::TeslaHitsToStun) {
            O.TeslaCharge=0;
            O.NextStunTime=GameTime+FSiegeOrc::StunInterval;
            O.Velocity=FVector2f::ZeroVector;
        }
    }
    int32 Reward=bKilled?KillRewardByKind[O.Kind]:0;
    if(Reward>0&&AbilityProgress.Find(ESiegeAbility::Bounty))Reward+=Reward/5;
    AddCombatNumber(EnemyLocation(O)+FVector(0,0,20),Actual,Reward,O.Kind==0,Multiplier);
    if(bKilled) {
        O.Alive=false;--Alive;++Kills;Gold+=Reward;
        if(SourceTowerId>0)for(auto& P:Pads)if(P.Kind>=0&&P.TowerId==SourceTowerId) {
            const bool WasVeteran=IsVeteran(P);
            P.Experience=FMath::Min(P.Experience+1,VeteranKills);
            if(!WasVeteran&&P.Experience%KillsPerBar==0)P.RankAnimationStart=GetWorld()->GetRealTimeSeconds();
            if(!WasVeteran&&IsVeteran(P)) {
                if(P.Kind==TeslaTower)for(auto* Part:P.Parts)Part->SetMaterial(0,TowerMaterial(P));
                if(P.Kind==FortressTower)P.Barrel->SetMaterialByName(TEXT("FortressAccent"),VeteranFortressMaterial);
                Notice=FString::Printf(TEXT("%s — ВЕТЕРАН: урон +30%%"),TowerSpec(P.Kind).Name);NoticeTime=3;
            }
            break;
        }
        if(O.Kind==0) {
            FTransform T(FRotator(0,O.Phase*71,0),WorldAt(O.Position.X,O.Position.Y,15),FVector(InfantrySpriteScale));
            const int32 Instance=Corpses->AddInstance(T);
            Corpses->SetCustomDataValue(Instance,0,1.f);
            const bool bScorched=O.BurnUntil>GameTime;
            Corpses->SetCustomDataValue(Instance,1,bScorched?1.f:0.f);
            CorpseExpirations.Add(GameTime+CorpseLifetimeSeconds);
            CorpseBurnExpirations.Add(bScorched?GameTime+CorpseBurnSeconds:0.f);
            PlayCombatSound(InfantryDeathSound,T.GetLocation(),.3f);
        } else if(IsTank(O.Kind)) {
            AddTankWreck(O,PreviousHealth);
            SpawnTankExplosion(O);
        } else if(O.Kind==2) {
            SpawnCopterExplosion(EnemyLocation(O));
        } else if(O.Kind==FSiegeOrc::KronexKind) {
            AddTankWreck(O,PreviousHealth);
            SpawnKronexExplosion(O);
        }
    }
}

void ASiegeGameMode::Simulate(float Dt) {
    if(EnemiesStopped()){SimMilliseconds=0;return;}
    const double Start=FPlatformTime::Seconds();
    VehicleTrailTime+=Dt;
    // Aircraft added on different ticks join the same moving row.
    if(LastCopterColumn!=INDEX_NONE&&WaveRemaining>0)LastCopterRowX+=CopterSpeed*Dt;
    const bool RoadConvoy=IsRoadConvoy();
    const float FlightSpeed=CopterFlightSpeed();
    const bool InfantryFormation=!Stress&&Wave>0;
    const float RoadEnd=MissionLength();
    const float NavigationEnd=MapEntranceX+(NX-3)*Grid;
    TArray<int32,TInlineAllocator<32>> GroundTanks;
    if(!Stress)for(int32 I=0;I<Orcs.Num();++I) {
        if(Orcs[I].Alive&&IsTank(Orcs[I].Kind))GroundTanks.Add(I);
    }
    TArray<int32> Leaders;
    if(!RoadConvoy) {
        TArray<int32> TankQueues[2][3];Leaders.Init(-1,Orcs.Num());
        for(int32 I=0;I<Orcs.Num();++I)if(Orcs[I].Alive&&IsTank(Orcs[I].Kind)) {
            auto& O=Orcs[I];
            const int32 Route=GroundRouteAt(O.Position.X,O.Position.Y);
            const float Across=IsDesertMission()?O.Position.Y-RoadCenter(O.Position.X,Route):O.Position.Y;
            if(O.TankLane<0)O.TankLane=FMath::Clamp(FMath::RoundToInt(Across/TankLaneSpacing())+1,0,2);
            TankQueues[Route][O.TankLane].Add(I);
        }
        for(auto& Route:TankQueues)for(auto& Lane:Route) {
            Lane.Sort([&](int32 A,int32 B){return Orcs[A].Position.X>Orcs[B].Position.X;});
            for(int32 I=1;I<Lane.Num();++I)Leaders[Lane[I]]=Lane[I-1];
        }
    }
    if(!InfantryFormation) {
        Heads.Init(-1,NX*NY);
        for(int32 I=0;I<Orcs.Num();++I)if(Orcs[I].Alive){int32 C=Cell(Orcs[I].Position);Orcs[I].Next=Heads[C];Heads[C]=I;}
    }
    for(auto& Unit:Orcs) {
        if(!Unit.Alive||Unit.Kind!=FSiegeOrc::KronexKind)continue;
        if(Unit.StunTimeLeft(GameTime)>0.f) {
            Unit.KronexHoldingPosition=true;
            continue;
        }
        const bool bStopped=UpdateKronexAttack(Unit,Dt);
        Unit.KronexHoldingPosition=bStopped;
        Unit.KronexWalkBlend=FMath::FInterpConstantTo(Unit.KronexWalkBlend,bStopped?0.f:1.f,Dt,5.f);
        if(bStopped)Unit.Velocity=FVector2f::ZeroVector;
    }
    NextPositions.SetNumUninitialized(Orcs.Num());
    ParallelFor(Orcs.Num(),[&](int32 I){
        auto& O=Orcs[I];if(!O.Alive)return;
        const int32 Route=GroundRouteAt(O.Position.X,O.Position.Y);
        if(O.Kind==FSiegeOrc::KronexKind&&O.KronexHoldingPosition) {
            NextPositions[I]=O.Position;
            return;
        }
        // Free-moving infantry leave the navigation field along the road once they reach its goal cells.
        const bool bLeavingNavigation=!Stress&&!InfantryFormation&&O.Kind==0&&O.Position.X>=NavigationEnd;
        if((RoadConvoy&&O.Kind!=2)||O.Kind==FSiegeOrc::KronexKind||bLeavingNavigation) {
            O.Slow=FMath::Max(0.f,O.Slow-Dt);
            float EndSpeed=InfantryMarchSpeed;
            float Advance=EndSpeed*Dt;
            if(O.Kind==FSiegeOrc::KronexKind) {
                const bool bStopToScan=O.Position.X<RoadEnd&&O.KronexTowersBurned<KronexTowerLimit;
                const float Remaining=FMath::Max(.02f,static_cast<float>(O.KronexResumeDistance-O.TravelDistance));
                const float BrakingSpeed=FMath::Sqrt(2.f*FKronexBoss::MarchAcceleration*Remaining);
                const float Desired=bStopToScan?FMath::Min(InfantryMarchSpeed,FMath::Max(8.f,BrakingSpeed)):InfantryMarchSpeed;
                EndSpeed=FMath::FInterpConstantTo(O.Velocity.X,Desired,Dt,FKronexBoss::MarchAcceleration);
                Advance=(O.Velocity.X+EndSpeed)*.5f*Dt;
                if(bStopToScan)Advance=FMath::Min(Advance,Remaining);
            }
            const float X=O.Position.X+Advance;
            const FVector2f P(X,O.Position.Y+(RoadCenter(X,Route)-RoadCenter(O.Position.X,Route)));
            if(Dt>0.f) {
                O.InfantryHeading=P-O.Position;
                O.Velocity={EndSpeed,O.InfantryHeading.Y/Dt};
            }
            NextPositions[I]=P;
            return;
        }
        if(IsTank(O.Kind)) {
            // Cars keep a lane and bumper gap. No infantry wandering or
            // repulsion forces: acceleration/braking are purely longitudinal.
            const int32 Leader=Leaders[I];float Desired=96.f;
            if(Leader>=0)Desired=FMath::Clamp((Orcs[Leader].Position.X-O.Position.X-TankGap)*1.5f,0.f,96.f);
            const float V=FMath::FInterpConstantTo(FMath::Max(0.f,O.Velocity.X),Desired,Dt,Desired<O.Velocity.X?180.f:42.f);
            float X=O.Position.X+V*Dt;
            if(Leader>=0)X=FMath::Max(O.Position.X,FMath::Min(X,Orcs[Leader].Position.X-TankGap));
            const float Y=(IsDesertMission()?RoadCenter(X,Route):0.f)+(O.TankLane-1)*TankLaneSpacing();
            O.Velocity={Dt>0.f?(X-O.Position.X)/Dt:V,IsDesertMission()&&Dt>0.f?(Y-O.Position.Y)/Dt:0.f};
            NextPositions[I]=FVector2f(X,Y);return;
        }
        if(O.Kind==2) {
            O.Velocity=FVector2f(FlightSpeed,0);
            NextPositions[I]=O.Position+O.Velocity*Dt;return;
        }
        O.Slow=FMath::Max(0.f,O.Slow-Dt);
        if(InfantryFormation) {
            const float Step=InfantryMarchSpeed*Dt;
            const float X=O.Position.X+Step;
            const float Offset=O.Position.Y-RoadCenter(O.Position.X,Route);
            const int32 Column=FMath::Clamp(FMath::RoundToInt((Offset-InfantryFileOffset(0))/InfantryColumnSpacing()),0,InfantryColumns-1);
            const float Y=RoadCenter(X,Route)+FMath::FInterpConstantTo(Offset,InfantryFileOffset(Column),Dt,InfantryMarchSpeed);
            const FVector2f P(X,Y);
            if(Dt>0.f) {
                O.InfantryHeading=P-O.Position;
                O.Velocity=O.InfantryHeading/Dt;
            }
            NextPositions[I]=P;
            return;
        }
        int32 C=Cell(O.Position),X=C%NX,Y=C/NX;
        FVector2f Nav=Directions[C],Dir=Nav;
        const float Across=IsDesertMission()?O.Position.Y-RoadCenter(O.Position.X,Route):O.Position.Y;
        Dir.Y+=(FMath::Sin(O.Phase*1.77f)*250-Across)*.0008f;Dir.Normalize();
        FVector2f Separation(0,0);int32 Seen=0;
        for(int32 DY=-1;DY<=1;++DY)for(int32 DX=-1;DX<=1;++DX) {
            if(X+DX<0||X+DX>=NX||Y+DY<0||Y+DY>=NY)continue;
            int32 J=Heads[(Y+DY)*NX+X+DX];
            for(int32 N=0;J>=0 && N<18 && Seen<45;++N,J=Orcs[J].Next) {
                if(I==J||Orcs[J].Kind==2)continue;FVector2f D=O.Position-Orcs[J].Position;float D2=D.SizeSquared();
                if(D2<32*32 && D2>.1f){Separation+=D*(1/FMath::Sqrt(D2)-1/32.f);++Seen;}
            }
        }
        const float Velocity=InfantryMarchSpeed*(1+.10f*FMath::Sin(O.Phase));
        FVector2f Desired=Dir*Velocity+Separation*39;
        O.Velocity=FMath::Lerp(O.Velocity,Desired,FMath::Min(1.f,Dt*8));
        FVector2f P=O.Position+O.Velocity*Dt;
        if(!Walkable(P.X,P.Y,18)) {
            FVector2f Forward=O.Position+Nav*Velocity*Dt;
            if(Walkable(Forward.X,Forward.Y,18))P=Forward;
            else {P=O.Position;O.Velocity=FVector2f(0,0);}
        }
        const FVector2f Displacement=P-O.Position;
        if(Displacement.SizeSquared()>FMath::Square(Dt*2.f))O.InfantryHeading=Displacement;
        NextPositions[I]=P;
    });
    if(!GroundTanks.IsEmpty())for(int32 I=0;I<Orcs.Num();++I) {
        auto& Infantry=Orcs[I];
        if(!Infantry.Alive||Infantry.Kind!=0)continue;
        auto& Position=NextPositions[I];
        const float OriginalY=Position.Y;
        for(int32 Index:GroundTanks) {
            const FVector2f Tank=NextPositions[Index];
            const float DistanceX=FMath::Abs(Position.X-Tank.X);
            if(DistanceX>=TankInfantryClearanceX+(RoadConvoy?0.f:85.f))continue;
            // The road bends under both columns. Allow for its curvature within the hull length.
            const int32 Route=GroundRouteAt(Tank.X,Tank.Y);
            const float CenterY=RoadConvoy?Tank.Y+RoadCenter(Position.X,Route)-RoadCenter(Tank.X,Route):Tank.Y;
            const float Clearance=RoadConvoy?TankInfantryClearanceY+10.f:
                TankInfantryClearanceY*(1.f-FMath::SmoothStep(TankInfantryClearanceX,TankInfantryClearanceX+85.f,DistanceX));
            if(FMath::Abs(Position.Y-CenterY)<Clearance) {
                const float Side=Infantry.Position.Y<CenterY?-1.f:1.f;
                Position.Y=CenterY+Side*Clearance;
            }
        }
        if(Dt>0.f&&Position.Y!=OriginalY) {
            Infantry.InfantryHeading=Position-Infantry.Position;
            Infantry.Velocity=Infantry.InfantryHeading/Dt;
        }
    }
    const float StressLoopX=RoadEnd*(4670.f/FirstMissionLength);
    const float TerrainEnd=RoadEnd*.5f+TerrainRadius;
    FConvexVolume Frustum;
    const bool bHasFrustum=!Stress&&GetCameraFrustum(Frustum);
    for(int32 I=Orcs.Num()-1;I>=0;--I) {
        auto& O=Orcs[I];if(!O.Alive)continue;
        if(O.Kind==FSiegeOrc::KronexKind) {
            O.TravelDistance+=FVector2f::Distance(O.Position,NextPositions[I]);
        } else if(O.Kind>0) {
            O.TravelDistance+=NextPositions[I].X-O.Position.X;
            RecordVehicleTrail(O,NextPositions[I],Dt);
        }
        O.Position=NextPositions[I];
        // A camera move must never count enemies that are still on the playable part of the road.
        const bool bReachedExit=Stress?O.Position.X>StressLoopX:
            O.Position.X>=RoadEnd&&(O.Position.X>=TerrainEnd||(bHasFrustum&&HasExitedView(O,Frustum)));
        if(bReachedExit) {
            Lives=FMath::Max(0,Lives-1);
            if(UsesTestRules())Lives=MaxLives;
            if(Stress){
                const int32 Route=GroundRouteAt(O.Position.X,O.Position.Y);
                const float Across=IsDesertMission()?O.Position.Y-RoadCenter(O.Position.X,Route):O.Position.Y;
                const float Limit=IsDesertMission()?DesertRoadHalfWidth-25.f:330.f;
                O.Position={65.f,(IsDesertMission()?RoadCenter(65.f,Route):0.f)+FMath::Clamp(Across,-Limit,Limit)};
                O.LastTrailX.Reset();O.LastVehicleRenderTransform.Reset();
            }
            else {O.Alive=false;--Alive;++Leaks;}
        }
    }
    SimMilliseconds=(FPlatformTime::Seconds()-Start)*1000;
}

void ASiegeGameMode::UpdateInfantryCorpses() {
    TArray<int32> Expired;
    bool bOpacityChanged=false;
    for(int32 Index=CorpseExpirations.Num()-1;Index>=0;--Index) {
        const float Remaining=CorpseExpirations[Index]-GameTime;
        if(Remaining<=0.f) {
            Expired.Add(Index);
            continue;
        }
        const float Opacity=FMath::SmoothStep(0.f,CorpseFadeSeconds,Remaining);
        if(Corpses->PerInstanceSMCustomData[2*Index]!=Opacity) {
            Corpses->SetCustomDataValue(Index,0,Opacity);
            bOpacityChanged=true;
        }
    }
    if(!Expired.IsEmpty()) {
        // Mirror the component's descending swap removals to keep the timers aligned.
        Corpses->RemoveInstances(Expired,true);
        for(int32 Index:Expired) {
            CorpseExpirations.RemoveAtSwap(Index,1,EAllowShrinking::No);
            CorpseBurnExpirations.RemoveAtSwap(Index,1,EAllowShrinking::No);
        }
    }
    if(bOpacityChanged)Corpses->MarkRenderInstancesDirty();
}

void ASiegeGameMode::UpdateCrowd() {
    UpdateInfantryCorpses();
    // Compact dead slots between frames; GPU instances retain one index per body.
    for(int32 I=Orcs.Num()-1;I>=0;--I)if(!Orcs[I].Alive) {
        int32 Last=Orcs.Num()-1;Crowd->RemoveInstance(I);Orcs.RemoveAtSwap(I,1,EAllowShrinking::No);
        // Both CPU records and GPU instances use swap removal.
        if(I<Last) {
            Crowd->SetCustomDataValue(I,0,Orcs[I].Phase,false);
            Orcs[I].InfantrySpriteRow=INDEX_NONE;
        }
    }
    CrowdViewRotation=Camera->GetComponentQuat();
    const FQuat Billboard=FRotationMatrix::MakeFromXY(Camera->GetRightVector(),-Camera->GetUpVector()).ToQuat();
    const FVector CenterOffset=Camera->GetUpVector()*42.;
    const FVector2f CameraPosition(FVector2D(Camera->GetComponentLocation()));
    const FVector2f CameraForward(FVector2D(Camera->GetForwardVector()));
    const FVector Scale(InfantrySpriteScale);
    const float InfantryDamageHealth=(60.f+Wave*7.f)*3.f;
    const bool bRenderInfantryMotion=!Paused&&!Finished&&!MenuOpen;
    bInfantryRenderTransformsMoved=false;
    Transforms.SetNumUninitialized(Orcs.Num());
    PreviousCrowdTransforms.SetNumUninitialized(Orcs.Num());
    for(int32 I=0;I<Orcs.Num();++I) {
        auto& O=Orcs[I];
        const FVector Foot=WorldAt(O.Position.X,O.Position.Y,4);
        Transforms[I]=FTransform(Billboard,Foot+CenterOffset,O.Kind==0?Scale:FVector(.00001));
        PreviousCrowdTransforms[I]=Transforms[I];
        if(O.Kind==0) {
            if(O.InfantrySpriteRow!=INDEX_NONE)Crowd->GetInstanceTransform(I,PreviousCrowdTransforms[I]);
            const bool bMoving=bRenderInfantryMotion&&!O.Velocity.IsNearlyZero()&&
                !Transforms[I].GetLocation().Equals(PreviousCrowdTransforms[I].GetLocation());
            const float Responsiveness=bMoving?1.f:0.f;
            bInfantryRenderTransformsMoved|=bMoving;
            // The atlas starts with the rear view, then turns clockwise on screen.
            FVector2f Heading=O.InfantryHeading;
            if(Heading.IsNearlyZero())Heading=O.Velocity;
            if(Heading.IsNearlyZero())Heading=FVector2f(1,0);
            FVector2f AwayFromCamera=O.Position-CameraPosition;
            if(AwayFromCamera.IsNearlyZero())AwayFromCamera=CameraForward;
            const float Angle=FMath::Atan2(FVector2f::CrossProduct(AwayFromCamera,Heading),
                FVector2f::DotProduct(AwayFromCamera,Heading));
            const int32 Row=(FMath::RoundToInt(Angle*(4.f/PI))+8)%8;
            if(Row!=O.InfantrySpriteRow) {
                Crowd->SetCustomDataValue(I,1,Row,false);
                O.InfantrySpriteRow=Row;
            }
            const float Damage=O.BurnUntil>GameTime||O.Health*10.f<InfantryDamageHealth?1.f:0.f;
            const int32 DataStart=I*Crowd->NumCustomDataFloats;
            if(Crowd->PerInstanceSMCustomData[DataStart+2]!=Damage)
                Crowd->SetCustomDataValue(I,2,Damage,false);
            if(Crowd->PerInstanceSMCustomData[DataStart+3]!=Responsiveness)
                Crowd->SetCustomDataValue(I,3,Responsiveness,false);
        }
    }
    if(Transforms.Num())Crowd->BatchUpdateInstancesTransforms(0,Transforms,PreviousCrowdTransforms,false,true,true);
    DrawInfantryBurns(Billboard);
    RefreshCombatMeshes();
}

int32 ASiegeGameMode::FindTowerTarget(const FSiegePad& Pad,bool InfantryOnly) const {
    const FVector2f Position(Pad.Position.X,Pad.Position.Y);
    const float RangeSquared=FMath::Square(TowerRange(Pad.Kind,Pad.Level));
    int32 Target=INDEX_NONE;
    float Best=TNumericLimits<float>::Lowest();
    for(int32 I=0;I<Orcs.Num();++I) {
        const auto& O=Orcs[I];
        if(!O.Alive||!(O.Position.X>Best)||(InfantryOnly&&O.Kind!=0)||!CanTarget(Pad.Kind,O.Kind))continue;
        if(FVector2f::DistSquared(Position,O.Position)>RangeSquared||!TowerCanReachRoute(Pad,O))continue;
        Best=O.Position.X;Target=I;
    }
    return Target;
}

FVector ASiegeGameMode::TowerAimPoint(FSiegePad& Pad,const FSiegeOrc& Enemy) const {
    const float ScatterRadius=TowerSpec(Pad.Kind).ScatterRadius;
    if(ScatterRadius<=0.f)return EnemyLocation(Enemy);

    // Hold the offset while the tower is turning. Draw a new one for the next shell.
    if(!Pad.ArtilleryOffset.IsSet())Pad.ArtilleryOffset=FVector2f(FMath::RandPointInCircle(ScatterRadius));
    const FVector2f Impact=Enemy.Position+Pad.ArtilleryOffset.GetValue();
    return WorldAt(Impact.X,Impact.Y,15.f);
}

void ASiegeGameMode::AddEnergyImpact(const FSiegeEffect& Beam,float Duration,float Age) {
    if(Age>=Duration)return;
    const int32 Kind=Beam.Kind==13?
        (Beam.VeteranBeam?FSiegeEffect::VeteranElectricImpact:FSiegeEffect::ElectricImpact):
        FSiegeEffect::VioletLaserImpact+Beam.Kind-2;
    Effects.Add({Beam.B,Beam.A,Duration-Age,Duration,Kind,0,Beam.TargetId,Beam.Radius});
}

void ASiegeGameMode::FadeEnergyImpact(const FSiegeEffect& Beam,float BeamAge,float FadeAge) {
    if(BeamAge<=0.f)return;
    constexpr float Duration=FSiegeEffect::LaserImpactLifetime;
    // Start the fade with the beam's animation age and give it a fresh lifetime.
    AddEnergyImpact(Beam,BeamAge+Duration,BeamAge+FadeAge);
}

void ASiegeGameMode::UpdateSustainedLaser(FSiegeEffect& Effect,int32 Target,float Dt) {
    auto* Pad=Pads.FindByPredicate([&](const FSiegePad& P){return P.TowerId==Effect.SourceTowerId&&P.Kind==FortressTower;});
    if(!Pad){Effect.Life=0;return;}

    const FVector2f Position(Pad->Position.X,Pad->Position.Y);
    const float RangeSquared=FMath::Square(TowerRange(Pad->Kind,Pad->Level));
    const float Remaining=FMath::Max(0.f,Effect.Life-Dt);
    const int32 PreviousPulses=FMath::CeilToInt(Effect.Life/LaserPulseInterval);
    const int32 Pulses=PreviousPulses-FMath::CeilToInt(Remaining/LaserPulseInterval);
    auto AimAtTarget=[&]() {
        if(!Orcs.IsValidIndex(Target)||!Orcs[Target].Alive)
            Target=Effect.RetargetInfantry?FindTowerTarget(*Pad,true):INDEX_NONE;
        if(Target==INDEX_NONE||FVector2f::DistSquared(Position,Orcs[Target].Position)>RangeSquared||
            !TowerCanReachRoute(*Pad,Orcs[Target]))return false;
        const auto& Enemy=Orcs[Target];
        Effect.TargetId=Enemy.Id;
        Effect.B=EnemyLocation(Enemy);
        Pad->Aim=(Effect.B-Pad->Position).Rotation().Yaw;
        Pad->Head->SetWorldRotation(FRotator(0,Pad->Aim,0));
        Effect.A=AimTowerBarrel(*Pad,0,Effect.B);
        Effect.B=LaserContact(Enemy,Effect.A);
        return true;
    };

    bool HasTarget=AimAtTarget();
    for(int32 Pulse=0;HasTarget&&Pulse<Pulses;++Pulse) {
        Damage(Target,Effect.Damage/LaserPulseCount,FortressTower,Effect.SourceTowerId);
        if(!Orcs[Target].Alive&&(Remaining>0||Pulse+1<Pulses))HasTarget=AimAtTarget();
    }
    Effect.Kind=FortressBeamKind(*Pad);
    if(!HasTarget)Pad->Cooldown=FMath::Max(0.f,Pad->Cooldown-Remaining);
    Effect.Life=HasTarget?Remaining:0.f;
}

void ASiegeGameMode::UpdateTowers(float Dt) {
    constexpr double FiringFlamethrowerTurnRate=720.;
    for(auto& P:Pads) {
        if(P.Kind<0)continue;
        P.Cooldown=FMath::Max(0.f,P.Cooldown)-Dt;
        const bool SustainedLaser=P.Kind==FortressTower;
        if(SustainedLaser&&Effects.ContainsByPredicate([&P](const FSiegeEffect& Effect) {
            return Effect.SourceTowerId==P.TowerId&&Effect.IsSustainedLaser();
        }))continue; // An active beam keeps tracking its own target in UpdateSustainedLaser.
        const int32 Target=FindTowerTarget(P);
        const bool HasTarget=Target!=INDEX_NONE;
        const bool Flamethrower=P.Kind==FlamethrowerTower;
        if(!HasTarget) {
            P.ArtilleryOffset.Reset();
            if(Flamethrower&&P.Cooldown<=0)P.Cooldown=.08f;
        }
        const bool FlameActive=Flamethrower&&HasTarget&&Effects.ContainsByPredicate([&P](const FSiegeEffect& Effect) {
            return Effect.Kind==FSiegeEffect::Flamethrower&&Effect.SourceTowerId==P.TowerId&&
                Effect.MaxLife-Effect.Life<FlameEmissionTime;
        });
        const FVector Destination=HasTarget?TowerAimPoint(P,Orcs[Target]):P.Position+FVector::ForwardVector;
        const bool HeadReady=TurnTower(P,Destination,Dt,FlameActive?FiringFlamethrowerTurnRate:TowerTurnRate);
        const int32 MuzzleIndex=P.NextMuzzle;
        FRotator DesiredBarrel=HasTarget&&!Flamethrower?TowerBarrelRotation(P,MuzzleIndex,Destination):FRotator::ZeroRotator;
        if(!HeadReady)DesiredBarrel.Yaw=0.; // The head traverses while the barrel adjusts elevation.
        const bool BarrelReady=TurnTowerBarrel(P,DesiredBarrel,Dt);
        if(!HasTarget||!HeadReady||!BarrelReady||P.Cooldown>0)continue;
        if(P.Kind==PulseTower) {
            FirePulseTower(P,Destination,Dt);
            continue;
        }
        const FVector Muzzle=TowerMuzzle(P,MuzzleIndex);
        P.NextMuzzle=(P.NextMuzzle+1)%TowerModels[P.Kind].Muzzles.Num();
        if(Flamethrower) {
            // Keep the damage cadence when several render frames elapse per pulse.
            P.Cooldown=FMath::Max(0.f,P.Cooldown+TowerReload(P.Kind,P.Level));
            FireFlamethrower(P,Muzzle);
            continue;
        }
        P.Cooldown=TowerReload(P.Kind,P.Level)+(SustainedLaser?LaserDuration:0.f);
        PlayTowerShot(P,Muzzle);
        const float Amount=TowerDamage(P),Radius=TowerSpec(P.Kind).Splash;
        const int32 ShotProfile=TowerShotProfile(P);
        const int32 FXKind=SustainedLaser?FortressBeamKind(P):P.Kind==3?5:
            P.Kind==SiegeLaserTower?4:P.Kind==TeslaTower?13:ShotProfile==TracerTower?14:ShotProfile;
        const bool MachineGun=ShotProfile==GuardianTower||ShotProfile==TracerTower;
        const bool Projectile=MachineGun||P.Kind==1||P.Kind==3;
        const bool VeteranBeam=P.Kind==TeslaTower&&IsVeteran(P);
        const float Life=Projectile?FMath::Max(.08f,float(FVector::Dist(Muzzle,Destination))/(MachineGun?5200.f:P.Kind==1?1800.f:2300.f)):
            SustainedLaser?LaserDuration:P.Kind==TeslaTower?1.f:FSiegeEffect::RedLaserBeamLifetime;
        if(P.Kind==TeslaTower)Effects.RemoveAllSwap([&P](const FSiegeEffect& Effect){return Effect.Kind==13&&Effect.SourceTowerId==P.TowerId;});
        const FVector Endpoint=(FXKind>=2&&FXKind<=4)||FXKind==13?LaserContact(Orcs[Target],Muzzle):Destination;
        Effects.Add({Muzzle,Endpoint,Life,Life,FXKind,Projectile||SustainedLaser?Amount:0,Orcs[Target].Id,Radius});
        Effects.Last().SourceTowerId=P.TowerId;Effects.Last().VeteranBeam=VeteranBeam;
        Effects.Last().RetargetInfantry=SustainedLaser&&Orcs[Target].Kind==0;
        const bool bVeteranArtillery=P.Kind==1&&IsVeteran(P);
        Effects.Last().VeteranArtillery=bVeteranArtillery;
        if (P.Kind==1) {
            const float WakeLife=Life+(bVeteranArtillery?FSiegeEffect::HellcoreSmokeLifetime:FSiegeEffect::ArtillerySmokeLifetime);
            Effects.Add_GetRef({Muzzle,Destination,WakeLife,WakeLife,FSiegeEffect::ArtilleryWake,0,0,Life}).VeteranArtillery=bVeteranArtillery;
            P.ArtilleryOffset.Reset();
        }
        if(P.Kind==TeslaTower) PlayCombatSound(ElectricImpactSound,Endpoint,.75f);
        else if(!Projectile) PlayCombatSound(LaserImpactSound,Destination,.75f);
        if(Projectile) {
            if(P.Kind==3) {
                Effects.Add({Muzzle,Muzzle,.075f,.075f,6});
            } else if(P.Kind==1) {
                constexpr float Duration=FSiegeEffect::ArtilleryMuzzleSmokeDuration;
                const FVector Forward=P.Barrel->GetForwardVector();
                Effects.Add({Muzzle,Muzzle+Forward,Duration+Dt,Duration,FSiegeEffect::ArtilleryMuzzle});
            } else if(ShotProfile==TracerTower) {
                constexpr float Duration=FSiegeEffect::TracerMuzzleDuration;
                const FVector Forward=P.Barrel->GetForwardVector();
                Effects.Add({Muzzle,Muzzle+Forward,Duration+Dt,Duration,FSiegeEffect::TracerMuzzle});
            } else {
                constexpr float Duration=.27f;
                const FVector Forward=P.Barrel->GetForwardVector();
                // UpdateWeaponFX ages shots in this same tick, after they are fired.
                Effects.Add({Muzzle,Muzzle+Forward,Duration+Dt,Duration,FSiegeEffect::MachineGunMuzzle});
            }
        } else if(P.Kind==SiegeLaserTower) {
            const FVector2f Center=Orcs[Target].Position;
            AddEnergyImpact(Effects.Last(),.35f,-Dt);
            // Snapshot endpoints before damage can kill any of the victims.
            // Every secondary victim gets one visible branch and exactly one hit.
            for(int32 I=0;I<Orcs.Num();++I)if(Orcs[I].Alive&&Orcs[I].Kind!=2&&FVector2f::DistSquared(Orcs[I].Position,Center)<=FMath::Square(Radius)) {
                if(I!=Target) {
                    const FVector BranchContact=LaserContact(Orcs[I],Endpoint);
                    Effects.Add({Endpoint,BranchContact,Life,Life,4,0,Orcs[I].Id,0});
                    AddEnergyImpact(Effects.Last(),.30f,-Dt);
                }
                Damage(I,Amount,P.Kind,P.TowerId);
            }
        } else if(!SustainedLaser)Damage(Target,Amount,P.Kind,P.TowerId);
    }
}

FKey ASiegeGameMode::CameraLetterKey(const FKey& Letter,uint32 ScanCode) {
#if PLATFORM_WINDOWS
    // Resolve the physical key through the same key map as Windows Slate input.
    const uint32 VirtualKey=::MapVirtualKeyW(ScanCode,MAPVK_VSC_TO_VK_EX);
    if(VirtualKey!=0) {
        return FInputKeyManager::Get().GetKeyFromCodes(VirtualKey,::MapVirtualKeyW(VirtualKey,MAPVK_VK_TO_CHAR));
    }
#endif
    return Letter;
}

void ASiegeGameMode::ReadCameraKeyboard(const APlayerController& PC,FSiegeCameraInput& Input) {
    const bool PanRight=PC.IsInputKeyDown(EKeys::Right)||PC.IsInputKeyDown(CameraLetterKey(EKeys::D,0x20));
    const bool PanLeft=PC.IsInputKeyDown(EKeys::Left)||PC.IsInputKeyDown(CameraLetterKey(EKeys::A,0x1E));
    const bool PanUp=PC.IsInputKeyDown(EKeys::Up)||PC.IsInputKeyDown(CameraLetterKey(EKeys::W,0x11));
    const bool PanDown=PC.IsInputKeyDown(EKeys::Down)||PC.IsInputKeyDown(CameraLetterKey(EKeys::S,0x1F));
    Input.Keys=FVector2D(int32(PanRight)-int32(PanLeft),int32(PanUp)-int32(PanDown));
    const bool OrbitRight=PC.IsInputKeyDown(CameraLetterKey(EKeys::E,0x12));
    const bool OrbitLeft=PC.IsInputKeyDown(CameraLetterKey(EKeys::Q,0x10));
    Input.Orbit=int32(OrbitRight)-int32(OrbitLeft);
    Input.Tilt=int32(PC.IsInputKeyDown(EKeys::PageUp))-int32(PC.IsInputKeyDown(EKeys::PageDown));
}

void ASiegeGameMode::UpdateCamera(APlayerController& PC,float Dt) {
    if(VerifyMode) return;
    const UGameViewportClient* Client=GetWorld()->GetGameViewport();
    const FViewport* Viewport=Client?Client->Viewport:nullptr;
    if(!Viewport||!Viewport->IsForegroundWindow()) {
        CameraDragging=false;
        return;
    }

    FSiegeCameraInput Input;
    Input.Size=Viewport->GetSizeXY();
    Input.HasCursor=Client->GetMousePosition(Input.Cursor);
    Input.Dragging=Viewport->KeyState(EKeys::MiddleMouseButton);
    Input.OtherMouseButton=Viewport->KeyState(EKeys::LeftMouseButton)||Viewport->KeyState(EKeys::RightMouseButton);
    ReadCameraKeyboard(PC,Input);
    Input.Wheel=PC.GetInputAnalogKeyState(EKeys::MouseWheelAxis);
    ApplyCameraInput(Input,Dt);
}

FVector ASiegeGameMode::CameraPointOnPlane(FVector2D Cursor,FIntPoint Size,double Z) const {
    // Use the component's current transform and full pixel precision, rather
    // than last frame's camera-manager cache or captured MouseX/MouseY axes.
    const double PixelScale=2*FMath::Tan(FMath::DegreesToRadians(Camera->FieldOfView*.5))/Size.X;
    const FVector Ray=Camera->GetForwardVector()+
        Camera->GetRightVector()*((Cursor.X-Size.X*.5)*PixelScale)-
        Camera->GetUpVector()*((Cursor.Y-Size.Y*.5)*PixelScale);
    const FVector Eye=Camera->GetComponentLocation();
    return Eye+Ray*((Z-Eye.Z)/FMath::Min(-.01,Ray.Z));
}

void ASiegeGameMode::ClampCameraFocus() {
    const double Center=MissionLength()*.5;
    // Expanded maps use the same end margins and leave 4.7 m between
    // the transverse focus limit and the edge of the gameplay grid.
    const double PanX=Mission==1?900.:2470.;
    const double PanY=Mission==1?650.:NavHalfWidth-470.;
    CameraFocus.X=FMath::Clamp(CameraFocus.X,Center-PanX,Center+PanX);
    CameraFocus.Y=FMath::Clamp(CameraFocus.Y,-PanY,PanY);
}

void ASiegeGameMode::ApplyCameraInput(const FSiegeCameraInput& Input,float Dt) {
    const FIntPoint Size=Input.Size;
    if(Size.X<=0||Size.Y<=0) {CameraDragging=false;return;}
    const float Step=FMath::Clamp(Dt,0.f,.05f);
    const bool Inside=Input.HasCursor&&Input.Cursor.X>=0&&Input.Cursor.Y>=0&&Input.Cursor.X<Size.X&&Input.Cursor.Y<Size.Y;
    if(Input.Dragging&&Inside) {
        if(!CameraDragging||CameraDragSize!=Size) {
            FVector2D Ground;
            const double Z=ScreenToWorld(Input.Cursor,Ground)?Height(Ground.X,Ground.Y)+8:CameraFocus.Z;
            CameraDragAnchor=CameraPointOnPlane(Input.Cursor,Size,Z);
        } else {
            const FVector UnderCursor=CameraPointOnPlane(Input.Cursor,Size,CameraDragAnchor.Z);
            CameraFocus+=FVector(CameraDragAnchor.X-UnderCursor.X,CameraDragAnchor.Y-UnderCursor.Y,0);
        }
        CameraDragging=true;
        CameraDragSize=Size;
    } else {
        CameraDragging=false;
        FVector2D Direction=Input.Keys;
        const double HUDScale=Size.X/1600.;
        const bool ShowBossButton=UsesTestRules()&&!Stress;
        const float LearnSlide=FMath::SmoothStep(0.f,.18f,float(GetWorld()->GetRealTimeSeconds()-AbilityLearnedAt));
        const SiegeHUDStyle::FEdgeDocks Docks(float(Size.Y/HUDScale),BuildTowerCount,AbilityProgress.Learned.Num(),LearnSlide,ShowBossButton);
        const bool OverDock=Docks.Covers(Input.Cursor/HUDScale,ShowBossButton,AbilityMenuOpen);
        if(Inside&&!Input.Dragging&&!Input.OtherMouseButton&&!OverDock) {
            const double Edge=FMath::Min(22.,FMath::Min(Size.X,Size.Y)*.025);
            const auto EdgeSpeed=[Edge](double Position,double Length) {
                return FMath::Clamp((Position-Length+Edge)/Edge,0.,1.)-
                    FMath::Clamp((Edge-Position)/Edge,0.,1.);
            };
            Direction+=FVector2D(EdgeSpeed(Input.Cursor.X,Size.X),-EdgeSpeed(Input.Cursor.Y,Size.Y));
        }
        const FVector2D Pan=Direction/FMath::Max(1.,Direction.Size())*(850.*CameraZoom/7000.)*Step;
        CameraFocus+=Camera->GetRightVector().GetSafeNormal2D()*Pan.X+
            Camera->GetForwardVector().GetSafeNormal2D()*Pan.Y;
    }

    ClampCameraFocus();
    CameraZoom=FMath::Clamp(CameraZoom-Input.Wheel*420,3600.,IsDesertMission()?DesertMaxCameraZoom:9200.);
    if(Input.Orbit!=0) CameraOrbit.Yaw=FRotator::NormalizeAxis(CameraOrbit.Yaw+Input.Orbit*Step*32);
    if(Input.Tilt!=0) CameraOrbit.Pitch=FMath::Clamp(CameraOrbit.Pitch+Input.Tilt*Step*22,30.,76.);
    // No delayed target: releasing a key or mouse button stops on this frame.
    const FVector Offset=CameraOrbit.Vector()*CameraZoom;
    const FVector Location=CameraFocus+Offset;
    if(Input.Orbit!=0||Input.Tilt!=0) Camera->SetWorldLocationAndRotation(Location,(-Offset).Rotation());
    else if(!Location.Equals(Camera->GetComponentLocation())) Camera->SetWorldLocation(Location);
    if(CameraDragging) CameraDragAnchor=CameraPointOnPlane(Input.Cursor,Size,CameraDragAnchor.Z);
}

void ASiegeGameMode::Tick(float Dt) {
    Super::Tick(Dt);FrameMilliseconds=FMath::Lerp(FrameMilliseconds,Dt*1000,.04f);
    if(ChooseMissionAtStartup) {
        if(FParse::Param(FCommandLine::Get(),TEXT("SiegeMissionReview")))VerifyMissionSelection();
        else if(GetWorld()->GetFirstPlayerController()->WasInputKeyJustPressed(EKeys::Escape))ToggleMenu();
        return;
    }
    if(!ReadyToPlay) {
        if(!MissionLoadingOverlay) {
            if(auto* Viewport=GetWorld()->GetGameViewport()) {
                MissionLoadingOverlay=SiegeMissionLoading::MakeWarmupScreen(FText::FromString(MissionTitle(Mission)));
                Viewport->AddViewportWidgetContent(MissionLoadingOverlay.ToSharedRef());
            }
        }
#if WITH_EDITOR
        if(CombatExplosionsCompiling()||(GShaderCompilingManager&&GShaderCompilingManager->IsCompiling())||
            FAssetCompilingManager::Get().GetNumRemainingAssets()>0) {
            StartupFenceQueued=false;StartupStableFrames=0;return;
        }
#endif
        if(!StartupFenceQueued) {
            StartupRenderFence.BeginFence(FRenderCommandFence::ESyncDepth::RHIThread);
            StartupFenceQueued=true;return;
        }
        if(!StartupRenderFence.IsFenceComplete()||++StartupStableFrames<3)return;
        WeaponFX->ClearInstances();ProjectileCores->ClearInstances();NativeTracers->ClearInstances();NativeParticlesUsed.Reset();FinishNativeWeapons();
        MuzzleFX->ClearInstances();
        CombatSmoke->ClearInstances();
        HellcoreProjectiles->ClearInstances();
        TankDamageFire->ClearInstances();
        TankDamageSmoke->ClearInstances();
#if WITH_EDITOR
        ClearCombatExplosions();
        ClearGroundCraters();
#endif
        // Remove the transparent surfaces used to compile the trail materials.
        DrawVehicleTrails();
        DrawStrikeEffects();
        if(PuddleMesh)PuddleMesh->SetVisibility(false);
        ReadyToPlay=true;
        if(StartupSaveSlot!=INDEX_NONE) {
            const int32 Slot=StartupSaveSlot;
            StartupSaveSlot=INDEX_NONE;
            if(!LoadSlot(Slot)){MenuOpen=true;OpenSaveMenu(true);MenuMessage=TEXT("Не удалось загрузить сохранение.");}
        }
        HideMissionLoadingOverlay();
        UE_LOG(LogTemp,Display,TEXT("Startup resources ready: shaders, textures, scene and build icons prepared before gameplay."));
        return;
    }
    UpdateWeather(Dt);
    UpdateArtilleryDust(FMath::Min(Dt,.05f)*Speed);
    NoticeTime=FMath::Max(0.f,NoticeTime-Dt);
    if(FParse::Param(FCommandLine::Get(),TEXT("SiegeMissionReview"))){VerifyMissionSelection();return;}
    if(FParse::Param(FCommandLine::Get(),TEXT("SiegeMenuReview"))){SiegeVerifyMenuUI(*this);return;}
    if(FParse::Param(FCommandLine::Get(),TEXT("SiegeAbilityReview"))){ReviewAbilities();return;}
    if(FParse::Param(FCommandLine::Get(),TEXT("SiegeCombatReview"))){ReviewCombat();return;}
    if(FParse::Param(FCommandLine::Get(),TEXT("SiegeVeteranReview"))){ReviewVeterancy();return;}
    if(FParse::Param(FCommandLine::Get(),TEXT("SiegeLightReview"))){ReviewWeaponLighting();return;}
    auto* PC=GetWorld()->GetFirstPlayerController();
    FinishNativeWeapons();
    if(PC->WasInputKeyJustPressed(EKeys::Escape)) {
        if(AbilityMenuOpen||AimedAbility!=ESiegeAbility::None)CancelAbilityInput();
        else ToggleMenu();
        FinishNativeWeapons();return;
    }
    if(MenuOpen)return;
    if(PC->WasInputKeyJustPressed(EKeys::P))SetPaused(!Paused);
    if(PC->WasInputKeyJustPressed(EKeys::F))SetSpeed();
    static const FKey BuildKeys[]={EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four,EKeys::Five,EKeys::Six,EKeys::Seven,EKeys::Eight};
    static_assert(UE_ARRAY_COUNT(BuildKeys)==BuildTowerCount);
    for(int32 I=0;I<BuildTowerCount;++I)
        if(PC->WasInputKeyJustPressed(BuildKeys[I]))BeginPlacement(BuildTowerKinds[I]);
    if(PC->WasInputKeyJustPressed(EKeys::U))Upgrade(Selected);
    if(PC->WasInputKeyJustPressed(EKeys::R))Reset();
    if(PC->WasInputKeyJustPressed(EKeys::RightMouseButton)){CancelPlacement();CancelAbilityInput();SetTowerCommand(ESiegeTowerCommand::None);Selected=-1;}
    if(PC->WasInputKeyJustPressed(EKeys::F9)){Reset();Stress=true;SpawnHorde(8000,true);}
    const FVector PreviousViewLocation=Camera->GetComponentLocation();
    FinishNativeWeapons();UpdateCamera(*PC,Dt);
    if(PC->WasInputKeyJustPressed(EKeys::F8))SpawnTestCopters();
    if(PC->WasInputKeyJustPressed(EKeys::F7))LaunchKronexAttack();
    const float SimDt=FMath::Min(Dt,.05f)*Speed;
    if(!Paused) {
        UpdateFireLaserPreview(SimDt);
        UpdateBlackSunLaserPreview(SimDt);
    }
    if(!Paused&&!Finished) {
        GameTime+=SimDt;
        if(WaveRemaining>0&&!EnemiesStopped())SpawnWaveUnits(SimDt);
        // Bounded substeps preserve collision constraints at 2x / 3x speed.
        int32 Steps=FMath::Max(1,FMath::CeilToInt(SimDt/.025f));
        for(int32 S=0;S<Steps;++S)Simulate(SimDt/Steps);
        UpdateAbilities();
        UpdateTowers(SimDt);UpdateTowerHealth(SimDt);UpdateCrowd();
        DrawVehicleTrails();
        UpdateWeaponFX(SimDt);
        UpdateWaveProgress(FMath::Min(Dt,.25f));
        if(Finished) {
            if(TankShotPreviewAge>=0.f) {
                ClearTankShotPreview();
                UpdateWeaponFX(0.f);
            }
            StopKronexBeamAudio();
            SetTowerCommand(ESiegeTowerCommand::None);
            CancelAbilityInput();
            AbilityProgress.Areas.Reset();
            AbilityProgress.TimeStopUntil=0.f;
            Effects.RemoveAllSwap([](const FSiegeEffect& Effect){return Effect.Kind==FSiegeEffect::Flamethrower;});
            DrawFlamethrowers();
        }
    }
    else {
        const bool bCameraMoved=!CrowdViewRotation.Equals(Camera->GetComponentQuat())||!PreviousViewLocation.Equals(Camera->GetComponentLocation());
        const bool bFinishedEffects=Finished&&!Paused&&
            (!CorpseExpirations.IsEmpty()||!TankWrecks.IsEmpty()||!TankBurnSmoke.IsEmpty()||!KronexDebris.IsEmpty()||!GroundCraters.IsEmpty()||
             Orcs.ContainsByPredicate([this](const FSiegeOrc& O) { return O.BurnUntil>GameTime; }));
        if(bFinishedEffects)GameTime+=SimDt;
        if(bCameraMoved||bFinishedEffects||bInfantryRenderTransformsMoved)UpdateCrowd();
        else if(bVehicleRenderTransformsMoved)RefreshCombatMeshes();
        if(bCameraMoved){DrawVehicleTrails();UpdateWeaponFX(0);}
    }
    if(!Paused)UpdateGroundCraters();
    if(!Paused)Numbers.RemoveAll([SimDt](FSiegeNumber& Number) {
        Number.Age+=SimDt;
        return Number.Age>=(Number.Reward>0?FSiegeNumber::RewardDuration:FSiegeNumber::DamageDuration);
    });
    DrawStrikeEffects();
    if(VerifyMode)Verify();
    // Optional evidence from an ordinary playable launch, without verify mode.
    static bool StartupCaptured=false;
    if(!VerifyMode&&!StartupCaptured&&GameTime>2) {
#if WITH_EDITOR
        if(GShaderCompilingManager&&GShaderCompilingManager->IsCompiling())return;
#endif
        StartupCaptured=true;FString File;
        if(FParse::Value(FCommandLine::Get(),TEXT("SiegeStartupScreenshot="),File)) {
            File=FPaths::ConvertRelativePathToFull(File);FPaths::NormalizeFilename(File);
            if(File.StartsWith(TEXT("F:/"),ESearchCase::IgnoreCase)) {
                IFileManager::Get().MakeDirectory(*FPaths::GetPath(File),true);
                FScreenshotRequest::RequestScreenshot(File,true,false);
            }
        }
    }
}
