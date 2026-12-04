#include "SiegeWorld.h"
#include "ActiveSound.h"
#include "Algo/Count.h"
#include "AudioDevice.h"
#include "AudioThread.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Camera/CameraComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "SceneManagement.h"
#include "StaticMeshResources.h"
#include "Components/SpotLightComponent.h"
#include "Engine/Texture2D.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "Sound/SoundWave.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/PlatformTime.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealClient.h"

namespace {
int32 CountTanksWithVisibleLenses(UWorld* World, const UInstancedStaticMeshComponent* Tanks,
    TConstArrayView<FVector> Headlamps, const FString& FramePath) {
    const auto* Player=World->GetFirstPlayerController();
    FImage Frame;
    if (!Player || !FImageUtils::LoadImage(*FramePath,Frame)) return 0;
    Frame.ChangeFormat(ERawImageFormat::BGRA8,EGammaSpace::sRGB);
    const FIntPoint Size(Frame.SizeX,Frame.SizeY);
    const auto Pixels=Frame.AsBGRA8();

    const auto HasBrightPixel=[&](const FVector& Position) {
        FVector2D Screen;
        if (!Player->ProjectWorldLocationToScreen(Position,Screen)) return false;
        const FIntPoint Center(FMath::RoundToInt(Screen.X),FMath::RoundToInt(Screen.Y));
        for (int32 Y=FMath::Max(0,Center.Y-3); Y<=FMath::Min(Size.Y-1,Center.Y+3); ++Y) {
            for (int32 X=FMath::Max(0,Center.X-3); X<=FMath::Min(Size.X-1,Center.X+3); ++X) {
                const FColor Pixel=Pixels[Y*Size.X+X];
                if (Pixel.R>160 && Pixel.G>160 && Pixel.B+10<Pixel.G) return true;
            }
        }
        return false;
    };
    int32 LitTanks=0;
    for (int32 Index=0; Index<Tanks->GetInstanceCount(); ++Index) {
        FTransform Tank;
        if (!Tanks->GetInstanceTransform(Index,Tank,true)) continue;
        for (const FVector& Offset : Headlamps) {
            if (HasBrightPixel(Tank.TransformPosition(Offset))) {
                ++LitTanks;
                break;
            }
        }
    }
    return LitTanks;
}
}

