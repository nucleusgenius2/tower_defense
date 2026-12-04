#include "SiegeWorld.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Particles/ParticleSystemComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "UnrealClient.h"
#include "Async/ParallelFor.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/PlatformTime.h"
#include "HAL/IConsoleManager.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#include "AssetCompilingManager.h"
#endif

namespace {
constexpr float InfantrySpriteScale = .96f;
}
void SiegeVerifyMenuUI(ASiegeGameMode& Game);

ASiegeGameMode::ASiegeGameMode() {
    PrimaryActorTick.bCanEverTick=true;HUDClass=ASiegeHUD::StaticClass();DefaultPawnClass=nullptr;
    Crowd=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Horde"));
    Crowd->SetCollisionEnabled(ECollisionEnabled::NoCollision);Crowd->SetCastShadow(false);Crowd->NumCustomDataFloats=2;
    Crowd->SetRemoveSwap();
    Corpses=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Corpses"));
    Corpses->SetCollisionEnabled(ECollisionEnabled::NoCollision);Corpses->SetCastShadow(false);Corpses->NumCustomDataFloats=1;
    WeaponFX=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("SourceWeaponEffects"));WeaponFX->SetCollisionEnabled(ECollisionEnabled::NoCollision);WeaponFX->SetCastShadow(false);WeaponFX->NumCustomDataFloats=2;
    ProjectileCores=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("SolidProjectileCores"));ProjectileCores->SetCollisionEnabled(ECollisionEnabled::NoCollision);ProjectileCores->SetCastShadow(false);ProjectileCores->NumCustomDataFloats=1;
    NativeTracers=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("NewTracerProjectiles"));NativeTracers->SetCollisionEnabled(ECollisionEnabled::NoCollision);NativeTracers->SetCastShadow(false);
    CombatSmoke=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("CombatSmoke"));CombatSmoke->NumCustomDataFloats=2;
    TankDamageFire=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("TankDamageFire"));
    TankDamageSmoke=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("TankDamageSmoke"));
    for (auto* Layer : {TankDamageFire.Get(), TankDamageSmoke.Get()}) {
        Layer->NumCustomDataFloats=2;
        Layer->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Layer->SetCanEverAffectNavigation(false);
        Layer->SetCastShadow(false);
    }
    TankDamageSmoke->SetTranslucentSortPriority(1);
    MissileWakeMesh=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("EDFMissileWake"));
    AirTrailMesh=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("CopterAirTrail"));
    TankTrackMesh=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("TankTrackMarks"));
    TankDustMesh=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("TankTrackDust"));
    for(auto* Mesh : {MissileWakeMesh.Get(),AirTrailMesh.Get(),TankTrackMesh.Get(),TankDustMesh.Get()}) {
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetCanEverAffectNavigation(false);
        Mesh->SetCastShadow(false);
    }
    TankTrackMesh->SetTranslucentSortPriority(-1);
    TankBodies=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("HunterTanks"));
    TankBodies->SetMobility(EComponentMobility::Movable);
    TankBodies->SetHasPerInstancePrevTransforms(true);
    TankBodies->SetCustomDepthStencilValue(1);
    TankLensGlows=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("HunterLensGlows"));
    TankLensGlows->SetCastShadow(false);
    HunterWrecks=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("HunterWrecks"));
    Copters=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("AirborneCopters"));
    Missiles=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("EDFAAMissiles"));
    for(auto* C:{CombatSmoke.Get(),TankBodies.Get(),TankLensGlows.Get(),HunterWrecks.Get(),Copters.Get(),Missiles.Get()}){C->SetCollisionEnabled(ECollisionEnabled::NoCollision);C->SetCanEverAffectNavigation(false);}
    CombatSmoke->SetCastShadow(false);Missiles->SetCastShadow(false);
}