void ASiegeGameMode::VerifyCombat(TFunctionRef<void(const TCHAR*,bool)> Check) {
    Reset();
    Wave=2;
    SpawnHorde(3);
    Orcs[0].Kind=1; Orcs[0].Health=219.f; Orcs[0].Position={2100,0};
    Orcs[1].Kind=1; Orcs[1].Health=219.f; Orcs[1].Position={2350,0};
    Orcs[2].Kind=2; Orcs[2].Health=1.f;
    UpdateCrowd();
    Check(TEXT("damage fire stays off at 30 percent and never starts on copters"),
        TankDamageFire->GetInstanceCount()==0 && TankBurnSmoke.IsEmpty());
    Damage(0,1.f,1);
    Damage(1,1.f,1);
    UpdateCrowd();
    const float PreviousGameTime=GameTime;
    GameTime+=.25f;
    UpdateCrowd();
    Check(TEXT("Hunter tanks emit fire from several points and smoke below 30 percent"),
        TankDamageFire->GetInstanceCount()>=4 && TankDamageSmoke->GetInstanceCount()==2);
    auto FlameUp=[&]() {
        FTransform Transform;
        return TankDamageFire->GetInstanceTransform(0,Transform)?-Transform.GetUnitAxis(EAxis::Y):FVector::ZeroVector;
    };
    const FVector Standing=FlameUp();
    Orcs[0].Velocity={96,0};
    UpdateCrowd();
    const FVector Moving=FlameUp();
    const FVector ViewForward=Camera->GetForwardVector();
    auto DepthEdge=[&](const UInstancedStaticMeshComponent* Component,int32 Index,double Direction) {
        FTransform Transform;
        if (!Component->GetStaticMesh() || !Component->GetInstanceTransform(Index,Transform)) return Direction*1.e9;
        const FBoxSphereBounds Bounds=Component->GetStaticMesh()->GetBounds();
        const FVector Center=Transform.TransformPosition(Bounds.Origin);
        const FVector HalfExtent=Bounds.BoxExtent*Transform.GetScale3D().GetAbs();
        const FVector LocalView=Transform.InverseTransformVectorNoScale(ViewForward).GetAbs();
        return FVector::DotProduct(Center,ViewForward)+Direction*FVector::DotProduct(HalfExtent,LocalView);
    };
    const int32 BurnCount=TankDamageFire->GetInstanceCount();
    const double FirstTankFront=DepthEdge(TankBodies,0,-1.);
    const double SecondTankFront=DepthEdge(TankBodies,1,-1.);
    bool bFireInFront=BurnCount>=4;
    // Both targets are at the same effect detail level in this fixture.
    for (int32 Index=0; Index<BurnCount; ++Index) {
        bFireInFront&=DepthEdge(TankDamageFire,Index,1.)<(Index<BurnCount/2?FirstTankFront:SecondTankFront);
    }
    Check(TEXT("flames render in front of both tank bodies"),bFireInFront);
    Orcs[0].Velocity=FVector2f::ZeroVector;
    UpdateCrowd();
    Check(TEXT("tank flames bend against travel and rise upright after stopping"),
        Standing.Equals(Camera->GetUpVector(),.001) && Moving.X<Standing.X-.05 && FlameUp().Equals(Standing,.001));
    Orcs[1].Health=TankMaxHealth(Wave);
    Orcs[1].Velocity={0,96};
    UpdateCrowd();
    FTransform TankPose,WreckPose;
    const bool HadTank=TankBodies->GetInstanceTransform(1,TankPose);
    Damage(0,1000.f,1);
    const float FirstExpiry=GameTime+TankWreckBurnSeconds;
    GameTime+=1.f;
    Damage(1,1000.f,1);
    Damage(1,1000.f,1);
    UpdateCrowd();
    Check(TEXT("each destroyed Hunter leaves one burning TechFront wreck at its last pose"),
        HadTank && TankBodies->GetInstanceCount()==0 && HunterWrecks->GetInstanceCount()==2 &&
        HunterWrecks->GetInstanceTransform(1,WreckPose) && WreckPose.Equals(TankPose) &&
        TankDamageFire->GetInstanceCount()>=4 && TankBurnSmoke.Num()>=2);
    GameTime=FirstExpiry-1.f;
    UpdateCrowd();
    Check(TEXT("Hunter wrecks continue burning after the initial explosion window"),
        HunterWrecks->GetInstanceCount()==2 && TankDamageFire->GetInstanceCount()>=4);
    GameTime=FirstExpiry;
    UpdateCrowd();
    Check(TEXT("each wreck expires independently without moving the next wreck"),
        HunterWrecks->GetInstanceCount()==1 && HunterWrecks->GetInstanceTransform(0,WreckPose) &&
        WreckPose.Equals(TankPose) && TankDamageFire->GetInstanceCount()>=2);
    GameTime+=1.f;
    UpdateCrowd();
    Check(TEXT("Hunter wrecks disappear with their flames at 15 simulation seconds"),
        HunterWrecks->GetInstanceCount()==0 && TankWrecks.IsEmpty() && TankDamageFire->GetInstanceCount()==0);
    GameTime+=3.f;
    UpdateCrowd();
    Check(TEXT("expired tank smoke releases all instances"),TankDamageSmoke->GetInstanceCount()==0);
    GameTime=PreviousGameTime;
    Reset();Gold=100000;
    Check(TEXT("reset clears both Hunter wrecks and their fire"),
        HunterWrecks->GetInstanceCount()==0 && TankWrecks.IsEmpty() && TankDamageFire->GetInstanceCount()==0);
    TSet<const USoundWave*> ImpactAndDeathSamples;
    for (const USoundWave* Sound : {ArtilleryImpactSound.Get(), AirDefenseImpactSound.Get(),
         LaserImpactSound.Get(), ElectricImpactSound.Get(), InfantryDeathSound.Get(), CopterDeathSound.Get()}) {
        if (Sound && Sound->GetDuration() > 0) ImpactAndDeathSamples.Add(Sound);
    }
    Check(TEXT("artillery, air defense, lasers, electricity, infantry and copters have distinct impact or death sounds"),
        ImpactAndDeathSamples.Num() == 6);

    if (FAudioDevice* Device = GetWorld()->GetAudioDeviceRaw()) {
        auto ActiveCount = [Device](const USoundWave* Wave) {
            int32 Count = 0;
            FAudioThread::RunCommandOnAudioThread([Device, Wave, &Count] {
                Count = Algo::CountIf(Device->GetActiveSounds(), [Wave](const FActiveSound* Active) {
                    return Active->GetSound() == Wave;
                });
            });
            FAudioCommandFence Fence;
            Fence.BeginFence();
            Fence.Wait();
            return Count;
        };
        Build(0,3);
        SpawnHorde(1);
        Orcs[0].Kind=2;
        Orcs[0].Health=150.f;
        Orcs[0].Position={float(Pads[0].Position.X+400),float(Pads[0].Position.Y)};
        const auto* Shots=TowerShotSounds.Find(3);
        UpdateTowers(.11f);
        const bool LaunchOnly=Shots && !Shots->Variants.IsEmpty() && ActiveCount(Shots->Variants[0])==1 &&
            ActiveCount(AirDefenseImpactSound)==0 && ActiveCount(CopterDeathSound)==0 && Orcs[0].Health==150.f;
        UpdateWeaponFX(2.f);
        const bool Survived=Orcs[0].Alive && Orcs[0].Health<150.f && ActiveCount(AirDefenseImpactSound)==1 &&
            ActiveCount(CopterDeathSound)==0;
        UpdateTowers(TowerReload(3,1));
        UpdateWeaponFX(2.f);
        Damage(0,1000.f,3);
        Check(TEXT("air defense plays a launch, a sound per impact and one copter death sound only on a kill"),
            LaunchOnly && Survived && !Orcs[0].Alive && ActiveCount(AirDefenseImpactSound)==2 && ActiveCount(CopterDeathSound)==1);
        Reset();Gold=100000;
        SpawnHorde(1);
        const int32 PreviousInfantryDeaths=ActiveCount(InfantryDeathSound);
        Damage(0,1.f,1);
        const bool NoEarlyDeath=Orcs[0].Alive && ActiveCount(InfantryDeathSound)==PreviousInfantryDeaths;
        Damage(0,1000.f,1);
        Damage(0,1000.f,1);
        Check(TEXT("infantry death sound plays only when killed and does not repeat on a dead unit"),
            NoEarlyDeath && !Orcs[0].Alive && ActiveCount(InfantryDeathSound)==PreviousInfantryDeaths+1);
        Reset();Gold=100000;
    }
    bool AllTypes=true,AllTiers=true;
    for(int32 Kind=0;Kind<TowerTypes;++Kind) {
        AllTypes&=Build(Kind,Kind);int32 Previous=Pads[Kind].Parts.Num();
        for(int32 Tier=2;Tier<=MaxTowerLevel;++Tier) {
            const int32 Before=Gold;Upgrade(Kind);
            AllTiers&=Pads[Kind].Level==Tier&&Gold==Before-100*(Tier-1)&&Pads[Kind].Parts.Num()>Previous&&
                TowerDamage(Kind,Tier)>TowerDamage(Kind,Tier-1)&&TowerRange(Kind,Tier)>TowerRange(Kind,Tier-1)&&TowerReload(Kind,Tier)<TowerReload(Kind,Tier-1);
            Previous=Pads[Kind].Parts.Num();
        }
        const int32 Before=Gold;Upgrade(Kind);AllTiers&=Gold==Before&&Pads[Kind].Level==4;
    }
    Check(TEXT("all eight tower types build"),AllTypes);
    Check(TEXT("each tower has three paid visible upgrades with stronger stats and a cap"),AllTiers);
    Check(TEXT("invalid type cannot build or start placement"),!Build(8,TowerTypes));
    const int32 ExpectedShotCounts[TowerTypes]={0,3,1,2,1,1,1,0};
    TSet<const USoundWave*> LoadedShots;
    bool AllShotSounds=true,ShotSoundsCycle=true;
    for(int32 Kind=0;Kind<TowerTypes;++Kind) {
        Reset();Gold=100000;Build(0,Kind);SpawnHorde(3);
        for(int32 I=0;I<3;++I){auto& O=Orcs[I];O.Position=FVector2f(Pads[0].Position.X+400+I*18,Pads[0].Position.Y);O.Kind=I;O.Health=10000;}
        const auto* Shots=TowerShotSounds.Find(Kind);
        const int32 ExpectedShots=ExpectedShotCounts[Kind];
        AllShotSounds&=ExpectedShots>0 ? Shots&&Shots->Variants.Num()==ExpectedShots : !Shots;
        if(Shots)for(const auto& Sound:Shots->Variants) {
            AllShotSounds&=Sound&&Sound->Duration>0;
            LoadedShots.Add(Sound.Get());
        }
        UpdateTowers(.11f);
        const bool Delayed=Kind==0||Kind==1||Kind==3||Kind==7;
        if(Delayed)Check(*FString::Printf(TEXT("type %d projectile does not deal early damage"),Kind),Orcs[0].Health==10000&&Orcs[1].Health==10000&&Orcs[2].Health==10000);
        UpdateWeaponFX(4);
        const float Hit=10000-TowerDamage(Kind,1);
        const bool Splash=Kind==1||Kind==5;
        const bool OK=Kind==3?FMath::IsNearlyEqual(Orcs[2].Health,Hit)&&Orcs[0].Health==10000&&Orcs[1].Health==10000:
            FMath::IsNearlyEqual(Orcs[1].Health,Hit)&&Orcs[2].Health==10000&&(Splash?FMath::IsNearlyEqual(Orcs[0].Health,Hit):Orcs[0].Health==10000);
        Check(*FString::Printf(TEXT("type %d applies exact damage with correct ground air and splash isolation"),Kind),OK);
        if(ExpectedShots>1) {
            ShotSoundsCycle&=Pads[0].NextShotSound==1;
            UpdateTowers(.01f);
            ShotSoundsCycle&=Pads[0].NextShotSound==1;
            for(int32 Shot=2;Shot<=ExpectedShots+1;++Shot) {
                UpdateTowers(TowerReload(Kind,1));
                ShotSoundsCycle&=Pads[0].NextShotSound==Shot%ExpectedShots;
            }
        }
    }
    Check(TEXT("all nine distinct TechFront shot sounds load and neither machine gun uses them"),AllShotSounds&&LoadedShots.Num()==9);
    Check(TEXT("artillery and air defense cycle shot sounds only when firing"),ShotSoundsCycle);
    Reset();StartWave();SpawnHorde(96);UpdateCrowd();
    int32 Tanks=0,Air=0;TSet<int32> Ids;
    for(const auto& O:Orcs){Tanks+=O.Kind==1;Air+=O.Kind==2;Ids.Add(O.Id);}
    Check(TEXT("regular waves contain infantry Hunter tanks and airborne copters with unique IDs"),Tanks==4&&Air==8&&Ids.Num()==96);
    bool AtEntrance=Orcs.Num()==96;
    for(const auto& O:Orcs) {
        if(O.Kind==2)continue;
        const float Offset=O.Position.X-MapEntranceX;
        if(IsTank(O.Kind)) {
            AtEntrance&=Offset>=45.f-TankGap&&Offset<=110.f;
        } else {
            AtEntrance&=Offset>=45.f&&Offset<=110.f&&
                FMath::Abs(O.Position.Y-RoadCenter(O.Position.X))<=105.f+.01f&&Directions[Cell(O.Position)].X>0;
        }
    }
    Check(TEXT("ground units enter at the left end of the road with a forward route"),AtEntrance);
    Check(TEXT("original 3D tank and aircraft meshes render independently of infantry sprites"),TankBodies->GetInstanceCount()==Tanks&&Copters->GetInstanceCount()==Air&&TankBodies->GetStaticMesh()&&Copters->GetStaticMesh());
    const FVector AirAt=EnemyLocation(Orcs[8]);Check(TEXT("copters fly above the terrain"),AirAt.Z-Height(AirAt.X,AirAt.Y)>300);
    const float AirHP=Orcs[8].Health;
    for(int32 Kind:{0,1,2,4,5})Damage(8,9999,Kind);
    Check(TEXT("ground weapons cannot damage copters even through direct damage entry"),Orcs[8].Alive&&Orcs[8].Health==AirHP);
    Reset();StartWave();
    for(int32 Batch:{9,12,12,12,12,12}) {
        SpawnHorde(Batch);
        Simulate(.025f);
    }
    bool AirGrid=true;
    int32 AirSlot=0;
    const float GridFrontX=MapEntranceX+65.f+CopterSpeed*.15f;
    for(const auto& O:Orcs)if(O.Kind==2) {
        const FVector Expected(GridFrontX-(AirSlot/CopterColumns)*CopterSpacing,
            (AirSlot%CopterColumns-1)*CopterSpacing,CopterAltitude);
        AirGrid&=EnemyLocation(O).Equals(Expected,.01);
        ++AirSlot;
    }
    Check(TEXT("copters from different spawn ticks fly in three equally spaced columns and rows"),AirGrid&&AirSlot==6);
    Reset();StartBonusTankWave();
    bool QueuedAtEntrance=BonusTankWave&&Wave==0&&Orcs.Num()==12;
    for(int32 I=0;I<Orcs.Num();++I) {
        const auto& O=Orcs[I];
        QueuedAtEntrance&=IsTank(O.Kind)&&O.TankLane==I%3&&O.Position.X==MapEntranceX+65.f-(I/3)*TankGap;
    }
    Simulate(.25f);
    Check(TEXT("bonus Hunter columns queue at the left entrance and advance towards the fort"),
        QueuedAtEntrance&&Orcs[0].Position.X>MapEntranceX+65.f&&Orcs[1].Position.X>MapEntranceX+65.f&&
        Orcs[2].Position.X>MapEntranceX+65.f);
    Reset();SpawnHorde(3);
    const FTransform TrailCamera = Camera->GetComponentTransform();
    Camera->SetWorldLocation(FVector(2600, 400, 900));
    Orcs[0].Kind=2; Orcs[0].Position={2000.f, 104.f}; Orcs[0].Velocity={20.f, -130.f};
    Orcs[1].Kind=1; Orcs[1].Position={2000.f, 0.f};
    Orcs[2].Kind=1; Orcs[2].Position={2000.f, -185.f};
    const FVector AirStart=EnemyLocation(Orcs[0]);
    for (int32 Step=0; Step<160; ++Step) Simulate(.025f);
    const FVector AirEnd=EnemyLocation(Orcs[0]);
    DrawVehicleTrails();
    Check(TEXT("copters fly straight at constant altitude even with lateral velocity from an older save"),
        FMath::IsNearlyEqual(AirEnd.X-AirStart.X, CopterSpeed*4., .1) && AirEnd.Y==AirStart.Y && AirEnd.Z==AirStart.Z);
    const auto* AirSection=AirTrailMesh->GetProcMeshSection(0);
    const auto* DustSection=TankDustMesh->GetProcMeshSection(0);
    const auto* TrackSection=TankTrackMesh->GetProcMeshSection(0);
    bool BothTankLanes=false;
    if (TrackSection) {
        bool CenterLaneTracks=false, LeftLaneTracks=false;
        for (const auto& Vertex : TrackSection->ProcVertexBuffer) {
            const FVector& At=Vertex.Position;
            CenterLaneTracks|=FMath::Abs(At.Y)<42.;
            LeftLaneTracks|=FMath::Abs(At.Y+185.)<42.;
        }
        BothTankLanes=CenterLaneTracks && LeftLaneTracks;
    }
    Check(TEXT("copters emit air trails and Hunters emit dust and ground tracks in both lanes"),
        AirSection && !AirSection->ProcIndexBuffer.IsEmpty() && DustSection && !DustSection->ProcIndexBuffer.IsEmpty() && BothTankLanes);
    bool DustAtTrackCenters = !TankDust.IsEmpty();
    uint32 DustSides[2] = {};
    for (const auto& Puff : TankDust) {
        const int32 Lane = Puff.Origin.Y > -92.5 ? 0 : 1;
        const auto& Tank = Orcs[Lane + 1];
        const double Age = VehicleTrailTime - Puff.BirthTime;
        const double TankCenter = Tank.Position.X - Tank.Velocity.X * Age;
        const double AcrossTrack = Puff.Origin.Y - Tank.Position.Y;
        DustAtTrackCenters &= FMath::IsNearlyEqual(Puff.Origin.X, TankCenter, .1) &&
            FMath::IsNearlyEqual(FMath::Abs(AcrossTrack), 41., .01);
        DustSides[Lane] |= AcrossTrack < 0. ? 1u : 2u;
    }
    Check(TEXT("dust starts beside both treads halfway along the hull in each lane"),
        DustAtTrackCenters && DustSides[0] == 3 && DustSides[1] == 3);
    const FVector FirstMark=TankTracks.IsEmpty()?FVector::ZeroVector:TankTracks.First().Corners[0];
    const int32 MarkCount=TankTracks.Num(), DustCount=TankDust.Num();
    RecordVehicleTrail(Orcs[1], Orcs[1].Position, .1f);
    Check(TEXT("stopped tanks add no marks or dust and existing marks stay on the terrain"),
        MarkCount>0 && TankTracks.Num()==MarkCount && TankDust.Num()==DustCount &&
        FMath::IsNearlyEqual(FirstMark.Z-Height(FirstMark.X, FirstMark.Y), 1.25, .01));
    UpdateCrowd();
    FTransform TankBefore, TankAfter, TankPrevious;
    const bool HadTankTransform=TankBodies->GetInstanceTransform(0,TankBefore);
    Simulate(.025f);UpdateCrowd();
    const bool HasTankTransform=TankBodies->GetInstanceTransform(0,TankAfter);
    Check(TEXT("moving Hunters provide their previous rendered transform for temporal antialiasing"),
        HadTankTransform && HasTankTransform &&
        TankBodies->GetInstancePrevTransform(0,TankPrevious) && TankPrevious.Equals(TankBefore) &&
        TankAfter.GetLocation().X>TankBefore.GetLocation().X);
    const bool HadHunterDetail=TankBodies->bRenderCustomDepth;
    RefreshCombatMeshes();
    Check(TEXT("Hunter motion history settles when the same tank pose is rendered again"),
        HasTankTransform && TankBodies->GetInstancePrevTransform(0,TankPrevious) && TankPrevious.Equals(TankAfter));
    Check(TEXT("Hunter detail correction applies to moving poses only"),HadHunterDetail&&!TankBodies->bRenderCustomDepth);
    for (auto& Orc : Orcs) Orc.Alive=false;
    Simulate(2.5f);DrawVehicleTrails();
    Check(TEXT("emitted air and dust dissipate after a unit is gone while the tread marks linger"),
        AirTrails.IsEmpty() && TankDust.IsEmpty() && !TankTracks.IsEmpty() && TankTracks.First().Corners[0]==FirstMark);
    const FLinearColor CopterPaint=CombatModelMaterials[1]->K2_GetVectorParameterValue(TEXT("Team"));
    Check(TEXT("copter uses the neutral gray paint palette"),
        CopterPaint.R>.30f && FMath::Abs(CopterPaint.B-CopterPaint.R)<.05f);
    Camera->SetWorldTransform(TrailCamera);
    Reset();
    Check(TEXT("reset clears all vehicle trails"), AirTrails.IsEmpty() && TankTracks.IsEmpty() && TankDust.IsEmpty());
    const FRandomStream SavedExplosionRandom = TankExplosionRandom;
    TankExplosionRandom.Initialize(61);
    SpawnHorde(24);
    bool OneExplosionPerTank = Orcs.Num() == 24;
    TSet<const USoundWave*> TankSamples;
    for (const USoundWave* Sound : TankDeathSounds) if (Sound && Sound->GetDuration() > 0) TankSamples.Add(Sound);
    bool DeathSoundsRotate = TankSamples.Num() == 4;
    for (int32 Index = 0; Index < Orcs.Num(); ++Index) {
        Orcs[Index].Kind = 1;
        const int32 PreviousSound = NextTankDeathSound;
        Damage(Index, 1, 0);
        OneExplosionPerTank &= ActiveCombatExplosions.Num() == Index;
        DeathSoundsRotate &= NextTankDeathSound == PreviousSound;
        Damage(Index, 100000, 0);
        Damage(Index, 100000, 0);
        OneExplosionPerTank &= ActiveCombatExplosions.Num() == Index + 1;
        DeathSoundsRotate &= NextTankDeathSound == (PreviousSound + 1) % 4;
    }
    TSet<const UNiagaraSystem*> UsedExplosionSystems;
    for (const auto& Entry : ActiveCombatExplosions) UsedExplosionSystems.Add(Entry.Key->GetAsset());
    Check(TEXT("tanks spawn one of the two Hunter Niagara systems only when killed"),
        OneExplosionPerTank && UsedExplosionSystems.Num() == 2 &&
        UsedExplosionSystems.Contains(TankExplosionSystems[0]) && UsedExplosionSystems.Contains(TankExplosionSystems[1]) &&
        Effects.IsEmpty() && Kills == 24 && Alive == 0);
    auto HasOnlyEmitters = [](const UNiagaraSystem* System, std::initializer_list<FName> Names) {
        if (!System || System->GetNumEmitters() != static_cast<int32>(Names.size())) return false;
        const auto& Handles = System->GetEmitterHandles();
        for (const FName Name : Names) {
            if (!Handles.ContainsByPredicate([Name](const FNiagaraEmitterHandle& Handle) {
                return Handle.GetIsEnabled() && Handle.GetName() == Name;
            })) return false;
        }
        return true;
    };
    Check(TEXT("both Hunter effects contain only the original fireball emitter"),
        HasOnlyEmitters(TankExplosionSystems[0], {TEXT("NE_Fireball01001")}) &&
        HasOnlyEmitters(TankExplosionSystems[1], {TEXT("NE_Fireball01001")}));
    Check(TEXT("tank kills rotate among four original Tech Front sound samples"), DeathSoundsRotate);
    Reset();
    TankExplosionRandom = SavedExplosionRandom;
    Check(TEXT("reset releases every active combat explosion"), ActiveCombatExplosions.IsEmpty());
    const FVector Impact = WorldAt(1800, 0, 15.f);
    SpawnHorde(4);
    const FVector2f ImpactXY(Impact.X, Impact.Y);
    const FVector2f Offsets[] = {{209, 0}, {0, 210}, {0, 211}, {0, 0}};
    for (int32 Index = 0; Index < 4; ++Index) {
        Orcs[Index].Kind = Index == 3 ? 2 : 0;
        Orcs[Index].Position = ImpactXY + Offsets[Index];
        Orcs[Index].Health = 100.f;
    }
    // An in-flight projectile saved before the balance change carried a radius of 300.
    Effects.Add({Impact + FVector(0, 0, 100), Impact, .5f, .5f, 1, 25.f, 0, 300});
    UpdateWeaponFX(.1f);
    const bool NoEarlyExplosion = ActiveCombatExplosions.IsEmpty();
    UpdateWeaponFX(.5f);
    const UNiagaraComponent* ArtilleryImpact = ActiveCombatExplosions.Num() == 1 ?
        ActiveCombatExplosions.CreateConstIterator().Key().Get() : nullptr;
    Check(TEXT("artillery ground impact spawns the archive fireball and all three refraction layers"), NoEarlyExplosion &&
        ArtilleryImpact && ArtilleryImpact->GetAsset() == ArtilleryExplosion &&
        ArtilleryImpact->GetComponentLocation().Equals(Impact) &&
        HasOnlyEmitters(ArtilleryExplosion, {TEXT("NE_Fireball01"), TEXT("NE_Ref_Dish"), TEXT("NE_Ref_Dish001"), TEXT("ChromaLine")}));
    const bool CorrectDamage = Orcs[0].Health == 75.f && Orcs[1].Health == 75.f &&
        Orcs[2].Health == 100.f && Orcs[3].Health == 100.f;
    Check(TEXT("artillery damage and refraction share the 210 cm radius at the impact point"), ArtilleryImpact &&
        ArtilleryImpact->GetCustomPrimitiveData().Data.Num() >= 3 &&
        ArtilleryImpact->GetCustomPrimitiveData().Data[0] == ImpactXY.X &&
        ArtilleryImpact->GetCustomPrimitiveData().Data[1] == ImpactXY.Y &&
        ArtilleryImpact->GetCustomPrimitiveData().Data[2] == 210.f && CorrectDamage);
    Reset();
    SpawnHorde(1);
    Orcs[0].Kind = 2;
    const FVector CopterAt = EnemyLocation(Orcs[0]);
    Damage(0, 100000, 3);
    const UNiagaraComponent* CopterBurst = ActiveCombatExplosions.Num() == 1 ?
        ActiveCombatExplosions.CreateConstIterator().Key().Get() : nullptr;
    Check(TEXT("a destroyed copter spawns its quick burst at its airborne position"), CopterBurst &&
        CopterBurst->GetAsset() == CopterFireball && CopterBurst->GetComponentLocation().Equals(CopterAt) &&
        HasOnlyEmitters(CopterFireball, {TEXT("NE_Fireball01001")}));
    Reset();
    bool SourceMaps=true;
    for(auto M:CombatModelMaterials)for(const TCHAR* Channel:{TEXT("Color"),TEXT("Surface"),TEXT("NormalMap")}) {
        auto* T=Cast<UTexture2D>(M->K2_GetTextureParameterValue(Channel));SourceMaps&=T&&T->GetSizeX()<=2048&&T->GetSizeY()<=2048;
    }
    Check(TEXT("original model colour emission and normal maps are present within 2048px"),SourceMaps);
    const FLinearColor MissileTeam=CombatModelMaterials.Last()->K2_GetVectorParameterValue(TEXT("Team"));
    Check(TEXT("EDF missile markings use the blue team palette"),MissileTeam.B>MissileTeam.G&&MissileTeam.G>MissileTeam.R);
    bool CheapLODs=true;
    for(auto* Component:{TankBodies.Get(),HunterWrecks.Get(),Copters.Get(),Missiles.Get()}) {
        const UStaticMesh* Mesh=Component->GetStaticMesh();const auto* Render=Mesh->GetRenderData();
        CheapLODs&=Render->LODResources.Num()==3;
        if(Render->LODResources.Num()==3)CheapLODs&=Render->LODResources[1].GetNumTriangles()<=Render->LODResources[0].GetNumTriangles()*.35f&&Render->LODResources[2].GetNumTriangles()<=Render->LODResources[0].GetNumTriangles()*.12f;
    }
    Check(TEXT("each real 3D model has medium and distant geometry budgets below 35 and 12 percent"),CheapLODs);
    const UStaticMesh* HunterMesh = TankBodies->GetStaticMesh();
    const auto* HunterRenderData = HunterMesh->GetRenderData();
    FMinimalViewInfo MapView;
    Camera->GetCameraView(0, MapView);
    MapView.AspectRatio = 16.f / 9.f;
    const FMatrix MapProjection = MapView.CalculateProjectionMatrix();
    const float HunterRadius = HunterMesh->GetBounds().SphereRadius * TankTransform(FSiegeOrc()).GetScale3D().X;
    const float MapScreenSize = ComputeBoundsScreenSize(FVector::ZeroVector, HunterRadius,
        FVector(7000, 0, 0), MapProjection);
    Check(TEXT("Hunter uses the source geometry at normal map zoom"),
        MapScreenSize >= HunterRenderData->ScreenSize[1].Default);
    const auto& HunterLODs = HunterRenderData->LODResources;
    const FBox3f MuzzleBand(FVector3f(34.85f, -2.4f, 15.8f), FVector3f(36.2f, 2.4f, 20.5f));
    bool FullMuzzle = HunterLODs.Num() == 3;
    bool StableSilhouette = FullMuzzle;
    FBox3f OriginalBounds(ForceInit);
    for (const FStaticMeshLODResources& LOD : HunterLODs) {
        const auto& Positions = LOD.VertexBuffers.PositionVertexBuffer;
        FBox3f Tip(ForceInit);
        FBox3f Bounds(ForceInit);
        for (uint32 Index=0; Index<Positions.GetNumVertices(); ++Index) {
            const FVector3f Position = Positions.VertexPosition(Index);
            Bounds += Position;
            if (MuzzleBand.IsInside(Position))
                Tip += Position;
        }
        FullMuzzle &= Tip.IsValid && Tip.GetSize().Y > 1.8f && Tip.GetSize().Z > 1.8f;
        if (!OriginalBounds.IsValid)
            OriginalBounds = Bounds;
        StableSilhouette &= Bounds.IsValid && Bounds.Min.Equals(OriginalBounds.Min, 1.2f) &&
            Bounds.Max.Equals(OriginalBounds.Max, 1.2f);
    }
    Check(TEXT("Hunter barrel reaches its full muzzle length at every camera LOD"),FullMuzzle);
    Check(TEXT("Hunter LODs preserve the original model bounds"),StableSilhouette);
    Reset();SpawnHorde(6);
    for(int32 I=0;I<Orcs.Num();++I){Orcs[I].Kind=1;Orcs[I].Position=FVector2f(2000+(I/3)*360,((I%3)-1)*185);}
    const FTransform SavedCamera=Camera->GetComponentTransform();
    const FVector LightTarget=WorldAt(2200,0,40),LightEye=LightTarget+FVector(1050,600,850);
    Camera->SetWorldLocationAndRotation(LightEye,(LightTarget-LightEye).Rotation());
    const auto IsLit=[](auto L){return L->IsVisible();};
    const auto LensGlowsMatchTanks=[&]() {
        if (TankBodies->GetInstanceCount()!=6 || TankLensGlows->GetInstanceCount()!=12 || HeadlampOffsets.Num()!=2)
            return false;
        for (int32 Index=0; Index<6; ++Index) {
            FTransform Tank;
            if (!TankBodies->GetInstanceTransform(Index,Tank,true)) return false;
            for (int32 Side=0; Side<2; ++Side) {
                FTransform Glow;
                if (!TankLensGlows->GetInstanceTransform(Index*2+Side,Glow,true) ||
                    FVector::Dist(Glow.GetLocation(),Tank.TransformPosition(HeadlampOffsets[Side]))>1. ||
                    Glow.GetScale3D().X<=0) return false;
            }
        }
        return true;
    };
    UpdateWeather(2.f);
    RefreshCombatMeshes();
    UpdateTankHeadlights();
    Check(TEXT("each Hunter has two emissive lenses in daylight"),LensGlowsMatchTanks());
    Check(TEXT("Hunter headlights do not illuminate the ground in daylight"),Algo::CountIf(HeadlightLights,IsLit)==0);
    SetRainyWeather(true);
    UpdateWeather(.25f);
    UpdateTankHeadlights();
    Check(TEXT("Hunter ground lights wait for the rain to darken the scene"),Algo::CountIf(HeadlightLights,IsLit)==0);
    UpdateWeather(RainBuildUpSeconds-.25);
    RefreshCombatMeshes();
    UpdateTankHeadlights();
    Check(TEXT("the same Hunter lenses stay lit in dark rain"),LensGlowsMatchTanks());
    Check(TEXT("six visible Hunters each have two short soft ground lights in dark rain"),HeadlampOffsets.Num()==2&&
        Algo::CountIf(HeadlightLights,IsLit)==12&&Algo::CountIf(HeadlightLights,[](auto L){
            return L->IsVisible()&&L->IntensityUnits==ELightUnits::Lumens&&L->Intensity>0.f&&L->Intensity<20.f&&
                L->AttenuationRadius<250.f&&L->InnerConeAngle<L->OuterConeAngle*.25f;
        })==12);
    Camera->SetWorldRotation((LightEye-LightTarget).Rotation());
    UpdateTankHeadlights();
    Check(TEXT("tank spotlights turn off when their reach is outside the camera view"),Algo::CountIf(HeadlightLights,IsLit)==0);
    Camera->SetWorldRotation((LightTarget-LightEye).Rotation());
    UpdateTankHeadlights();
    Paused=true;
    SetRainyWeather(false);
    UpdateWeather(.1f);
    Check(TEXT("switching to day extinguishes the ground lights even while paused"),Algo::CountIf(HeadlightLights,IsLit)==0);
    UpdateWeather(2.f);
    const FVector RearEye=LightTarget+FVector(-1050,600,850);
    Camera->SetWorldLocationAndRotation(RearEye,(LightTarget-RearEye).Rotation());
    RefreshCombatMeshes();
    Check(TEXT("Hunter front lens glows are hidden from behind"),TankLensGlows->GetInstanceCount()==0);
    Camera->SetWorldTransform(SavedCamera);
    Reset();Gold=100000;Build(0,3);SpawnHorde(2);
    for(int32 I=0;I<2;++I){Orcs[I].Kind=2;Orcs[I].Health=10000;Orcs[I].Position=FVector2f(Pads[0].Position.X+400+I*18,Pads[0].Position.Y);}
    UpdateTowers(.11f);const int32 Victim=1;Damage(Victim,20000,3);UpdateCrowd();
    UpdateWeaponFX(5);
    Check(TEXT("missile never damages another copter after its target dies and indices compact"),Orcs.Num()==1&&Orcs[0].Health==10000);
    Reset();Gold=100000;Build(0,3);SpawnHorde(1);
    Orcs[0].Kind=2;Orcs[0].Health=10000;
    Orcs[0].Position=FVector2f(Pads[0].Position.X+850,Pads[0].Position.Y+420);
    UpdateTowers(.11f);
    const auto* Shot=Effects.FindByPredicate([](const FSiegeEffect& E){return E.Kind==5;});
    const float Flight=Shot?Shot->MaxLife:0;
    UpdateWeaponFX(Flight*.54f);
    FTransform Rocket,Flame;
    const auto* Wake=MissileWakeMesh->GetProcMeshSection(0);
    constexpr int32 RingSides=FSiegeMissileWakePoint::RingSides;
    const bool Joined=Wake&&Wake->ProcVertexBuffer.Num()>=2*RingSides
        &&Wake->ProcVertexBuffer.Num()%RingSides==0
        &&Wake->ProcIndexBuffer.Num()==(Wake->ProcVertexBuffer.Num()/RingSides-1)*RingSides*6;
    auto RingCenter=[](const FProcMeshSection& Section) {
        return (Section.ProcVertexBuffer[0].Position+Section.ProcVertexBuffer[RingSides/2].Position)*.5;
    };
    const FVector FirstPoint=Joined?RingCenter(*Wake):FVector::ZeroVector;
    Check(TEXT("the joined missile wake has a round cross section"),
        Joined&&FVector::CrossProduct(Wake->ProcVertexBuffer[0].Position-FirstPoint,
                                     Wake->ProcVertexBuffer[RingSides/4].Position-FirstPoint).SizeSquared()>1);
    const bool InFlight=Missiles->GetInstanceTransform(0,Rocket,true)&&WeaponFX->GetInstanceTransform(0,Flame,true)
        &&Joined&&CombatSmoke->GetInstanceCount()==0;
    const FVector FlameStart=Flame.GetLocation()+Flame.GetUnitAxis(EAxis::X)*Flame.GetScale3D().X*50;
    Check(TEXT("EDF engine flame starts at the model nozzle and emits a smoke trail"),
        InFlight&&FlameStart.Equals(Rocket.TransformPosition(FVector(-7.382991,0,1.209602)),.1));
    Orcs[0].Position.Y+=130;
    UpdateWeaponFX(0);
    FTransform Retargeted;
    const auto* RetargetedWake=MissileWakeMesh->GetProcMeshSection(0);
    Check(TEXT("guidance moves the rocket while emitted smoke stays in world space"),
        InFlight&&Missiles->GetInstanceTransform(0,Retargeted,true)&&RetargetedWake&&RetargetedWake->ProcVertexBuffer.Num()>=RingSides
        &&FVector::DistSquared(Rocket.GetLocation(),Retargeted.GetLocation())>100
        &&RingCenter(*RetargetedWake).Equals(FirstPoint,.1));
    UpdateWeaponFX(Flight*.46f+.075f);
    const auto* LingeringWake=MissileWakeMesh->GetProcMeshSection(0);
    Check(TEXT("the continuous smoke volume lingers after impact"),
        Missiles->GetInstanceCount()==0&&LingeringWake&&!LingeringWake->ProcIndexBuffer.IsEmpty());
    UpdateWeaponFX(1.7f);
    const auto* ExpiredWake=MissileWakeMesh->GetProcMeshSection(0);
    Check(TEXT("missile wake fully dissipates"),MissileWakes.IsEmpty()&&(!ExpiredWake||ExpiredWake->ProcIndexBuffer.IsEmpty()));
    FString SaveDir;
    if(FParse::Value(FCommandLine::Get(),TEXT("SiegeSaveDir="),SaveDir)&&!IFileManager::Get().FileExists(*SaveSlotPath(3))) {
        Reset();Gold=100000;Wave=2;SpawnHorde(48);Build(0,5);Upgrade(0);Upgrade(0);Upgrade(0);
        Effects.Add({EnemyLocation(Orcs[0]),EnemyLocation(Orcs[8]),.3f,.6f,5,75,Orcs[8].Id,0});
        const bool Saved=SaveSlot(3);Reset();const bool Loaded=LoadSlot(3);
        int32 LoadedTanks=0,LoadedAir=0;for(const auto& O:Orcs){LoadedTanks+=O.Kind==1;LoadedAir+=O.Kind==2;}
        Check(TEXT("save load preserves enemy classes stable projectile targets and fourth tower level"),Saved&&Loaded&&LoadedTanks==2&&LoadedAir==4&&Pads[0].Kind==5&&Pads[0].Level==4&&Effects.Num()==1&&Effects[0].TargetId==Orcs[8].Id);
        SpawnHorde(9);
        Check(TEXT("a resumed wave continues filling the same copter row"),Loaded&&Orcs.IsValidIndex(56)&&
            Orcs[56].Kind==2&&Orcs[56].Position.Equals(Orcs[44].Position+FVector2f(0,CopterSpacing),.01f));
        IFileManager::Get().Delete(*SaveSlotPath(3));
        Reset();StartBonusTankWave();
        // Earlier saves identify this wave through its serialized enemy kind.
        BonusTankWave=false;
        for(auto& Orc:Orcs)Orc.Kind=3;
        const bool SavedLegacyTank=SaveSlot(3);
        Reset();
        const bool LoadedLegacyTank=LoadSlot(3);
        Check(TEXT("saved legacy tanks load as Hunter meshes and preserve the bonus wave and lanes"),
            SavedLegacyTank&&LoadedLegacyTank&&BonusTankWave&&Alive==12&&Orcs[0].Kind==1&&
            Orcs[0].TankLane==0&&TankBodies->GetInstanceCount()==12);
        IFileManager::Get().Delete(*SaveSlotPath(3));
    }
    Reset();VerifyVeterancy(Check);
}

void ASiegeGameMode::ReviewCombat() {
    static int32 Shot=-1;static double Last=0;static bool Captured=false,Passed=true;
    static FString Dir;
    static TArray<TSharedPtr<FJsonValue>> Checks;
    const double Now=FPlatformTime::Seconds();
    const auto Check=[](const TCHAR* Name,bool OK){auto C=MakeShared<FJsonObject>();C->SetStringField(TEXT("name"),Name);C->SetBoolField(TEXT("passed"),OK);Checks.Add(MakeShared<FJsonValueObject>(C));Passed&=OK;UE_LOG(LogTemp,Display,TEXT("COMBAT CHECK %s: %s"),Name,OK?TEXT("PASS"):TEXT("FAIL"));};
    const auto WriteChecks=[] {
        auto Report=MakeShared<FJsonObject>();Report->SetBoolField(TEXT("passed"),Passed);Report->SetArrayField(TEXT("checks"),Checks);FString JSON;
        auto Writer=TJsonWriterFactory<>::Create(&JSON);FJsonSerializer::Serialize(Report,Writer);FFileHelper::SaveStringToFile(JSON,*(Dir/TEXT("CombatChecks.json")));
    };
    if(Shot==-1) {
        if(!FParse::Value(FCommandLine::Get(),TEXT("SiegeVerificationDir="),Dir)||!FPaths::ConvertRelativePathToFull(Dir).StartsWith(TEXT("F:/"))) {FPlatformMisc::RequestExitWithStatus(false,1);return;}
        IFileManager::Get().MakeDirectory(*Dir,true);
        VerifyCombat(Check);
        WriteChecks();
        Shot=0;
    }
    const TCHAR* Names[]={TEXT("Guardian"),TEXT("Artillery"),TEXT("Giant"),TEXT("AntiAir"),TEXT("Fortress"),TEXT("Commander"),TEXT("Tiers"),TEXT("Army"),TEXT("Overview"),TEXT("Headlights"),TEXT("AntiAirClose"),TEXT("AntiAirWake"),TEXT("CopterTrail"),TEXT("TankTracksAndDust"),TEXT("TankBurn"),TEXT("TankBurnMoving"),TEXT("HeadlightsDay"),TEXT("TankTracksAndDustSide"),TEXT("BurningHunterWreck"),TEXT("HunterMapDay"),TEXT("HunterMapRain")};
    constexpr int32 PerformanceShot=UE_ARRAY_COUNT(Names);
    constexpr int32 MapRainShot=PerformanceShot-1;
    constexpr int32 MapDayShot=MapRainShot-1;
    constexpr int32 BurningWreckShot=MapDayShot-1;
    constexpr int32 SideDustShot=BurningWreckShot-1;
    constexpr int32 DayHeadlightsShot=SideDustShot-1;
    if(Shot==PerformanceShot) {
        static double Begin=0,Previous=0;static TArray<float> Frames;
        if(Begin==0) {
            Reset();DesignPhoto=false;Stress=true;Lives=1000000;Gold=100000;SpawnHorde(8000,true);
            for(int32 I=0;I<Orcs.Num();++I){Orcs[I].Kind=I<4000?0:I<6000?1:2;Orcs[I].Health=1000000;}
            for(int32 I=0;I<Pads.Num();++I)Build(I,I%TowerTypes);
            const FVector Target(2400,0,0),Eye(3150,4000,5700);Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
            SetRainyWeather(true);UpdateWeather(SurfaceSoakSeconds);
            Begin=Previous=Now;UpdateCrowd();return;
        }
        const float Frame=Now-Previous;Previous=Now;
        if(Now-Begin>2)Frames.Add(Frame*1000);
        const float Dt=FMath::Min(Frame,.05f);GameTime+=Dt;Simulate(Dt);UpdateTowers(Dt);UpdateCrowd();DrawVehicleTrails();UpdateWeaponFX(Dt);
        if(Now-Begin>10) {
            double Mean=0;for(float F:Frames)Mean+=F;Mean/=FMath::Max(1,Frames.Num());Frames.Sort();
            auto R=MakeShared<FJsonObject>();R->SetNumberField(TEXT("units"),Alive);R->SetNumberField(TEXT("infantry"),4000);
            R->SetNumberField(TEXT("real_tank_instances"),TankBodies->GetInstanceCount());R->SetNumberField(TEXT("real_copter_instances"),Copters->GetInstanceCount());
            R->SetNumberField(TEXT("mean_fps"),1000/Mean);R->SetNumberField(TEXT("p95_frame_ms"),Frames[FMath::Min(Frames.Num()-1,FMath::FloorToInt(Frames.Num()*.95f))]);
            const int32 LitHeadlights=Algo::CountIf(HeadlightLights,[](auto L){return L->IsVisible();});
            R->SetNumberField(TEXT("simulation_ms"),SimMilliseconds);R->SetNumberField(TEXT("real_headlights"),LitHeadlights);
            R->SetNumberField(TEXT("weapon_light_budget"),CombatLights.Num());R->SetStringField(TEXT("gpu"),FPlatformMisc::GetPrimaryGPUBrand());
            bool Finite=true;for(const auto& O:Orcs)Finite&=!O.Position.ContainsNaN()&&!O.Velocity.ContainsNaN();
            const bool OK=Finite&&Alive==8000&&TankBodies->GetInstanceCount()==2000&&Copters->GetInstanceCount()==2000&&LitHeadlights==8&&Frames.Num()>10;
            R->SetBoolField(TEXT("all_positions_and_velocities_finite"),Finite);
            R->SetBoolField(TEXT("passed"),OK);FString JSON;auto W=TJsonWriterFactory<>::Create(&JSON);FJsonSerializer::Serialize(R,W);FFileHelper::SaveStringToFile(JSON,*(Dir/TEXT("MixedArmyPerformance.json")));
            FScreenshotRequest::RequestScreenshot(Dir/TEXT("MixedArmy8000.png"),true,false);
            UE_LOG(LogTemp,Display,TEXT("MIXED ARMY: 8000 units, 2000 tanks, 2000 copters, %.1f FPS, simulation %.2fms, 8 headlights"),1000/Mean,SimMilliseconds);
            Shot=PerformanceShot+1;Last=Now;Passed&=OK;
        }
        return;
    }
    if(Shot==PerformanceShot+1){if(Now-Last>1)FPlatformMisc::RequestExitWithStatus(false,Passed?0:1);return;}
    if(Now-Last<1.2)return;
    if(Captured){
        if (Shot==MapDayShot || Shot==MapRainShot) {
            // Some lenses are occluded by the hull at this angle. Check the rendered
            // glow on at least half the formation, near the original lens positions.
            const FString FramePath=Dir/(FString(Names[Shot])+TEXT(".png"));
            const int32 LitTanks=CountTanksWithVisibleLenses(GetWorld(),TankBodies,HeadlampOffsets,FramePath);
            UE_LOG(LogTemp,Display,TEXT("Hunter lens glows in %s: %d/12 tanks"),Names[Shot],LitTanks);
            Check(Shot==MapDayShot ? TEXT("Hunter lens glow is visible at daytime map zoom") :
                TEXT("Hunter lens glow is visible at rainy map zoom"),LitTanks>=6);
            WriteChecks();
        }
        Captured=false;++Shot;if(Shot>=PerformanceShot){Last=0;return;}
    } else if(Last>0){
        UE_LOG(LogTemp,Display,TEXT("COMBAT PHOTO capture %s"),Names[Shot]);
        FScreenshotRequest::RequestScreenshot(Dir/(FString(Names[Shot])+TEXT(".png")),true,false);
        Captured=true;Last=Now;return;
    }
    Reset();Gold=100000;Paused=true;DesignPhoto=Shot>=10&&Shot!=DayHeadlightsShot;
    const bool MissilePhoto=Shot==3||Shot==10||Shot==11;
    if (Shot==MapDayShot || Shot==MapRainShot) {
        DesignPhoto=false;
        const FVector Target=WorldAt(2030,0,45);
        const FVector Eye=Target+FVector(650,2300,3350);
        Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
        StartBonusTankWave();
        SetPaused(true);
        SetRainyWeather(Shot==MapRainShot);
        UpdateWeather(SurfaceSoakSeconds);
        for (auto& Tank : Orcs) {
            Tank.Position.X+=2180.f;
            Tank.Velocity.X=96.f;
        }
        for (int32 Step=0; Step<84; ++Step)
            Simulate(.025f);
        DrawVehicleTrails();
    } else if (Shot==BurningWreckShot) {
        const FVector Target=WorldAt(2250,0,45);
        const FVector Eye=Target+FVector(-130,755,490);
        Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
        SpawnHorde(1);
        Orcs[0].Kind=1; Orcs[0].Position={2250,0}; Orcs[0].Velocity={86,42};
        Damage(0,10000.f,1);
        ClearCombatExplosions();
        const float StartTime=GameTime;
        for (int32 Step=1; Step<=20; ++Step) {
            GameTime=StartTime+Step*.1f;
            RefreshCombatMeshes();
        }
    } else if (Shot==14 || Shot==15) {
        const float TravelSpeed=Shot==15?96.f:0.f;
        constexpr float StepTime=.05f;
        constexpr int32 Steps=35;
        const float Travel=TravelSpeed*StepTime*Steps;
        const FVector Target=WorldAt(2250,0,110);
        const FVector Eye=Target+FVector(-130,820,570);
        Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
        SpawnHorde(2);
        Orcs[0].Kind=1; Orcs[0].Position={2127-Travel,35}; Orcs[0].Health=120;
        Orcs[1].Kind=1; Orcs[1].Position={2457-Travel,-35}; Orcs[1].Health=120;
        GameTime=0;
        for (auto& Orc : Orcs) Orc.Velocity={TravelSpeed,0};
        for (int32 Step=0; Step<Steps; ++Step) {
            GameTime+=StepTime;
            for (auto& Orc : Orcs) Orc.Position+=Orc.Velocity*StepTime;
            RefreshCombatMeshes();
        }
    } else if (Shot==13) {
        const FVector Target=WorldAt(MapEntranceX+1150.f,0,35.f);
        const FVector Eye=Target+FVector(500,1800,3200);
        Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
        StartBonusTankWave();
        Paused=true;
        for (int32 Step=0; Step<720; ++Step) Simulate(.025f);
        DrawVehicleTrails();
    } else if (Shot==12 || Shot==SideDustShot) {
        const bool Airborne=Shot==12;
        const FVector Target=WorldAt(Airborne?2450.f:2250.f, 0, Airborne?330.f:43.f);
        const FVector Offset = Airborne ? FVector(110,900,350) : FVector(110,800,230);
        const FVector Eye=Target+Offset;
        Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
        SpawnHorde(2);
        Orcs[0].Kind=Airborne?2:1; Orcs[0].Position={2000.f, Airborne?25.f:0.f};
        Orcs[1].Kind=Airborne?2:1; Orcs[1].Position={2140.f, Airborne?-148.f:-185.f};
        if (!Airborne) for (auto& Tank : Orcs) Tank.Health=TankMaxHealth(Wave);
        for (int32 Step=0; Step<144; ++Step) Simulate(.025f);
        DrawVehicleTrails();
    } else if(Shot<6||MissilePhoto) {
        Build(4,MissilePhoto?3:Shot);Selected=DesignPhoto?INDEX_NONE:4;
        const FVector P=Pads[4].Position;SpawnHorde(MissilePhoto?1:7);
        for(int32 I=0;I<Orcs.Num();++I){Orcs[I].Position=MissilePhoto?FVector2f(P.X+755,P.Y+535):FVector2f(P.X+360+I*45,P.Y+460);Orcs[I].Kind=MissilePhoto?2:I==6?1:0;Orcs[I].Health=10000;}
        UpdateTowers(.11f);
        if(MissilePhoto) {
            if(const auto* Missile=Effects.FindByPredicate([](const FSiegeEffect& E){return E.Kind==5;})) {
                const float Elapsed=Shot==11?Missile->MaxLife+.12f:Missile->MaxLife*.66f;
                UpdateWeaponFX(Elapsed);
            }
        } else for(auto& E:Effects){E.Life=E.MaxLife*.43f;E.TargetId=0;}
        if(Shot==1)Effects.Add({EnemyLocation(Orcs[1]),EnemyLocation(Orcs[1]),.6f,.9f,11,0,0,300});
        FVector Target=P+(MissilePhoto?FVector(365,270,160):FVector(250,220,80));
        FVector Eye=Target+FVector(1000,-1400,1400);
        if(Shot==10) {
            FTransform Rocket;
            if(Missiles->GetInstanceTransform(0,Rocket,true)) {
                const FVector Forward=Rocket.GetUnitAxis(EAxis::X);
                const FVector Side=FVector::CrossProduct(Forward,FVector::UpVector).GetSafeNormal();
                Target=Rocket.GetLocation()-Forward*48;
                Eye=Target+Side*330+FVector(0,0,140);
            }
        }
        Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    } else if(Shot==6) {
        for(int32 I=0;I<4;++I){Build(3+I,2);for(int32 T=0;T<I;++T)Upgrade(3+I);}
        Selected=5;const FVector Target=(Pads[3].Position+Pads[6].Position)*.5+FVector(0,0,90),Eye=Target+FVector(700,-1550,1600);
        Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    } else if(Shot==7) {
        SpawnHorde(12);for(int32 I=0;I<Orcs.Num();++I){Orcs[I].Position=FVector2f(1800+(I%4)*230,-180+(I/4)*200);Orcs[I].Kind=I<4?1:I<8?2:0;}
        UpdateCrowd();const FVector Target=WorldAt(2200,40,120),Eye=Target+FVector(1100,1500,1200);Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    } else if(Shot==8) {
        for(int32 I=0;I<Pads.Num();++I)Build(I,I%TowerTypes);Wave=3;SpawnHorde(100,true);UpdateCrowd();UpdateTowers(.11f);UpdateWeaponFX(0);
        const FVector Target(2400,0,0),Eye(3150,4000,5700);Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());Selected=4;
    } else {
        SpawnHorde(6);for(int32 I=0;I<Orcs.Num();++I){Orcs[I].Kind=1;Orcs[I].Health=TankMaxHealth(Wave);Orcs[I].Position=FVector2f(2000+(I/3)*360,((I%3)-1)*185);}
        const FVector Target=WorldAt(2200,0,45),Eye=Target+FVector(1050,600,850);Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
        SetRainyWeather(Shot!=DayHeadlightsShot);UpdateWeather(SurfaceSoakSeconds);
    }
    NoticeTime=0;UpdateCrowd();UpdateWeaponFX(0);
    UE_LOG(LogTemp,Display,TEXT("COMBAT PHOTO prepared %s"),Names[Shot]);Last=Now;
}