void ASiegeGameMode::BeginPlay() {
    Super::BeginPlay();
    // Use TSR at native resolution for moving units and subpixel vegetation.
    // Apply these settings after user scalability settings.
    for(auto Setting:{TPair<const TCHAR*,float>(TEXT("r.AntiAliasingMethod"),AAM_TSR),
        {TEXT("r.TemporalAA.Quality"),2},{TEXT("r.TemporalAASamples"),8},
        {TEXT("r.TemporalAACurrentFrameWeight"),.1f},{TEXT("r.TSR.History.ScreenPercentage"),200},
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
    TankDamageFire->SetStaticMesh(Plane);
    TankDamageSmoke->SetStaticMesh(Plane);
    TankLensGlows->SetStaticMesh(Plane);
    CreateMaterials();CreateCombatMeshes();LoadNativeWeapons();LoadCombatExplosions();CreateTerrain();CreateScenery();CreateVegetation();
    CreateSandPebbles();
    RebuildNavigation();
    CreateWeather();
    auto* View=GetWorld()->SpawnActor<AActor>();Camera=NewObject<UCameraComponent>(View);View->SetRootComponent(Camera);Camera->RegisterComponent();
    Camera->ProjectionMode=ECameraProjectionMode::Perspective;Camera->FieldOfView=47;Camera->bConstrainAspectRatio=false;
    Camera->bOverrideAspectRatioAxisConstraint=true;Camera->SetAspectRatioAxisConstraint(AspectRatio_MaintainXFOV);
    const FVector Eye(3150,4000,5700),Offset=Eye-CameraFocus;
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
    auto* PC=GetWorld()->GetFirstPlayerController();PC->bShowMouseCursor=true;PC->SetViewTarget(View);
    AddTickPrerequisiteActor(PC);
    FInputModeGameAndUI Input;Input.SetHideCursorDuringCapture(false);PC->SetInputMode(Input);
    if(auto* Viewport=GetWorld()->GetGameViewport()) Viewport->SetMouseCaptureMode(EMouseCaptureMode::CaptureDuringMouseDown);
    Notice=TEXT("Выберите башню в меню, наведите на платформу и нажмите ЛКМ.");NoticeTime=9;
    VerifyMode=FParse::Param(FCommandLine::Get(),TEXT("SiegeVerify"))||FParse::Param(FCommandLine::Get(),TEXT("SiegeReview"))
        ||FParse::Param(FCommandLine::Get(),TEXT("SiegeVegetationMotion"))||FParse::Param(FCommandLine::Get(),TEXT("SiegeCombatReview"))||FParse::Param(FCommandLine::Get(),TEXT("SiegeLightReview"))||FParse::Param(FCommandLine::Get(),TEXT("SiegeVeteranReview"));
    TestMode=!VerifyMode&&!FParse::Param(FCommandLine::Get(),TEXT("SiegeMenuReview"))
        &&FParse::Param(FCommandLine::Get(),TEXT("SiegeTest"));
    if(FParse::Param(FCommandLine::Get(),TEXT("SiegeVerify"))) {
        if(auto* Limit=IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS")))Limit->Set(0.f,ECVF_SetByCode);
    }
    if(FParse::Param(FCommandLine::Get(),TEXT("SiegeStress"))) {Stress=true;SpawnHorde(8000,true);}
    int32 ConcretePads=0;
    TInlineComponentArray<UProceduralMeshComponent*> Foundations(this);
    for(const auto* Mesh:Foundations)ConcretePads+=Mesh->ComponentHasTag(TEXT("ConcreteFoundation"))?1:0;
    UE_LOG(LogTemp,Display,TEXT("Verdant Siege ready: %d concrete platforms, continuous sandy rock terrain, %d navigation cells."),ConcretePads,NX*NY);
}

int32 ASiegeGameMode::Cell(FVector2f P) const {
    int32 X=FMath::Clamp(FMath::FloorToInt((P.X-MapEntranceX)/Grid),0,NX-1),Y=FMath::Clamp(FMath::FloorToInt((P.Y+800)/Grid),0,NY-1);return Y*NX+X;
}

void ASiegeGameMode::RebuildNavigation() {
    Distance.Init(MAX_int32,NX*NY);Blocked.SetNum(NX*NY);Directions.Init(FVector2f(0,0),NX*NY);Heads.Init(-1,NX*NY);
    TArray<int32> Queue;Queue.Reserve(NX*NY);
    for(int32 Y=0;Y<NY;++Y)for(int32 X=0;X<NX;++X) {
        int32 I=Y*NX+X;float WX=MapEntranceX+(X+.5f)*Grid,WY=(Y+.5f)*Grid-800;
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

void ASiegeGameMode::SpawnHorde(int32 Count,bool AcrossMap) {
    FRandomStream Rng(519+TotalSpawned);TArray<FTransform> Added;Added.Reserve(Count);
    for(int32 I=0;I<Count;++I) {
        if(Orcs.Num()>=16000)break;
        FSiegeOrc O;O.Phase=Rng.FRandRange(0,80);O.Health=60+Wave*7;O.Id=TotalSpawned+1;
        if(!Stress&&Wave>0) {
            const int32 Slot=TotalSpawned%24;
            O.Kind=Slot==8||Slot==20?2:Slot==15?1:0;
            O.Health=O.Kind==1?TankMaxHealth(Wave):O.Kind==2?140+Wave*22:O.Health;
        }
        if(O.Kind==2&&!AcrossMap) {
            PutCopterInFormation(O,MapEntranceX+65.f);
        } else {
            bool FoundSpawn=false;
            for(int32 Try=0;Try<200;++Try) {
                const float X=AcrossMap?Rng.FRandRange(55,4500):MapEntranceX+Rng.FRandRange(45,110);
                const float Y=AcrossMap?Rng.FRandRange(-400,400):RoadCenter(X)+Rng.FRandRange(-105,105);
                O.Position=FVector2f(X,Y);
                const int32 C=Cell(O.Position);
                FoundSpawn=!Blocked[C]&&Distance[C]!=MAX_int32&&Walkable(X,Y,21);
                if(FoundSpawn)break;
            }
            if(!FoundSpawn)continue;
            if(IsTank(O.Kind))PutTankInLane(O,(TotalSpawned/24)%3);
        }
        Orcs.Add(O);Added.Add(FTransform(FRotator::ZeroRotator,WorldAt(O.Position.X,O.Position.Y,17),FVector(InfantrySpriteScale)));++Alive;++TotalSpawned;
    }
    int32 First=Crowd->GetInstanceCount();Crowd->AddInstances(Added,false,false);
    for(int32 I=0;I<Added.Num();++I)Crowd->SetCustomDataValue(First+I,0,Orcs[First+I].Phase,false);
    Crowd->MarkRenderStateDirty();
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

void ASiegeGameMode::StartWave() {
    if(Finished||Stress||WaveRemaining>0||Alive>0)return;
    if(Wave>=10)return;
    ++Wave;WaveRemaining=150+Wave*Wave*38;SpawnClock=0;
    LastCopterColumn=INDEX_NONE;
    Notice=FString::Printf(TEXT("ВОЛНА %02d  /  ПЕХОТА, HUNTER И КОПТЕРЫ: %d"),Wave,WaveRemaining);NoticeTime=4;
}

bool ASiegeGameMode::Build(int32 Pad,int32 Kind) {
    if(!Pads.IsValidIndex(Pad)||Kind<0||Kind>=TowerTypes||Pads[Pad].Kind>=0||Finished)return false;
    const int32 Cost=TowerCost(Kind);
    if(!CanAfford(Cost)){Notice=TEXT("Недостаточно золота для этой башни.");NoticeTime=2;return false;}
    if(!UsesTestRules())Gold-=Cost;
    Pads[Pad].Kind=Kind;Pads[Pad].Level=1;Pads[Pad].Cooldown=.1f;Pads[Pad].NextShotSound=0;
    Pads[Pad].TowerId=NextTowerId++;Pads[Pad].Experience=0;CreateTower(Pad);return true;
}
void ASiegeGameMode::Upgrade(int32 Pad) {
    if(!Pads.IsValidIndex(Pad)||Finished)return;auto& P=Pads[Pad];
    if(P.Kind<0||P.Level>=MaxTowerLevel)return;int32 Cost=100*P.Level;
    if(!CanAfford(Cost)){Notice=TEXT("Недостаточно золота для улучшения.");NoticeTime=2;return;}
    if(!UsesTestRules())Gold-=Cost;
    ++P.Level;CreateTower(Pad);Notice=FString::Printf(TEXT("%s: улучшение %d / 3"),TowerSpec(P.Kind).Name,P.Level-1);NoticeTime=3;
}
void ASiegeGameMode::Sell(int32 Pad) {
    if(!Pads.IsValidIndex(Pad)||Finished)return;auto& P=Pads[Pad];if(P.Kind<0)return;
    if(!UsesTestRules())Gold+=FMath::FloorToInt((TowerCost(P.Kind)+50*P.Level*(P.Level-1))*.7f);
    P.Kind=-1;P.Level=1;P.TowerId=0;P.Experience=0;CreateTower(Pad);
}
void ASiegeGameMode::Reset() {
    CancelPlacement();
    ClearCombatExplosions();
    for(auto C:NativeParticles){C->DeactivateSystem();C->ResetParticles(true);C->SetVisibility(false);}
    NativeParticleIds.Init(0,NativeParticles.Num());NativeParticlesUsed.Reset();
    Orcs.Reset();Crowd->ClearInstances();TankBodies->ClearInstances();Copters->ClearInstances();Corpses->ClearInstances();CorpseCursor=0;Effects.Reset();Numbers.Reset();
    TankLensGlows->ClearInstances();
    MissileWakes.Reset();MissileWakeTime=0;NextMissileWakeId=0;
    ClearVehicleTrails();
    bTankRenderTransformsMoved=false;
    SetHunterDetailEnabled(false);
    HunterWrecks->ClearInstances();
    TankWrecks.Reset();
    TankBurnSmoke.Reset();
    TankDamageFire->ClearInstances();
    TankDamageSmoke->ClearInstances();
    UpdateWeaponFX(0);BonusTankWave=false;
    LastCopterColumn=INDEX_NONE;LastCopterRowX=0.f;
    for(int32 I=0;I<Pads.Num();++I){Pads[I].Kind=-1;Pads[I].Level=1;Pads[I].TowerId=0;Pads[I].Experience=0;Pads[I].NextShotSound=0;CreateTower(I);}
    NextTowerId=1;
    WeatherCycleElapsed=0.0;
    Gold=600;Lives=MaxLives;Wave=Kills=Alive=WaveRemaining=TotalSpawned=Leaks=0;Finished=Stress=Paused=MenuOpen=false;Speed=1;Selected=-1;Intermission=0;
}
void ASiegeGameMode::SetSpeed(){const float PreviousSpeed=Speed;Speed=Speed==1?2:Speed==2?3:1;UpdateCombatExplosionClock(PreviousSpeed);}

void ASiegeGameMode::Damage(int32 I,float Amount,int32 Kind,int32 SourceTowerId) {
    if(!Orcs.IsValidIndex(I))return;auto& O=Orcs[I];if(!O.Alive||!CanTarget(Kind,O.Kind))return;
    int32 Actual=FMath::Min(FMath::CeilToInt(O.Health),FMath::RoundToInt(Amount));O.Health-=Amount;
    if(Numbers.Num()<130)Numbers.Add({EnemyLocation(O)+FVector(0,0,20),.65f,Actual});
    if(O.Health<=0) {
        O.Alive=false;--Alive;++Kills;Gold+=KillReward;
        if(SourceTowerId>0)for(auto& P:Pads)if(P.Kind>=0&&P.TowerId==SourceTowerId) {
            const bool WasVeteran=IsVeteran(P);
            P.Experience=FMath::Min(P.Experience+1,VeteranKills);
            if(!WasVeteran&&P.Experience%KillsPerBar==0)P.RankAnimationStart=GetWorld()->GetRealTimeSeconds();
            if(!WasVeteran&&IsVeteran(P)) {
                if(P.Kind==6)for(auto* Part:P.Parts)if(Part->GetMaterial(0)==WeaponTints[6].Get())Part->SetMaterial(0,VeteranElectricTint.Get());
                Notice=FString::Printf(TEXT("%s — ВЕТЕРАН: урон +30%%"),TowerSpec(P.Kind).Name);NoticeTime=3;
            }
            break;
        }
        if(O.Kind==0) {
            FTransform T(FRotator(0,O.Phase*71,0),WorldAt(O.Position.X,O.Position.Y,15),FVector(InfantrySpriteScale));
            if(Corpses->GetInstanceCount()<600)Corpses->AddInstance(T);else{Corpses->UpdateInstanceTransform(CorpseCursor,T,false,true,true);CorpseCursor=(CorpseCursor+1)%600;}
            PlayCombatSound(InfantryDeathSound,T.GetLocation(),.3f);
        } else if(IsTank(O.Kind)) {
            AddTankWreck(O);
            SpawnTankExplosion(O);
        } else if(O.Kind==2) {
            SpawnCopterExplosion(EnemyLocation(O));
        }
    }
}

void ASiegeGameMode::Simulate(float Dt) {
    const double Start=FPlatformTime::Seconds();
    VehicleTrailTime+=Dt;
    // Aircraft added on different ticks join the same moving row.
    if(LastCopterColumn!=INDEX_NONE&&WaveRemaining>0)LastCopterRowX+=CopterSpeed*Dt;
    Heads.Init(-1,NX*NY);
    TArray<int32> TankQueues[3];TArray<int32> Leaders;Leaders.Init(-1,Orcs.Num());
    for(int32 I=0;I<Orcs.Num();++I)if(Orcs[I].Alive&&IsTank(Orcs[I].Kind)) {
        auto& O=Orcs[I];if(O.TankLane<0)O.TankLane=FMath::Clamp(FMath::RoundToInt(O.Position.Y/185)+1,0,2);
        TankQueues[O.TankLane].Add(I);
    }
    for(auto& Lane:TankQueues) {
        Lane.Sort([&](int32 A,int32 B){return Orcs[A].Position.X>Orcs[B].Position.X;});
        for(int32 I=1;I<Lane.Num();++I)Leaders[Lane[I]]=Lane[I-1];
    }
    for(int32 I=0;I<Orcs.Num();++I)if(Orcs[I].Alive){int32 C=Cell(Orcs[I].Position);Orcs[I].Next=Heads[C];Heads[C]=I;}
    NextPositions.SetNumUninitialized(Orcs.Num());
    ParallelFor(Orcs.Num(),[&](int32 I){
        auto& O=Orcs[I];if(!O.Alive)return;
        if(IsTank(O.Kind)) {
            // Cars keep a lane and bumper gap. No infantry wandering or
            // repulsion forces: acceleration/braking are purely longitudinal.
            const int32 Leader=Leaders[I];float Desired=96.f;
            if(Leader>=0)Desired=FMath::Clamp((Orcs[Leader].Position.X-O.Position.X-TankGap)*1.5f,0.f,96.f);
            const float V=FMath::FInterpConstantTo(FMath::Max(0.f,O.Velocity.X),Desired,Dt,Desired<O.Velocity.X?180.f:42.f);
            float X=O.Position.X+V*Dt;
            if(Leader>=0)X=FMath::Max(O.Position.X,FMath::Min(X,Orcs[Leader].Position.X-TankGap));
            O.Velocity=FVector2f(Dt>0?(X-O.Position.X)/Dt:V,0);
            NextPositions[I]=FVector2f(X,(O.TankLane-1)*185.f);return;
        }
        if(O.Kind==2) {
            O.Velocity=FVector2f(CopterSpeed,0);
            NextPositions[I]=O.Position+O.Velocity*Dt;return;
        }
        int32 C=Cell(O.Position),X=C%NX,Y=C/NX;
        FVector2f Nav=Directions[C],Dir=Nav;
        Dir.Y+=(FMath::Sin(O.Phase*1.77f)*250-O.Position.Y)*.0008f;Dir.Normalize();
        FVector2f Separation(0,0);int32 Seen=0;
        for(int32 DY=-1;DY<=1;++DY)for(int32 DX=-1;DX<=1;++DX) {
            if(X+DX<0||X+DX>=NX||Y+DY<0||Y+DY>=NY)continue;
            int32 J=Heads[(Y+DY)*NX+X+DX];
            for(int32 N=0;J>=0 && N<18 && Seen<45;++N,J=Orcs[J].Next) {
                if(I==J||Orcs[J].Kind==2)continue;FVector2f D=O.Position-Orcs[J].Position;float D2=D.SizeSquared();
                if(D2<32*32 && D2>.1f){Separation+=D*(1/FMath::Sqrt(D2)-1/32.f);++Seen;}
            }
        }
        O.Slow=FMath::Max(0.f,O.Slow-Dt);float Velocity=(O.Kind==1?68.f:106.f)*(1+.10f*FMath::Sin(O.Phase));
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
    for(int32 I=Orcs.Num()-1;I>=0;--I) {
        auto& O=Orcs[I];if(!O.Alive)continue;
        if(O.Kind>0)RecordVehicleTrail(O,NextPositions[I],Dt);
        O.Position=NextPositions[I];
        if(O.Position.X>4670) {
            Lives=FMath::Max(0,Lives-1);
            if(UsesTestRules())Lives=MaxLives;
            if(Stress){O.Position.X=65;O.Position.Y=FMath::Clamp(O.Position.Y,-330.f,330.f);O.LastTrailX.Reset();O.LastTankRenderTransform.Reset();}
            else {O.Alive=false;--Alive;++Leaks;}
        }
    }
    SimMilliseconds=(FPlatformTime::Seconds()-Start)*1000;
}

void ASiegeGameMode::UpdateCrowd() {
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
    Transforms.SetNumUninitialized(Orcs.Num());
    for(int32 I=0;I<Orcs.Num();++I) {
        auto& O=Orcs[I];
        if(O.Kind==0) {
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
        }
        const FVector Foot=WorldAt(O.Position.X,O.Position.Y,4);
        Transforms[I]=FTransform(Billboard,Foot+CenterOffset,O.Kind==0?Scale:FVector(.00001));
    }
    if(Transforms.Num())Crowd->BatchUpdateInstancesTransforms(0,Transforms,false,true,true);
    RefreshCombatMeshes();
}

void ASiegeGameMode::UpdateTowers(float Dt) {
    for(auto& P:Pads) {
        if(P.Kind<0)continue;P.Cooldown-=Dt;if(P.Cooldown>0)continue;
        float Range=TowerRange(P.Kind,P.Level);int32 Target=-1;float Best=-1;
        for(int32 I=0;I<Orcs.Num();++I) {
            const auto& O=Orcs[I];if(!O.Alive||!CanTarget(P.Kind,O.Kind))continue;
            if(FVector2f::DistSquared(FVector2f(P.Position.X,P.Position.Y),O.Position)>Range*Range)continue;
            if(O.Position.X>Best){Best=O.Position.X;Target=I;}
        }
        if(Target<0)continue;
        FVector Destination=EnemyLocation(Orcs[Target]);
        float Angle=FMath::RadiansToDegrees(FMath::Atan2(Destination.Y-P.Position.Y,Destination.X-P.Position.X));
        if(P.Head)P.Head->SetWorldRotation(FRotator(0,Angle,0));
        const FRotator Yaw(0,Angle,0);P.Aim+=1;
        const FVector Offset=P.Kind==0?FVector(153,FMath::Fmod(P.Aim,2.f)<1?-22:22,133):P.Kind==1?FVector(108,0,183):P.Kind==3?FVector(70,0,170):P.Kind==6?FVector(112,0,165):P.Kind==7?FVector(153,0,143):FVector(100,0,150);
        const FVector Muzzle=P.Position+Yaw.RotateVector(Offset);
        P.Cooldown=TowerReload(P.Kind,P.Level);
        PlayTowerShot(P,Muzzle);
        const float Amount=TowerDamage(P),Radius=TowerSpec(P.Kind).Splash;
        const int32 FXKind=P.Kind==3?5:P.Kind==4?3:P.Kind==5?4:P.Kind==6?13:P.Kind==7?14:P.Kind;
        const bool Projectile=P.Kind==0||P.Kind==1||P.Kind==3||P.Kind==7;
        const float Life=Projectile?FMath::Max(.08f,float(FVector::Dist(Muzzle,Destination))/(P.Kind==0||P.Kind==7?5200.f:P.Kind==1?1800.f:2300.f)):P.Kind==2?.30f:P.Kind==4?.34f:P.Kind==6?1.f:.17f;
        if(P.Kind==6)Effects.RemoveAllSwap([&P](const FSiegeEffect& Effect){return Effect.Kind==13&&Effect.SourceTowerId==P.TowerId;});
        Effects.Add({Muzzle,Destination,Life,Life,FXKind,Projectile?Amount:0,Orcs[Target].Id,Radius});
        Effects.Last().SourceTowerId=P.TowerId;Effects.Last().VeteranBeam=P.Kind==6&&IsVeteran(P);
        if(P.Kind==1)Effects.Add({Muzzle,Destination,Life+1.4f,Life+1.4f,12,0,0,Life});
        if(!Projectile) PlayCombatSound(P.Kind==6?ElectricImpactSound:LaserImpactSound,Destination,.75f);
        if(Projectile) {
            const float FlashLightRadius=P.Kind==0||P.Kind==7?170.f:0.f;
            Effects.Add({Muzzle,Muzzle,.075f,.075f,6,0,0,FlashLightRadius});
        } else if(Radius>0) {
            const FVector2f Center=Orcs[Target].Position;
            // Snapshot endpoints before damage can kill any of the victims.
            // Every secondary victim gets one visible branch and exactly one hit.
            for(int32 I=0;I<Orcs.Num();++I)if(Orcs[I].Alive&&Orcs[I].Kind!=2&&FVector2f::DistSquared(Orcs[I].Position,Center)<=FMath::Square(Radius)) {
                if(I!=Target)Effects.Add({Destination,EnemyLocation(Orcs[I]),Life,Life,4,0,Orcs[I].Id,0});
                Damage(I,Amount,P.Kind,P.TowerId);
            }
            Effects.Add({Destination,Destination,.35f,.35f,10,0,0,Radius});
        } else {
            Damage(Target,Amount,P.Kind,P.TowerId);if(P.Kind!=6)Effects.Add({Destination,Destination,.25f,.25f,P.Kind==2?8:9});
        }
    }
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
    Input.Keys=FVector2D(
        int32(PC.IsInputKeyDown(EKeys::Right))-int32(PC.IsInputKeyDown(EKeys::Left)),
        int32(PC.IsInputKeyDown(EKeys::Up))-int32(PC.IsInputKeyDown(EKeys::Down)));
    Input.Wheel=PC.GetInputAnalogKeyState(EKeys::MouseWheelAxis);
    Input.Orbit=int32(PC.IsInputKeyDown(EKeys::E))-int32(PC.IsInputKeyDown(EKeys::Q));
    Input.Tilt=int32(PC.IsInputKeyDown(EKeys::PageUp))-int32(PC.IsInputKeyDown(EKeys::PageDown));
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
    CameraFocus.X=FMath::Clamp(CameraFocus.X,TerrainCenterX-900.,TerrainCenterX+900.);
    CameraFocus.Y=FMath::Clamp(CameraFocus.Y,-650.,650.);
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
        if(Inside&&!Input.Dragging&&!Input.OtherMouseButton) {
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
    CameraZoom=FMath::Clamp(CameraZoom-Input.Wheel*420,3600.,9200.);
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
    if(!ReadyToPlay) {
#if WITH_EDITOR
        if(CombatExplosionsCompiling()||(GShaderCompilingManager&&GShaderCompilingManager->IsCompiling())||
            FAssetCompilingManager::Get().GetNumRemainingAssets()>0) {
            LoadingStatus=TEXT("Подготовка материалов и текстур");
            StartupFenceQueued=false;StartupStableFrames=0;return;
        }
#endif
        LoadingStatus=IconsReady?TEXT("Завершение загрузки"):TEXT("Подготовка сцены");
        if(!StartupFenceQueued) {
            // Prepare the scene before taking tower portraits, then wait for
            // those portrait uploads before revealing gameplay.
            StartupRenderFence.BeginFence(FRenderCommandFence::ESyncDepth::RHIThread);
            StartupFenceQueued=true;return;
        }
        if(!StartupRenderFence.IsFenceComplete()||++StartupStableFrames<3)return;
        if(!IconsReady) {
            LoadingStatus=TEXT("Подготовка интерфейса");RenderBuildIcons();
            if(IconsReady)StartupRenderFence.BeginFence(FRenderCommandFence::ESyncDepth::RHIThread);
            return;
        }
        WeaponFX->ClearInstances();ProjectileCores->ClearInstances();NativeTracers->ClearInstances();NativeParticlesUsed.Reset();FinishNativeWeapons();
        TankDamageFire->ClearInstances();
        TankDamageSmoke->ClearInstances();
        // Remove the transparent surfaces used to compile the trail materials.
        DrawVehicleTrails();
        PuddleMesh->SetVisibility(false);
        ReadyToPlay=true;
        UE_LOG(LogTemp,Display,TEXT("Startup resources ready: shaders, textures, scene and build icons prepared before gameplay."));
        return;
    }
    UpdateWeather(Dt);
    NoticeTime=FMath::Max(0.f,NoticeTime-Dt);
    if(FParse::Param(FCommandLine::Get(),TEXT("SiegeMenuReview"))){SiegeVerifyMenuUI(*this);return;}
    if(FParse::Param(FCommandLine::Get(),TEXT("SiegeCombatReview"))){ReviewCombat();return;}
    if(FParse::Param(FCommandLine::Get(),TEXT("SiegeVeteranReview"))){ReviewVeterancy();return;}
    if(FParse::Param(FCommandLine::Get(),TEXT("SiegeLightReview"))){ReviewWeaponLighting();return;}
    auto* PC=GetWorld()->GetFirstPlayerController();
    FinishNativeWeapons();
    if(PC->WasInputKeyJustPressed(EKeys::Escape)){ToggleMenu();FinishNativeWeapons();return;}
    if(MenuOpen)return;
    if(PC->WasInputKeyJustPressed(EKeys::SpaceBar))StartWave();
    if(PC->WasInputKeyJustPressed(EKeys::P))SetPaused(!Paused);
    if(PC->WasInputKeyJustPressed(EKeys::F))SetSpeed();
    if(PC->WasInputKeyJustPressed(EKeys::One))BeginPlacement(0);
    if(PC->WasInputKeyJustPressed(EKeys::Two))BeginPlacement(1);
    if(PC->WasInputKeyJustPressed(EKeys::Three))BeginPlacement(2);
    if(PC->WasInputKeyJustPressed(EKeys::Four))BeginPlacement(3);
    if(PC->WasInputKeyJustPressed(EKeys::Five))BeginPlacement(4);
    if(PC->WasInputKeyJustPressed(EKeys::Six))BeginPlacement(5);
    if(PC->WasInputKeyJustPressed(EKeys::Seven))BeginPlacement(6);
    if(PC->WasInputKeyJustPressed(EKeys::Eight))BeginPlacement(7);
    if(PC->WasInputKeyJustPressed(EKeys::T))StartBonusTankWave();
    if(PC->WasInputKeyJustPressed(EKeys::U))Upgrade(Selected);
    if(PC->WasInputKeyJustPressed(EKeys::R))Reset();
    if(PC->WasInputKeyJustPressed(EKeys::RightMouseButton)){CancelPlacement();Selected=-1;}
    if(PC->WasInputKeyJustPressed(EKeys::F9)){Reset();Stress=true;SpawnHorde(8000,true);}
    const FVector PreviousViewLocation=Camera->GetComponentLocation();
    FinishNativeWeapons();UpdateCamera(*PC,Dt);
    if(!Paused&&!Finished) {
        float SimDt=FMath::Min(Dt,.05f)*Speed;GameTime+=SimDt;
        if(WaveRemaining>0) {
            SpawnClock+=SimDt;float Rate=55+Wave*18;
            int32 Batch=FMath::Min(WaveRemaining,FMath::FloorToInt(SpawnClock*Rate));
            if(Batch>0){SpawnHorde(Batch);WaveRemaining-=Batch;SpawnClock-=Batch/Rate;}
        }
        // Bounded substeps preserve collision constraints at 2x / 3x speed.
        int32 Steps=FMath::Max(1,FMath::CeilToInt(SimDt/.025f));
        for(int32 S=0;S<Steps;++S)Simulate(SimDt/Steps);
        UpdateTowers(SimDt);UpdateCrowd();
        DrawVehicleTrails();
        UpdateWeaponFX(SimDt);
        for(int32 I=Numbers.Num()-1;I>=0;--I){Numbers[I].Life-=SimDt;Numbers[I].Position.Z+=SimDt*42;if(Numbers[I].Life<=0)Numbers.RemoveAtSwap(I);}
        if(BonusTankWave&&WaveRemaining==0&&Alive==0) {
            BonusTankWave=false;Notice=TEXT("Дополнительная волна танков завершена.");NoticeTime=5;Intermission=1;
        } else if(!Stress&&Wave>0&&WaveRemaining==0&&Alive==0) {
            if(Intermission==0){Gold+=85+Wave*15;Notice=TEXT("Волна отражена. Укрепите террасы и начните следующую.");NoticeTime=6;Intermission=1;}
            if(Wave>=10)Finished=true;
        } else Intermission=0;
        if(Lives<=0)Finished=true;
    }
    else {
        const bool bCameraMoved=!CrowdViewRotation.Equals(Camera->GetComponentQuat())||!PreviousViewLocation.Equals(Camera->GetComponentLocation());
        const bool bFinishBurn=Finished&&!Paused&&(!TankWrecks.IsEmpty()||!TankBurnSmoke.IsEmpty());
        if(bFinishBurn)GameTime+=FMath::Min(Dt,.05f)*Speed;
        if(bCameraMoved||bFinishBurn)UpdateCrowd();
        else if(bTankRenderTransformsMoved)RefreshCombatMeshes();
        if(bCameraMoved){DrawVehicleTrails();UpdateWeaponFX(0);}
    }
    if(VerifyMode)Verify();
    // Optional evidence from an ordinary playable launch, without verify mode.
    static bool StartupCaptured=false;
    if(!VerifyMode&&!StartupCaptured&&IconsReady&&GameTime>2) {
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
