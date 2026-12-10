#include "SiegeWorld.h"
#include "SiegeVehicleRender.h"
#include "ActiveSound.h"
#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Algo/Count.h"
#include "Components/AudioComponent.h"
#include "AudioDevice.h"
#include "AudioThread.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/HeterogeneousVolumeComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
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
#include "Camera/PlayerCameraManager.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitter.h"
#include "NiagaraSpriteRendererProperties.h"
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

void ASiegeGameMode::FireVerificationTowers(float Dt) {
    // Stage the aim for checks that start their clock at the shot.
    for(auto& Pad:Pads) {
        if(Pad.Kind<0||Pad.Cooldown>Dt)continue;
        const int32 Target=FindTowerTarget(Pad);
        if(Target==INDEX_NONE)continue;
        const FVector Destination=TowerAimPoint(Pad,Orcs[Target]);
        TurnTower(Pad,Destination,1.f);
        if(Pad.Kind!=FlamethrowerTower)AimTowerBarrel(Pad,Pad.NextMuzzle,Destination);
    }
    UpdateTowers(Dt);
}

void ASiegeGameMode::VerifyCombat(TFunctionRef<void(const TCHAR*,bool)> Check) {
    Reset();Gold=100000;Build(0,TracerTower);SpawnHorde(1);
    {
        auto& Pad=Pads[0];
        const auto Base=Pad.Parts[0]->GetComponentTransform();
        const auto MoveTarget=[&](double Yaw) {
            const FVector Position=Pad.Position+FRotator(0,Yaw,0).Vector()*450.;
            Orcs[0].Position=FVector2f(Position.X,Position.Y);
        };
        Orcs[0].Kind=0;
        Pad.Cooldown=.2f;
        MoveTarget(-90.);
        UpdateTowers(.125f);
        const bool FirstStep=FMath::IsNearlyEqual(Pad.Head->GetComponentRotation().Yaw,-30.,.01)&&Effects.IsEmpty();
        UpdateTowers(.125f);
        const bool Waited=FMath::IsNearlyEqual(Pad.Head->GetComponentRotation().Yaw,-60.,.01)&&Effects.IsEmpty();
        UpdateTowers(.125f);
        const bool Fired=Effects.Num()==2&&Effects[0].Kind==14&&Effects[0].A.Equals(TowerMuzzle(Pad,0),.01)&&
            Effects[1].Kind==FSiegeEffect::TracerMuzzle&&
            FMath::IsNearlyEqual(Pad.Head->GetComponentRotation().Yaw,-90.,.01);
        Check(TEXT("a tower turns during reload and fires from its muzzle after aligning"),FirstStep&&Waited&&Fired);

        MoveTarget(30.);
        Pad.Cooldown=1.f;
        UpdateTowers(.125f);
        const bool Reversed=FMath::IsNearlyEqual(Pad.Head->GetComponentRotation().Yaw,-60.,.01);
        TurnTower(Pad,Pad.Position+FRotator(0,178,0).Vector(),1.f);
        MoveTarget(-178.);
        UpdateTowers(.01f);
        Check(TEXT("a tower turns in both directions and crosses 180 degrees along the short arc"),
            Reversed&&FMath::IsNearlyEqual(Pad.Head->GetComponentRotation().Yaw,-179.6,.01)&&
            Pad.Parts[0]->GetComponentTransform().Equals(Base));

        Upgrade(0);
        const int32 Muzzle=Pad.NextMuzzle;
        Pad.Cooldown=0;
        FireVerificationTowers(.01f);
        Check(TEXT("Tracer upgrades to Guardian fire while its first shot stays a tracer"),
            Pad.Kind==TracerTower&&Pad.Level==2&&Effects.Num()==4&&Effects[0].Kind==14&&
            Effects[2].Kind==0&&Effects[2].A.Equals(TowerMuzzle(Pad,Muzzle),.01)&&
            Effects[2].SourceTowerId==Pad.TowerId&&Effects[2].Damage==TowerDamage(Pad)&&
            Effects[3].Kind==FSiegeEffect::MachineGunMuzzle);
    }

    Reset();Gold=100000;
    bool ImportedTowers=true;
    for(int32 Kind=0;Kind<TowerTypes;++Kind) {
        const auto& Model=TowerModels[Kind];
        const auto& Pad=Pads[Kind];
        ImportedTowers&=Build(Kind,Kind)&&Pad.Parts.Num()==3&&Pad.Parts[0]->GetStaticMesh()==Model.Base&&
            Pad.Head->GetStaticMesh()==Model.Head&&Pad.Barrel->GetStaticMesh()==Model.Barrel&&
            Pad.Barrel->GetAttachParent()==Pad.Head&&Pad.Parts[0]->GetComponentLocation().Equals(Pad.Position+FVector(0,0,16));
    }
    Check(TEXT("all build options use imported turret parts on their concrete platforms"),ImportedTowers);
    if(ImportedTowers) {
        const auto* AirDefense=Cast<UMaterialInstanceDynamic>(Pads[3].Parts[0]->GetMaterial(0));
        const auto* Tesla=Pads[TeslaTower].Parts[0];
        const auto& FlameModel=TowerModels[FlamethrowerTower];
        const auto& ArtilleryModel=TowerModels[1];
        Check(TEXT("air defense builds with the selected blue armor material"),
            AirDefense&&AirDefense->Parent&&AirDefense->Parent->GetFName()==TEXT("M_TurretPackBlue"));
        Check(TEXT("Tesla wears its source scale"),
            TeslaModelScale>1.f&&Tesla->GetRelativeScale3D().Equals(FVector(TeslaModelScale)));
        const auto* ArtilleryBase=Pads[1].Parts[0];
        const auto* StandardBase=Pads[2].Parts[0];
        const auto BaseWidth=[](const UStaticMeshComponent* Base) {
            const FVector Extent=Base->GetStaticMesh()->GetBounds().BoxExtent*Base->GetComponentScale();
            return 2.*FMath::Max(Extent.X,Extent.Y);
        };
        Check(TEXT("artillery uses A01 at 115 percent of the standard turret footprint"),
            FCString::Strcmp(TowerModelId(1),TEXT("A01"))==0&&FMath::IsNearlyEqual(BaseWidth(ArtilleryBase),1.15*BaseWidth(StandardBase),.01)&&
            Pads[1].Head->GetComponentScale().Equals(FVector(1.15))&&Pads[1].Barrel->GetComponentScale().Equals(FVector(1.15)));
        Check(TEXT("flamethrower uses the original D01 barrel and its center outlet"),
            FCString::Strcmp(TowerModelId(FlamethrowerTower),TEXT("D01"))==0&&
            FlameModel.Base!=ArtilleryModel.Base&&FlameModel.Head!=ArtilleryModel.Head&&
            FlameModel.Barrel!=ArtilleryModel.Barrel&&FlameModel.Barrel->GetNumTriangles(0)==3098&&
            FlameModel.Muzzles.Num()==1&&FMath::IsNearlyZero(FlameModel.Muzzles[0].Y,.001f));
    }

    Reset();Gold=100000;Build(0,1);SpawnHorde(1);
    auto& Artillery=Pads[0];
    Orcs[0].Position=FVector2f(Artillery.Position.X+460,Artillery.Position.Y+360);
    const auto& Muzzles=TowerModels[1].Muzzles;
    bool CenterShots=Muzzles.Num()==1&&FMath::IsNearlyZero(Muzzles[0].Y,.001f);
    bool RankAtLaunch=true;
    for(int32 Shot=0;CenterShots&&Shot<4;++Shot) {
        const int32 Effect=Effects.Num();
        Artillery.Experience=Shot<2?VeteranKills-1:VeteranKills;
        FireVerificationTowers(Artillery.Cooldown+.01f);
        const FVector Center=TowerMuzzle(Artillery,0);
        CenterShots=Effects.Num()==Effect+3&&Artillery.NextMuzzle==0&&
            Effects[Effect].Kind==1&&Effects[Effect].A.Equals(Center,.01)&&
            Effects[Effect+1].Kind==FSiegeEffect::ArtilleryWake&&Effects[Effect+1].A.Equals(Center,.01)&&
            Effects[Effect+2].Kind==FSiegeEffect::ArtilleryMuzzle&&Effects[Effect+2].A.Equals(Center,.01);
        RankAtLaunch &= CenterShots && Effects[Effect].VeteranArtillery == (Shot>=2)
            && Effects[Effect+1].VeteranArtillery==(Shot>=2)
            && !Effects[0].VeteranArtillery;
        if(Shot==0) Upgrade(0);
    }
    Check(TEXT("artillery launches every shell, wake and muzzle effect from the center across upgrades"),CenterShots);
    Check(TEXT("the artillery star changes new shells without recoloring shells in flight"),CenterShots&&RankAtLaunch);

    Reset();Gold=100000;Build(0,1);SpawnHorde(1);
    bool FiresInsideRange=true,WaitsOutsideRange=true;
    for(int32 Level=1;Level<=MaxTowerLevel;++Level) {
        auto& Pad=Pads[0];
        const float Radius=TowerRange(Pad.Kind,Pad.Level);
        const float EntranceRim=float(Pad.Position.X-FMath::Sqrt(FMath::Square(Radius)-FMath::Square(Pad.Position.Y)));
        Effects.Reset();
        Pad.Cooldown=0;
        Pad.ArtilleryOffset=FVector2f::ZeroVector;
        Orcs[0].Kind=0;
        Orcs[0].Position={EntranceRim-1.f,0.f};
        FireVerificationTowers(.01f);
        WaitsOutsideRange&=Pad.Level==Level&&Effects.IsEmpty();

        Orcs[0].Position.X=EntranceRim+1.f;
        FireVerificationTowers(.01f);
        FiresInsideRange&=Orcs[0].Position.X<0.f&&Effects.Num()==3&&Effects[0].Kind==1;

        if(Level<MaxTowerLevel)Upgrade(0);
    }
    Check(TEXT("artillery fires at negative-X targets just inside its displayed range at every level"),FiresInsideRange);
    Check(TEXT("artillery holds fire just outside its displayed range at every level"),WaitsOutsideRange);

    Reset();
    Wave=2;
    SpawnHorde(3);
    Orcs[0].Kind=1; Orcs[0].Health=219.f; Orcs[0].Position={2100,0};
    Orcs[1].Kind=1; Orcs[1].Health=219.f; Orcs[1].Position={2350,0};
    Orcs[2].Kind=2; Orcs[2].Health=1.f;
    UpdateCrowd();
    Check(TEXT("damage fire stays off at 30 percent and never starts on copters"),
        TankDamageFire->GetInstanceCount()==0 && TankBurnSmoke.IsEmpty());
    const auto& TankData=TankBodies->PerInstanceSMCustomData;
    const int32 TankDataStride=TankBodies->NumCustomDataFloats;
    const int32 SecondTankScorch=TankDataStride+1;
    const bool CleanAtThreshold=TankData.Num()==2*TankDataStride&&TankData[1]==0.f&&TankData[SecondTankScorch]==0.f;
    const auto& CopterData=Copters->PerInstanceSMCustomData;
    Check(TEXT("a critically damaged copter receives the damage texture without ground fire"),
        CopterData.Num()==3&&CopterData[1]==1.f&&TankDamageFire->GetInstanceCount()==0);
    Damage(0,1.f,1);
    Damage(1,160.f,1);
    UpdateCrowd();
    const float PreviousGameTime=GameTime;
    GameTime+=.25f;
    UpdateCrowd();
    Check(TEXT("Hunter tanks emit fire from several points and smoke below 30 percent"),
        TankDamageFire->GetInstanceCount()>=4 && TankDamageSmoke->GetInstanceCount()==2);
    Check(TEXT("each Hunter carries an independent soot strength below the burn threshold"),
        CleanAtThreshold&&TankData.Num()==2*TankDataStride&&TankData[1]>.8f&&TankData[SecondTankScorch]>TankData[1]);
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
    GameTime=FirstExpiry-TankWreckFadeSeconds;
    UpdateCrowd();
    const auto& WreckOpacity=HunterWrecks->PerInstanceSMCustomData;
    Check(TEXT("Hunter wrecks burn at full opacity until their final two seconds"),
        WreckOpacity.Num()==2 && WreckOpacity[0]==1.f && WreckOpacity[1]==1.f &&
        TankDamageFire->GetInstanceCount()>=4);
    GameTime=FirstExpiry-1.f;
    UpdateCrowd();
    Check(TEXT("each Hunter wreck fades independently during its final two seconds"),
        WreckOpacity.Num()==2 && FMath::IsNearlyEqual(WreckOpacity[0],.5f) && WreckOpacity[1]==1.f);
    GameTime=FirstExpiry;
    UpdateCrowd();
    // The two expiry times can round differently when the fixture starts between frames.
    Check(TEXT("the next Hunter wreck keeps its pose and fade after the older wreck expires"),
        HunterWrecks->GetInstanceCount()==1 && HunterWrecks->GetInstanceTransform(0,WreckPose) &&
        WreckPose.Equals(TankPose) && WreckOpacity.Num()==1 && FMath::IsNearlyEqual(WreckOpacity[0],.5f,1.e-5f) &&
        TankDamageFire->GetInstanceCount()>=2);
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

    GameTime=60.f;
    SpawnHorde(2);
    Damage(0,1000.f,0);
    GameTime=61.f;
    Damage(1,1000.f,0);
    FTransform SecondCorpse,RemainingCorpse;
    const bool bHadSecondCorpse=Corpses->GetInstanceTransform(1,SecondCorpse);
    const auto& CorpseData=Corpses->PerInstanceSMCustomData;
    GameTime=73.f;
    UpdateCrowd();
    Check(TEXT("infantry corpses stay fully visible for 13 simulation seconds"),
        CorpseData.Num()==4 && CorpseData[0]==1.f && CorpseData[2]==1.f);
    GameTime=74.f;
    UpdateCrowd();
    Check(TEXT("each infantry corpse fades independently over its final two seconds"),
        CorpseData.Num()==4 && CorpseData[0]==.5f && CorpseData[2]==1.f);
    GameTime=75.f;
    UpdateCrowd();
    Check(TEXT("an infantry corpse expires at 15 seconds and the next corpse keeps its pose and fade"),
        bHadSecondCorpse && Corpses->GetInstanceCount()==1 && Corpses->GetInstanceTransform(0,RemainingCorpse) &&
        RemainingCorpse.Equals(SecondCorpse) && CorpseData.Num()==2 && CorpseData[0]==.5f);
    GameTime=76.f;
    UpdateCrowd();
    Check(TEXT("all expired infantry corpses release their instances and timers"),
        Corpses->GetInstanceCount()==0 && CorpseExpirations.IsEmpty() && CorpseBurnExpirations.IsEmpty());
    GameTime=PreviousGameTime;
    Reset();Gold=100000;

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
        FireVerificationTowers(.11f);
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

        const auto* GuardianShots = TowerShotSounds.Find(GuardianTower);
        const auto* TracerShots = TowerShotSounds.Find(TracerTower);
        bool BothMachineGunsPlay = GuardianShots && GuardianShots->Variants.Num() >= 2 &&
            TracerShots && TracerShots->Variants.Num() >= 2 && Build(0, TracerTower) && Build(1, TracerTower);
        if (BothMachineGunsPlay) {
            Upgrade(0);
            SpawnHorde(1);
            const FVector Midpoint = (Pads[0].Position + Pads[1].Position) * .5;
            Orcs[0].Position = FVector2f(Midpoint.X, Midpoint.Y);
            for (int32 Shot = 0; Shot < 2; ++Shot) {
                const USoundWave* Guardian = GuardianShots->Variants[Shot];
                const USoundWave* Tracer = TracerShots->Variants[Shot];
                const int32 GuardianBefore = ActiveCount(Guardian);
                const int32 TracerBefore = ActiveCount(Tracer);
                FireVerificationTowers(TowerReload(TracerTower, 1));
                BothMachineGunsPlay &= Guardian != Tracer && ActiveCount(Guardian) == GuardianBefore + 1 &&
                    ActiveCount(Tracer) == TracerBefore + 1;
            }
        }
        Check(TEXT("Tracer levels one and two play their distinct shot variants while firing together"), BothMachineGunsPlay);
        Reset();Gold=100000;
    }
    bool AllTypes=true,AllTiers=true;
    for(int32 Kind:BuildTowerKinds) {
        AllTypes&=Build(Kind,Kind);
        const auto& Pad=Pads[Kind];
        for(int32 Tier=2;Tier<=MaxTowerLevel;++Tier) {
            const int32 Before=Gold;
            const double PreviousArmor=Pad.Head?Pad.Head->GetRelativeScale3D().X:0;
            auto* PreviousMaterial=Pad.Head?Pad.Head->GetMaterial(0):nullptr;
            Upgrade(Kind);
            const bool Appearance=Pad.Head&&(Kind==FortressTower?
                Pad.Head->GetRelativeScale3D().X==PreviousArmor&&Pad.Head->GetMaterial(0)==PreviousMaterial:
                Pad.Head->GetRelativeScale3D().X>PreviousArmor&&Pad.Head->GetMaterial(0)!=PreviousMaterial);
            AllTiers&=Pad.Level==Tier&&Gold==Before-100*(Tier-1)&&Pad.Head&&
                Appearance&&
                TowerDamage(Kind,Tier)>TowerDamage(Kind,Tier-1)&&TowerRange(Kind,Tier)>TowerRange(Kind,Tier-1)&&TowerReload(Kind,Tier)<TowerReload(Kind,Tier-1);
        }
        const int32 Before=Gold;Upgrade(Kind);AllTiers&=Gold==Before&&Pads[Kind].Level==4;
    }
    Check(TEXT("all eight construction options build"),AllTypes);
    Check(TEXT("each tower has three paid upgrades with stronger stats and a cap"),AllTiers);
    Check(TEXT("invalid type cannot build or start placement"),!Build(8,TowerTypes));
    Reset();SpawnHorde(4);SpawnKronex(TerrainCenterX);
    Orcs[1].Kind=1;
    Orcs[2].Kind=2;
    Orcs[3].HasProtectiveField=true;
    constexpr float ExpectedHits[][5]={
        {100,50,0,100,40}, {100,100,0,100,80}, {100,100,0,100,80}, {0,0,100,0,0},
        {120,120,0,120,100}, {100,100,0,200,80}, {100,50,0,100,40}, {100,50,0,100,40},
        {100,100,0,100,80}
    };
    static_assert(UE_ARRAY_COUNT(ExpectedHits)==TowerTypes);
    bool ArmorDamage=true,DamageNumbersMatch=true;
    for(int32 Kind=0;Kind<TowerTypes;++Kind)for(int32 Target=0;Target<Orcs.Num();++Target) {
        constexpr float InitialHealth=10000.f;
        Orcs[Target].Health=InitialHealth;
        if(Target==4)Orcs[Target].BossMaxHealth=InitialHealth;
        const int32 PreviousNumberCount=Numbers.Num();
        Damage(Target,100.f,Kind);
        const float ExpectedHit=ExpectedHits[Kind][Target];
        ArmorDamage&=Orcs[Target].Health==InitialHealth-ExpectedHit;
        DamageNumbersMatch&=ExpectedHit>0.f?
            Numbers.Num()==PreviousNumberCount+1&&Numbers.Last().Damage==FMath::RoundToInt(ExpectedHit)&&
                FMath::IsNearlyEqual(Numbers.Last().DamageMultiplier,ExpectedHit/100.f):
            Numbers.Num()==PreviousNumberCount;
    }
    Check(TEXT("each tower applies its armor multiplier through the damage entry point"),ArmorDamage);
    Check(TEXT("floating damage numbers carry the actual armor multiplier of each hit"),DamageNumbersMatch);
    Check(TEXT("only Tesla hits on experimental armor build stun charge"),Orcs[0].TeslaCharge==0&&Orcs[1].TeslaCharge==0&&
        Orcs[2].TeslaCharge==0&&Orcs[3].TeslaCharge==0&&Orcs[4].TeslaCharge==1);
    const int32 ExpectedShotCounts[FlamethrowerTower]={6,3,1,2,1,1,6};
    TSet<const USoundWave*> LoadedShots;
    bool AllShotSounds=true,ShotSoundsCycle=true;
    for(int32 Kind=0;Kind<FlamethrowerTower;++Kind) {
        Reset();Gold=100000;Build(0,Kind);SpawnHorde(3);
        for(int32 I=0;I<3;++I){auto& O=Orcs[I];O.Position=FVector2f(Pads[0].Position.X+400+I*18,Pads[0].Position.Y);O.Kind=I;O.Health=10000;}
        const auto* Shots=TowerShotSounds.Find(Kind);
        const int32 ExpectedShots=ExpectedShotCounts[Kind];
        const bool bMachineGun=Kind==0||Kind==TracerTower;
        TSet<const USoundWave*> TowerSamples;
        if(Shots)for(const auto& Sound:Shots->Variants) {
            AllShotSounds&=Sound&&Sound->GetDuration()>0&&
                (!bMachineGun||(Sound->NumChannels==1&&!Sound->bLooping&&Sound->GetDuration()<.1f));
            TowerSamples.Add(Sound.Get());
            LoadedShots.Add(Sound.Get());
        }
        AllShotSounds&=Shots&&Shots->Variants.Num()==ExpectedShots&&TowerSamples.Num()==ExpectedShots;
        if(Kind==1)Pads[0].ArtilleryOffset=FVector2f::ZeroVector;
        FireVerificationTowers(.11f);
        const bool Delayed=bMachineGun||Kind==1||Kind==3;
        if(Delayed)Check(*FString::Printf(TEXT("type %d projectile does not deal early damage"),Kind),Orcs[0].Health==10000&&Orcs[1].Health==10000&&Orcs[2].Health==10000);
        UpdateWeaponFX(4);
        const float Hit=10000-TowerDamage(Kind,1)*(Kind==SiegeLaserTower?1.2f:1.f);
        const float GroundHit=Kind==0||Kind==TracerTower?10000-TowerDamage(Kind,1)*.5f:Hit;
        const bool Splash=Kind==1||Kind==SiegeLaserTower;
        const bool OK=Kind==3?FMath::IsNearlyEqual(Orcs[2].Health,Hit)&&Orcs[0].Health==10000&&Orcs[1].Health==10000:
            FMath::IsNearlyEqual(Orcs[1].Health,GroundHit)&&Orcs[2].Health==10000&&(Splash?FMath::IsNearlyEqual(Orcs[0].Health,Hit):Orcs[0].Health==10000);
        Check(*FString::Printf(TEXT("type %d applies exact damage with correct ground air and splash isolation"),Kind),OK);
        if(ExpectedShots>1) {
            ShotSoundsCycle&=Pads[0].NextShotSound==1;
            if(Kind==1)Pads[0].ArtilleryOffset=FVector2f::ZeroVector;
            UpdateTowers(.01f);
            ShotSoundsCycle&=Pads[0].NextShotSound==1;
            for(int32 Shot=2;Shot<=ExpectedShots+1;++Shot) {
                if(Kind==1)Pads[0].ArtilleryOffset=FVector2f::ZeroVector;
                UpdateTowers(TowerReload(Kind,1));
                ShotSoundsCycle&=Pads[0].NextShotSound==Shot%ExpectedShots;
            }
        }
    }
    if(VioletLaserShot)LoadedShots.Add(VioletLaserShot.Get());
    Check(TEXT("six distinct machine gun samples and nine other tower shot sounds load"),AllShotSounds&&LoadedShots.Num()==15);
    Check(TEXT("both machine guns, artillery and air defense cycle shot sounds only when firing"),ShotSoundsCycle);

    Reset();Gold=100000;Build(0,PulseTower);SpawnHorde(4);
    {
        const auto& Pulse=Pads[0];
        auto& Enemy=Orcs[0];
        Enemy.Kind=0;
        Enemy.Health=10000;
        Enemy.Position=FVector2f(Pulse.Position.X+940,Pulse.Position.Y+520);
        const auto& Spec=TowerSpec(PulseTower);
        Orcs[1].Position=Enemy.Position+FVector2f(0,Spec.Splash-Spec.ScatterRadius-5);
        Orcs[2].Position=Enemy.Position+FVector2f(0,Spec.Splash+Spec.ScatterRadius+5);
        Orcs[3].Position=Enemy.Position;
        Orcs[1].Kind=Orcs[2].Kind=0;
        Orcs[3].Kind=2;
        Orcs[1].Health=Orcs[2].Health=Orcs[3].Health=10000;
        const FRandomStream OriginalRandom=PulseImpactRandom;
        PulseImpactRandom.Initialize(42);
        UpdateTowers(.02f);
        Check(TEXT("D04 turns before firing"),Effects.IsEmpty()&&Pulse.Aim>0.f&&Pulse.Aim<=4.81f);
        bool CorrectMuzzles=true,WaitsForReload=true,Scattered=Spec.ScatterRadius==67.5f;
        bool ResidualSmoke=false;
        constexpr int32 MuzzleOrder[]={0,1,2};
        constexpr int32 ShotsPerSalvo=UE_ARRAY_COUNT(MuzzleOrder);
        bool Flashed[ShotsPerSalvo]={},Traced[ShotsPerSalvo]={};
        TArray<FVector,TInlineAllocator<ShotsPerSalvo>> ImpactPoints;
        const auto CheckTracers=[&]() {
            for(const auto& Shell:Effects) {
                if(!Shell.IsPulseShell())continue;
                const int32 Index=ImpactPoints.IndexOfByKey(Shell.B);
                if(Index==INDEX_NONE||Traced[Index])continue;
                const float Travel=1.f-Shell.Life/Shell.MaxLife;
                if(Travel<=0.f)continue;
                const FVector Direction=(Shell.B-Shell.A).GetSafeNormal();
                const FVector Head=FMath::Lerp(Shell.A,Shell.B,Travel);
                const float Length=FMath::Min(FSiegeEffect::CannonTracerLength,float(FVector::Dist(Shell.A,Head)));
                for(int32 I=0;I<WeaponFX->GetInstanceCount();++I) {
                    FTransform Pose;
                    if(WeaponFX->GetInstanceTransform(I,Pose,true)&&FMath::IsNearlyEqual(Pose.GetScale3D().X*100,Length,.01)&&
                        Pose.GetLocation().Equals(Head-Direction*Length*.5f,.02)) {
                        Traced[Index]=true;
                        break;
                    }
                }
            }
        };
        int32 ShotCount=0;
        const float Frame=.02f;
        for(int32 Step=0;Step<150&&ShotCount<ShotsPerSalvo;++Step) {
            const int32 Count=Effects.Num();
            UpdateTowers(Frame);
            const bool Fired=Effects.Num()>Count;
            if(Fired) {
                const int32 Index=MuzzleOrder[ShotCount];
                const auto& Shell=Effects[Count];
                CorrectMuzzles&=Effects.Num()==Count+2&&
                    Shell.Kind==FSiegeEffect::PulseShell&&Shell.A.Equals(TowerMuzzle(Pulse,Index),.01)&&
                    Effects.Last().Kind==FSiegeEffect::PulseMuzzle&&Effects.Last().A.Equals(Shell.A,.01);
                const float Offset=FVector2f::Distance(Enemy.Position,FVector2f(Shell.B.X,Shell.B.Y));
                Scattered&=Offset>.001&&Offset<=Spec.ScatterRadius+.01&&
                    !ImpactPoints.ContainsByPredicate([&](const FVector& Point){return Point.Equals(Shell.B,.001);});
                ImpactPoints.Add(Shell.B);
                ++ShotCount;
            }
            UpdateWeaponFX(Frame);
            if(Fired)Flashed[ShotCount-1]=MuzzleFX->GetInstanceCount()==2;
            CheckTracers();
        }
        for(int32 Step=0;Step<25;++Step) {
            UpdateTowers(Frame);
            UpdateWeaponFX(Frame);
            CheckTracers();
            WaitsForReload&=Pulse.NextMuzzle==0;
            ResidualSmoke|=CombatSmoke->GetInstanceCount()>0&&Effects.ContainsByPredicate([](const FSiegeEffect& Effect) {
                return Effect.Kind==FSiegeEffect::PulseShellWake;
            });
        }
        Check(TEXT("D04 fires once from each muzzle in order and reloads after the third shot"),
            ShotCount==ShotsPerSalvo&&CorrectMuzzles&&WaitsForReload);
        Check(TEXT("all three D04 barrels use the crossed flash, a bounded tracer and smoke after impact"),
            Flashed[0]&&Flashed[1]&&Flashed[2]&&Traced[0]&&Traced[1]&&Traced[2]&&ResidualSmoke);
        const float ExpectedHealth=10000.f-ShotsPerSalvo*TowerDamage(Pulse);
        Check(TEXT("D04 scatters each shot within 67.5 cm and damages ground targets only inside the impact radius"),
            ImpactPoints.Num()==ShotsPerSalvo&&Scattered&&FMath::IsNearlyEqual(Enemy.Health,ExpectedHealth)&&
            FMath::IsNearlyEqual(Orcs[1].Health,ExpectedHealth)&&Orcs[2].Health==10000&&Orcs[3].Health==10000);
        const auto AtImpact=[&](const FVector& Location) {
            return ImpactPoints.ContainsByPredicate([&](const FVector& Point){return Point.Equals(Location,.01);});
        };
        int32 FirstVariant=0,SecondVariant=0;
        bool SmallBlastsAtImpact=true;
        for(const auto& Entry:ActiveCombatExplosions) {
            const auto* Component=Entry.Key.Get();
            FirstVariant+=int32(Component->GetAsset()==CopterFireball);
            SecondVariant+=int32(Component->GetAsset()==CopterFireballAlternate);
            SmallBlastsAtImpact&=AtImpact(Component->GetComponentLocation())&&
                Component->GetComponentScale().Equals(FVector(.09),.001);
        }
        bool DustAtImpact=ActiveArtilleryDust.Num()==ShotsPerSalvo;
        for(const auto& Entry:ActiveArtilleryDust)
            DustAtImpact&=AtImpact(Entry.Key->GetOwner()->GetActorLocation());
        Check(TEXT("each D04 hit spawns larger artillery dust and one of two enlarged Niagara explosions at contact"),
            ActiveCombatExplosions.Num()==ShotsPerSalvo&&FirstVariant==2&&SecondVariant==1&&SmallBlastsAtImpact&&DustAtImpact);
        PulseImpactRandom=OriginalRandom;
    }

    Reset();Gold=100000;Build(0,FlamethrowerTower);SpawnHorde(8);
    const auto& FlamePad=Pads[0];
    const FVector2f FlameOrigin(FlamePad.Position.X,FlamePad.Position.Y);
    const float FlameRange=TowerRange(FlamethrowerTower);
    bool ShortRange=true;
    for(int32 Kind=0;Kind<FlamethrowerTower;++Kind) ShortRange&=TowerRange(FlamethrowerTower,MaxTowerLevel)<TowerRange(Kind);
    bool ReachesInfantry=true;
    for(const auto& Pad:Pads) {
        const float LaneOffset=FMath::Sign(Pad.Position.Y)*InfantryFileOffset(InfantryColumns-1);
        bool ReachesOuterLane=false;
        for(float Offset=-225;Offset<=225;Offset+=25) {
            const float X=Pad.Position.X+Offset;
            const FVector2f ToLane(Offset,RoadCenter(X)+LaneOffset-Pad.Position.Y);
            ReachesOuterLane|=ToLane.SizeSquared()<=FMath::Square(FlameRange);
        }
        ReachesInfantry&=ReachesOuterLane;
    }
    Check(TEXT("every platform can reach a marching infantry lane with a base flamethrower"),ReachesInfantry);
    const FVector2f FlameOffsets[]={{FlameRange-10,0},{430,45},{FlameRange+55,280},{FlameRange-40,470},
        {460,0},{FlameRange+425,0},{-80,0},{FlameRange+35,-280}};
    for(int32 Index=0;Index<UE_ARRAY_COUNT(FlameOffsets);++Index) {
        Orcs[Index].Position=FlameOrigin+FlameOffsets[Index];
        Orcs[Index].Health=1000.f;
    }
    Orcs[1].Kind=1;Orcs[4].Kind=2;
    Orcs[7].Health=1.f;
    UpdateTowers(.11f);UpdateWeaponFX(0);
    const float Scorched=1000.f-TowerDamage(FlamePad);
    Check(TEXT("flamethrower hits ground units through both sides of its expanding jet and around the tip"),ShortRange&&
        Orcs[0].Health==Scorched&&Orcs[1].Health==1000.f-TowerDamage(FlamePad)*.5f&&Orcs[2].Health==Scorched&&!Orcs[7].Alive);
    Check(TEXT("flamethrower spares aircraft and ground units past the side, tip and back of the jet"),
        Orcs[3].Health==1000.f&&Orcs[4].Health==1000.f&&Orcs[5].Health==1000.f&&Orcs[6].Health==1000.f&&Orcs[3].BurnUntil==0.f);
    Damage(6,2000.f,0);
    UpdateCrowd();
    const float CorpseFireEnd=GameTime+CorpseBurnSeconds;
    Check(TEXT("burned infantry corpses carry fire and scorch while regular casualties use their original sprite colors"),
        Corpses->GetInstanceCount()==2&&CorpseBurnExpirations.Num()==2&&
        CorpseBurnExpirations[0]==CorpseFireEnd&&CorpseBurnExpirations[1]==0.f&&
        Corpses->PerInstanceSMCustomData[1]==1.f&&Corpses->PerInstanceSMCustomData[3]==0.f&&InfantryBurnFire->GetInstanceCount()==4);
    FTransform Burning,MovingFire;
    const bool bInitialFire=InfantryBurnFire->GetInstanceTransform(0,Burning);
    Orcs[0].Position.X+=20.f;
    UpdateCrowd();
    Check(TEXT("the fire follows a living infantry unit as it moves"),bInitialFire&&
        InfantryBurnFire->GetInstanceTransform(0,MovingFire)&&MovingFire.GetLocation().X>Burning.GetLocation().X+18.f);
    Orcs[0].Position.X-=20.f;
    FTransform Mouth;
    const bool bMouthAttached=FlamethrowerFire->GetInstanceTransform(0,Mouth)&&
        Mouth.TransformPosition(FVector(-50,0,0)).Equals(TowerMuzzle(FlamePad,0),.01)&&
        Mouth.GetRotation().GetAxisX().Equals(FRotator(0,FlamePad.Aim,0).Vector(),.001)&&
        Mouth.GetScale3D().Y>=.45;
    Check(TEXT("flamethrower starts flush with the muzzle and follows the barrel axis"),
        Effects.Num()==1&&Effects[0].Kind==FSiegeEffect::Flamethrower&&Effects[0].A.Equals(TowerMuzzle(FlamePad,0))&&
        FlamethrowerFire->GetMaterial(0)!=TankDamageFire->GetMaterial(0)&&FlamethrowerFire->GetInstanceCount()==1&&bMouthAttached);
    GameTime+=.20f;UpdateWeaponFX(.20f);
    const int32 LivePuffs=FlamethrowerFire->GetInstanceCount();
    const auto LitFlameCount=[&] {
        return Algo::CountIf(FlamethrowerLights,[](const auto& Light) { return Light->IsVisible(); });
    };
    Check(TEXT("advancing flame emits a bounded stream with warm light at its muzzle and along its flight"),
        LivePuffs>=7&&LivePuffs<=10&&LitFlameCount()==2&&
        FVector::Dist(FlamethrowerLights[0]->GetComponentLocation(),FlamethrowerLights[1]->GetComponentLocation())>120.);
    GameTime+=.05f;UpdateTowers(.25f);UpdateWeaponFX(.05f);
    Check(TEXT("successive flame pulses refresh a single jet per turret"),Effects.Num()==1&&Orcs[0].Health==2*Scorched-1000.f);
    FString FlameSaveDir;
    if(FParse::Value(FCommandLine::Get(),TEXT("SiegeSaveDir="),FlameSaveDir)&&!IFileManager::Get().FileExists(*SaveSlotPath(4))) {
        const bool Saved=SaveSlot(4);
        Check(TEXT("saving and loading preserves a firing flamethrower, burning infantry and a scorched corpse"),Saved&&LoadSlot(4)&&
            Pads[0].Kind==FlamethrowerTower&&Effects.Num()==1&&Effects[0].Kind==FSiegeEffect::Flamethrower&&
            Effects[0].SourceTowerId==Pads[0].TowerId&&Orcs[0].Health==2*Scorched-1000.f&&
            Orcs[0].BurnUntil==GameTime+InfantryBurnSeconds&&CorpseBurnExpirations.Num()==2&&
            CorpseBurnExpirations[0]==CorpseFireEnd&&Corpses->PerInstanceSMCustomData[1]==1.f&&InfantryBurnFire->GetInstanceCount()==4);
        if(Saved) IFileManager::Get().Delete(*SaveSlotPath(4));
    }
    GameTime+=.78f;UpdateWeaponFX(.78f);
    Check(TEXT("flame emission and lights fade before the jet expires"),
        Effects.Num()==1&&LitFlameCount()==0);
    GameTime+=.26f;UpdateWeaponFX(.26f);
    Check(TEXT("flame and smoke batches clear after the jet expires"),
        Effects.IsEmpty()&&FlamethrowerFire->GetInstanceCount()==0&&FlamethrowerSmoke->GetInstanceCount()==0&&
        FlamethrowerStreams.IsEmpty());
    UpdateTowers(.25f);UpdateWeaponFX(0);Sell(0);
    Check(TEXT("selling a flamethrower clears its jet immediately"),
        Effects.IsEmpty()&&FlamethrowerFire->GetInstanceCount()==0&&FlamethrowerSmoke->GetInstanceCount()==0&&LitFlameCount()==0);
    GameTime=CorpseFireEnd-.3f;UpdateCrowd();
    Check(TEXT("the corpse keeps burning after the living infantry fire has expired"),InfantryBurnFire->GetInstanceCount()==2);
    GameTime=CorpseFireEnd;UpdateCrowd();
    Check(TEXT("the corpse stays charred after its fire expires"),InfantryBurnFire->GetInstanceCount()==0&&
        Corpses->GetInstanceCount()==2&&Corpses->PerInstanceSMCustomData[1]==1.f);

    Reset();Gold=100000;Build(0,FlamethrowerTower);SpawnHorde(1);
    {
        const auto& Pad=Pads[0];
        Orcs[0].Kind=0;
        Orcs[0].Health=10000.f;
        Orcs[0].Position=FVector2f(Pad.Position.X,Pad.Position.Y-450.);
        constexpr float Frame=.025f;
        UpdateTowers(Frame);
        const bool WaitedToFire=Effects.IsEmpty()&&FMath::IsNearlyEqual(Pad.Aim,-6.f,.01f);
        for(int32 Step=0;Step<30&&Effects.IsEmpty();++Step)UpdateTowers(Frame);
        const bool Fired=Effects.Num()==1&&Effects[0].Kind==FSiegeEffect::Flamethrower&&
            FMath::IsNearlyEqual(Pad.Aim,-90.f,.01f);
        Orcs[0].Position=FVector2f(Pad.Position.X+450.,Pad.Position.Y);
        UpdateTowers(Frame);
        const bool TurnedFaster=FMath::IsNearlyEqual(Pad.Aim,-72.f,.01f);
        UpdateWeaponFX(FlameEmissionTime+.01f);
        UpdateTowers(Frame);
        Check(TEXT("the flamethrower turns faster only while emitting flame"),WaitedToFire&&Fired&&TurnedFaster&&
            Effects.Num()==1&&FMath::IsNearlyEqual(Pad.Aim,-66.f,.01f));
    }

    Reset();
    UpdateWaveProgress(9.f);
    bool Progression=Wave==0&&WavesLeft()==30&&TimeUntilFirstWave()==1.f;
    UpdateWaveProgress(1.f);
    bool Composition=true;
    bool InfantryGroups=true;
    bool WavePace=true;
    bool KronexFinale=true;
    bool FifthWave=true;
    bool TankWaves=true;
    int32 PreviousTanks=0,PreviousInfantry=0,PreviousEscort=0,TankOnlyWaves=0;
    float PreviousHealth=0.f,PreviousHealthPerSecond=0.f;
    for(int32 Number=1;Number<=TutorialWaveCount;++Number) {
        const int32 Planned=WaveRemaining;
        Progression&=Wave==Number&&WavesLeft()==31-Number&&!CanStartWave()&&Planned>0;
        const FWaveRank Rank=WaveRank(WaveFormation());
        for(int32 Step=0;Step<40&&WaveRemaining>0;++Step)SpawnWaveUnits(5.f);
        int32 Tanks=0,Air=0,Infantry=0;
        float TotalHealth=0.f;
        for(const auto& O:Orcs) {
            Tanks+=IsTank(O.Kind);Air+=O.Kind==2;Infantry+=O.Kind==0;
            TotalHealth+=O.Health;
        }
        const int32 Walkers=Algo::CountIf(Orcs,[](const FSiegeOrc& Unit){return Unit.Kind==FSiegeOrc::KronexKind;});
        KronexFinale&=Walkers==int32(Number==TutorialWaveCount)&&HasActiveKronex()==(Number==TutorialWaveCount);
        if(Number==TutorialWaveCount&&!Orcs.IsEmpty()) {
            const auto& Last=Orcs.Last();
            KronexFinale&=Last.Kind==FSiegeOrc::KronexKind&&Last.Health==KronexHealth(Number)&&
                FMath::IsNearlyEqual(Last.Position.Y,RoadCenter(Last.Position.X));
        }
        Progression&=WaveRemaining==0&&Orcs.Num()==Planned&&WavesLeft()==31-Number&&!CanStartWave();
        const int32 RankCount=FMath::DivideAndRoundUp(Orcs.Num()-Walkers,Rank.Size)+Walkers;
        const float HealthPerSecond=TotalHealth/(FMath::Max(1,RankCount)*Rank.Interval());
        Progression&=TotalHealth>PreviousHealth&&HealthPerSecond>PreviousHealthPerSecond;
        if(Number>1) {
            const float MaxIncrease=Number<=10?1.3f:1.35f;
            WavePace&=HealthPerSecond<=MaxIncrease*PreviousHealthPerSecond;
        }
        PreviousHealth=TotalHealth;
        PreviousHealthPerSecond=HealthPerSecond;
        const bool bTankWave=Tanks>0&&Infantry==0&&Air==0&&Walkers==0;
        TankOnlyWaves+=bTankWave;
        TankWaves&=bTankWave==(Number==12||Number==20||Number==26);
        if(bTankWave) {
            TankWaves&=Tanks==Planned&&Rank.Size==2;
        } else {
            Composition&=Infantry>PreviousInfantry;
            if(Number>=28)Composition&=Tanks>PreviousTanks&&Infantry>Tanks&&Air>0;
            else if(Number<=3)Composition&=Infantry==Planned;
            else Composition&=Tanks>PreviousTanks&&Air==0;
            if(Number==4)Composition&=Tanks==1;
            if(Number==5)FifthWave&=Tanks==4&&Infantry==74;
            PreviousTanks=Tanks;
            PreviousInfantry=Infantry;
        }

        int32 SmallestEscort=MAX_int32;
        for(int32 First=0;!bTankWave&&First<Orcs.Num()-Walkers;First+=Rank.Size) {
            int32 RankInfantry=0,RankTanks=0;
            const int32 End=FMath::Min(First+Rank.Size,Orcs.Num()-Walkers);
            for(int32 I=First;I<End;++I) {
                RankInfantry+=Orcs[I].Kind==0;
                RankTanks+=IsTank(Orcs[I].Kind);
            }
            InfantryGroups&=RankInfantry>=4&&RankTanks<=2;
            if(Number==5)FifthWave&=RankTanks<=1;
            if(RankTanks>0)SmallestEscort=FMath::Min(SmallestEscort,RankInfantry);
        }
        if(Tanks>0&&!bTankWave) {
            InfantryGroups&=SmallestEscort>=6&&SmallestEscort>=PreviousEscort;
            PreviousEscort=SmallestEscort;
        }
        Alive=0;Orcs.Reset();Crowd->ClearInstances();
        UpdateWaveProgress(0.f);
        Progression&=WavesLeft()==30-Number&&Finished==(Number==30)&&Wave==FMath::Min(30,Number+1);
    }
    StartWave();
    Check(TEXT("all 30 tutorial waves start automatically and increase total health and health spawned per second"),
        Progression&&Wave==30&&WaveRemaining==0&&Finished&&!CanStartWave());
    Check(TEXT("spawned health per second rises by at most 30 percent per opening wave and 35 percent thereafter"),WavePace);
    Check(TEXT("Hunter tanks start in wave four, and the infantry and Hunter counts increase across mixed waves"),Composition);
    Check(TEXT("wave five sends four Hunters in separate groups with 74 infantry in total"),FifthWave);
    Check(TEXT("waves 12, 20 and 26 send only Hunter pairs and tank-only waves stay within 30 percent"),
        TankWaves&&TankOnlyWaves>0&&TankOnlyWaves*10<=TutorialWaveCount*3);
    Check(TEXT("in mixed waves infantry attacks in groups of at least four and escorts every tank rank with at least six"),InfantryGroups);
    Check(TEXT("one Kronex follows the last combined convoy without displacing its members"),KronexFinale);

    Reset();StartWave();SpawnWaveUnits(.025f);
    bool OpeningStream=Alive==8&&Orcs.Num()==8&&WaveRemaining==48;
    for(int32 I=0;I<Orcs.Num();++I)Damage(I,Orcs[I].Health,FlamethrowerTower);
    UpdateCrowd();UpdateWaveProgress(0.f);
    SpawnWaveUnits(1.f);
    OpeningStream&=Wave==1&&Alive==0&&WaveRemaining==48;
    SpawnWaveUnits(3.f);
    OpeningStream&=Wave==1&&Alive==8&&WaveRemaining==40;
    Check(TEXT("the opening wave keeps sending groups after a flamethrower wipes out the first rank"),OpeningStream);

    Reset();
    SpawnKronex(TerrainCenterX);
    UpdateCrowd();
    const auto ReadKronexFeet=[&] {
        TArray<FTransform> Feet;
        for(int32 I=0;I<KronexPieces.Num();++I) if(KronexPieces[I].Finish==2) {
            FTransform Foot;
            if(KronexMeshes[I]->GetInstanceTransform(0,Foot)) Feet.Add(Foot);
        }
        return Feet;
    };
    const auto RestFeet=ReadKronexFeet();
    for(int32 Step=0;Step<24;++Step) Simulate(1.f/30.f);
    UpdateCrowd();
    const auto MovingFeet=ReadKronexFeet();
    bool AllFeetAnimated=RestFeet.Num()==6&&MovingFeet.Num()==6;
    for(int32 I=0;AllFeetAnimated&&I<RestFeet.Num();++I)
        AllFeetAnimated&=!RestFeet[I].GetRotation().Equals(MovingFeet[I].GetRotation(),.01);
    Check(TEXT("six Kronex feet articulate while it advances and no tank treads appear"),
        AllFeetAnimated&&Orcs[0].Position.X>TerrainCenterX+60.f&&TankTrackMesh->GetNumSections()==0);
    const auto KronexRespondsToMotion=[](const auto& Mesh) {
        constexpr int32 Index=SiegeVehicleRender::KronexMotionIndex;
        return Mesh&&Mesh->PerInstanceSMCustomData.IsValidIndex(Index)&&Mesh->PerInstanceSMCustomData[Index]==1.f;
    };
    Check(TEXT("moving Kronex parts reject temporal history"),Algo::AnyOf(KronexMeshes,KronexRespondsToMotion));
    SetPaused(true);
    RefreshCombatMeshes();
    const auto PausedFeet=ReadKronexFeet();
    bool HoldsPose=PausedFeet.Num()==MovingFeet.Num();
    for(int32 I=0;HoldsPose&&I<MovingFeet.Num();++I) HoldsPose&=MovingFeet[I].Equals(PausedFeet[I]);
    Check(TEXT("Kronex keeps the same pose and resumes temporal accumulation on pause"),
        HoldsPose&&!bVehicleRenderTransformsMoved&&!Algo::AnyOf(KronexMeshes,KronexRespondsToMotion));
    const float BossHealth=Orcs[0].Health;
    Damage(0,BossHealth,3);
    const bool RejectsAA=Orcs[0].Health==BossHealth&&Orcs[0].Alive;
    Damage(0,BossHealth,SiegeLaserTower);
    UpdateCrowd();
    Check(TEXT("Kronex is a ground target and is removed when defeated"),RejectsAA&&Alive==0&&!HasActiveKronex()&&
        ReadKronexFeet().IsEmpty()&&Gold==1800);
    Check(TEXT("a lethal first hit leaves the complete Kronex wreck burning"),
        TankWrecks.Num()==1&&TankWrecks[0].KronexDamageStage==0&&TankDamageFire->GetInstanceCount()>=2&&
        Algo::AllOf(KronexWreckMeshes,[](const auto& Mesh){return Mesh->GetInstanceCount()==1;}));
    int32 BossDeathSystems=0;
    for(const auto& Entry:ActiveCombatExplosions) {
        if(!IsValid(Entry.Key.Get()))continue;
        const auto* System=Entry.Key->GetAsset();
        if(System&&System->GetEmitterHandles().Num()>2&&
            (System==KronexExplosionSystems[0]||System==KronexExplosionSystems[1]))++BossDeathSystems;
    }
    Check(TEXT("Kronex death launches two full archived Niagara explosions"),BossDeathSystems==2);

    const auto AdvanceToKronexBeam=[&] {
        for(int32 Step=0;Step<280&&!Orcs[0].KronexFiring;++Step)Simulate(.025f);
        return Orcs[0].KronexFiring&&KronexTargetPad(Orcs[0])!=INDEX_NONE;
    };
    Reset();Gold=100000;Wave=30;
    const float AttackX=Pads[0].Position.X-500.f;
    SpawnKronex(AttackX);
    const bool BuiltTarget=Build(0,0);
    for(int32 Step=0;Step<40;++Step)Simulate(.025f);
    UpdateCrowd();UpdateWeaponFX(0.f);
    Check(TEXT("Kronex walks before scanning or damaging towers and has the health of twenty Hunters"),
        BuiltTarget&&Orcs[0].BossMaxHealth==20*TankMaxHealth(Wave)&&Orcs[0].Position.X>AttackX+80.f&&
        Orcs[0].KronexScanElapsed==0.f&&Pads[0].Health==1000.f&&WeaponFX->GetInstanceCount()==0);
    for(int32 Step=0;Step<160&&Orcs[0].KronexScanElapsed==0.f;++Step)Simulate(.025f);
    const float ScanX=Orcs[0].Position.X;
    Simulate(.75f);
    UpdateCrowd();UpdateWeaponFX(0.f);
    Check(TEXT("Kronex holds position and casts three separate radar rays without attacking during the scan"),
        Orcs[0].Position.X==ScanX&&Orcs[0].KronexScanElapsed>.75f&&Orcs[0].KronexTargetTowerId==0&&
        LaserImpactFX->GetInstanceCount()==7&&Pads[0].Health==1000.f&&KronexBeamAudio.IsEmpty());
    for(int32 Step=0;Step<60&&KronexTargetPad(Orcs[0])==INDEX_NONE;++Step)Simulate(.025f);
    const float InitialYaw=Orcs[0].KronexAimYaw;
    Simulate(.15f);
    const float YawDelta=FMath::Abs(FMath::FindDeltaAngleDegrees(InitialYaw,Orcs[0].KronexAimYaw));
    UpdateCrowd();UpdateWeaponFX(0.f);
    Check(TEXT("Kronex keeps scanning as it turns at a limited speed toward the selected tower"),
        KronexTargetPad(Orcs[0])==0&&!Orcs[0].KronexFiring&&Pads[0].Health==1000.f&&
        LaserImpactFX->GetInstanceCount()==7&&WeaponFX->GetInstanceCount()==0&&KronexBeamAudio.IsEmpty()&&
        FMath::Abs(InitialYaw)<=FKronexBoss::TurretYawSpeed*.025f+.01f&&
        YawDelta>0.f&&YawDelta<=FKronexBoss::TurretYawSpeed*.15f+.01f);
    for(int32 Step=0;Step<120&&Orcs[0].KronexScanElapsed<.15f&&!Orcs[0].KronexFiring;++Step) {
        Simulate(.025f);
        UpdateCrowd();
    }
    UpdateWeaponFX(0.f);
    FTransform LowScanSpot,HighScanSpot;
    constexpr int32 CenterScanSpot=4;
    const bool LowSpotFound=LaserImpactFX->GetInstanceTransform(CenterScanSpot,LowScanSpot,true);
    for(int32 Step=0;Step<12;++Step) {Simulate(.025f);UpdateCrowd();}
    UpdateWeaponFX(0.f);
    Check(TEXT("Kronex sweeps the selected tower from low to high before starting its beam or dealing damage"),
        LowSpotFound&&LaserImpactFX->GetInstanceTransform(CenterScanSpot,HighScanSpot,true)&&
        FVector::Dist2D(HighScanSpot.GetLocation(),Pads[0].Position)<1.&&
        HighScanSpot.GetLocation().Z>LowScanSpot.GetLocation().Z+10.&&
        Orcs[0].KronexScanElapsed<FKronexBoss::TargetScanSeconds&&Orcs[0].Position.X==ScanX&&
        !Orcs[0].KronexFiring&&Pads[0].Health==1000.f&&KronexBeamAudio.IsEmpty());
    const bool HasTarget=AdvanceToKronexBeam();
    UpdateCrowd();UpdateWeaponFX(0.f);
    const int32 FiringId=Orcs[0].Id;
    const auto* Loop=KronexBeamAudio.FindRef(FiringId).Get();
    const auto InitialImpactFrame=LaserImpactFX->PerInstanceSMCustomData.IsValidIndex(2)?
        LaserImpactFX->PerInstanceSMCustomData[2]:-1.f;
    GameTime+=.15f;
    UpdateWeaponFX(.15f);
    Check(TEXT("Kronex sustains the original Mentaris loop and animates the cyan hit atlas on the tower"),
        HasTarget&&Loop&&Loop==KronexBeamAudio.FindRef(FiringId)&&KronexBeamLoop&&KronexBeamLoop->bLooping&&
        Loop->Sound==KronexBeamLoop&&LaserImpactFX->GetInstanceCount()==1&&
        LaserImpactFX->PerInstanceSMCustomData.IsValidIndex(2)&&LaserImpactFX->PerInstanceSMCustomData[0]==17.f&&
        LaserImpactFX->PerInstanceSMCustomData[2]!=InitialImpactFrame);
    SetPaused(true);
    const bool AudioPauses=Loop&&Loop->GetPlayState()==EAudioComponentPlayState::Paused;
    SetPaused(false);
    Check(TEXT("pausing a live Kronex beam pauses its audio and continuing reuses the same component"),
        AudioPauses&&Loop==KronexBeamAudio.FindRef(FiringId));
    const float BeforeBurn=Pads[0].Health;
    Simulate(1.f);
    Check(TEXT("the steady Kronex beam deals 120 tower damage per second"),HasTarget&&
        FMath::IsNearlyEqual(BeforeBurn-Pads[0].Health,120.f,.025f)&&Orcs[0].Position.X==ScanX);
    const float TimeToBurn=Pads[0].Health/FKronexBoss::TowerDamagePerSecond;
    const FVector TowerBase=Pads[0].Position;
    Simulate(TimeToBurn-.025f);
    const bool TowerStillStanding=Pads[0].Kind==0&&FMath::IsNearlyEqual(Pads[0].Health,3.f,.025f);
    const bool NoEarlyTowerExplosion=ActiveCombatExplosions.IsEmpty();
    Simulate(.025f);
    UpdateCrowd();UpdateWeaponFX(0.f);
    Check(TEXT("Kronex releases its beam, impact and audio when the tower burns through"),
        TowerStillStanding&&Pads[0].Kind==INDEX_NONE&&Orcs[0].KronexTowersBurned==1&&
        KronexBeamAudio.IsEmpty()&&LaserImpactFX->GetInstanceCount()==0);
    const UNiagaraComponent* TowerBurst=ActiveCombatExplosions.Num()==1?
        ActiveCombatExplosions.CreateConstIterator().Key().Get():nullptr;
    const bool TowerFireballOnly=TowerExplosion&&TowerExplosion->GetNumEmitters()==1&&
        TowerExplosion->GetEmitterHandle(0).GetIsEnabled()&&
        TowerExplosion->GetEmitterHandle(0).GetName()==TEXT("NE_Fireball01001");
    Check(TEXT("tower destruction launches one multi-lobed fireball at the foundation"),
        NoEarlyTowerExplosion&&TowerBurst&&TowerBurst->GetAsset()==TowerExplosion&&
        TowerBurst->GetComponentLocation().Equals(TowerBase+FVector(0,0,16))&&
        TowerFireballOnly);

    Reset();Gold=100000;Build(0,0);SpawnKronex(AttackX);
    const bool AttackingBeforeStun=AdvanceToKronexBeam();
    const float StunStart=GameTime;
    constexpr int32 ExpectedTeslaHits=12;
    for(int32 Hit=0;Hit<ExpectedTeslaHits-1;++Hit)Damage(0,1.f,TeslaTower);
    const bool Charges=Orcs[0].TeslaCharge==ExpectedTeslaHits-1&&Orcs[0].StunTimeLeft(GameTime)==0.f;
    Damage(0,1.f,TeslaTower);
    const bool Stuns=Orcs[0].TeslaCharge==0&&FMath::IsNearlyEqual(Orcs[0].StunTimeLeft(GameTime),5.f,.001f)&&
        FMath::IsNearlyEqual(Orcs[0].NextStunTime,StunStart+10.f,.001f);
    const float ProtectedHealth=Pads[0].Health;
    const FVector2f StunnedPosition=Orcs[0].Position;
    GameTime=StunStart+4.99f;Simulate(.025f);UpdateCrowd();UpdateWeaponFX(0.f);
    Check(TEXT("the twelfth Tesla hit stops the boss movement and interrupts its attack for five seconds"),
        AttackingBeforeStun&&Charges&&Stuns&&Orcs[0].Position==StunnedPosition&&Pads[0].Health==ProtectedHealth&&
        KronexBeamAudio.IsEmpty()&&LaserImpactFX->GetInstanceCount()==0);
    GameTime=StunStart+5.001f;Simulate(.025f);
    Check(TEXT("Kronex resumes attacking once its five-second stun expires"),Pads[0].Health<ProtectedHealth);
    GameTime=StunStart+9.99f;
    for(int32 Hit=0;Hit<ExpectedTeslaHits;++Hit)Damage(0,1.f,TeslaTower);
    Check(TEXT("Tesla hits cannot recharge the stun before ten seconds"),
        Orcs[0].TeslaCharge==0&&Orcs[0].StunTimeLeft(GameTime)==0.f);
    GameTime=StunStart+10.f;
    for(int32 Hit=0;Hit<ExpectedTeslaHits;++Hit)Damage(0,1.f,TeslaTower);
    Check(TEXT("Tesla can stun Kronex again after the ten-second interval"),
        FMath::IsNearlyEqual(Orcs[0].StunTimeLeft(GameTime),5.f,.001f));
    GameTime=StunStart;

    Reset();Gold=100000;Build(0,0);SpawnKronex(AttackX);
    const bool RepairTarget=AdvanceToKronexBeam();
    for(int32 Step=0;Step<160;++Step)Simulate(.025f);
    const bool Repaired=Repair(0);
    for(int32 Step=0;Step<180;++Step) {Simulate(.025f);UpdateTowerHealth(.025f);}
    Check(TEXT("repair keeps a tower alive longer than the unrepaired burn duration"),
        RepairTarget&&Repaired&&Pads[0].Kind==0&&Pads[0].Health>300.f&&Orcs[0].KronexTowersBurned==0);

    Reset();Gold=100000;Wave=30;
    // The limit concerns six reachable towers. On the pass, put one in each terrace group.
    const TArray<int32> CapTestPads=IsPassMission()?
        TArray<int32>{0,9,3,12,6,15}:TArray<int32>{0,1,2,3,4,5};
    for(int32 Pad:CapTestPads)Build(Pad,0);
    SpawnKronex(AttackX);
    constexpr float CapTestStep=.1f;
    const int32 CapTestSteps=FMath::CeilToInt((MissionLength()/InfantryMarchSpeed+100.f)/CapTestStep);
    for(int32 Step=0;Step<CapTestSteps&&Orcs[0].Alive&&Orcs[0].KronexTowersBurned<KronexTowerLimit;++Step)
        Simulate(CapTestStep);
    const float PositionAfterFifth=Orcs[0].Position.X;
    for(int32 Step=0;Step<65;++Step)Simulate(.1f);
    int32 TowersStillStanding=0;
    for(int32 Pad:CapTestPads)TowersStillStanding+=Pads[Pad].Kind==0;
    UE_LOG(LogTemp,Display,TEXT("Kronex cap review: %d towers burned, %d standing, advanced %.1f cm."),
        Orcs[0].KronexTowersBurned,TowersStillStanding,Orcs[0].Position.X-PositionAfterFifth);
    Check(TEXT("Kronex walks on after five towers and leaves the sixth standing"),
        Orcs[0].KronexTowersBurned==5&&Orcs[0].Position.X>PositionAfterFifth+650.f&&TowersStillStanding==1);

    Reset();Wave=30;SpawnKronex(TerrainCenterX);UpdateCrowd();
    const float MaxBossHealth=Orcs[0].BossMaxHealth;
    Damage(0,MaxBossHealth*.29f/.8f,1);
    UpdateCrowd();
    const bool CleanBeforeThreshold=TankDamageFire->GetInstanceCount()==0;
    Damage(0,MaxBossHealth*.01f/.8f,1);
    UpdateCrowd();
    const bool StartsBurning=TankDamageFire->GetInstanceCount()==1&&ActiveCombatExplosions.IsEmpty();
    const auto& FirstScorch=KronexMeshes[2]->PerInstanceSMCustomData;
    const auto& FirstSite=FKronexBoss::DamageSites[0];
    const bool FirstScorchLocal=FirstScorch.Num()==SiegeVehicleRender::KronexMotionIndex+1&&FirstScorch[3]>0.f&&FirstScorch[7]==0.f&&
        FVector(FirstScorch[0],FirstScorch[1],FirstScorch[2]).Equals(FirstSite.Offset);
    const bool GunClean=Algo::AllOf(KronexMeshes[FKronexBoss::GunPiece]->PerInstanceSMCustomData,
        [](float Value){return Value==0.f;});
    const FVector FirstJoint=KronexLastPose.FindChecked(Orcs[0].Id)[5].GetLocation();
    Damage(0,MaxBossHealth*.20f/.8f,1);
    UpdateCrowd();
    const bool FirstLegDetached=KronexDebris.Num()==4&&TankDamageFire->GetInstanceCount()==3;
    const auto* FirstBlast=ActiveCombatExplosions.Num()==1?ActiveCombatExplosions.CreateConstIterator().Key().Get():nullptr;
    const bool FirstBlastAtJoint=FirstBlast&&FirstBlast->GetComponentLocation().Equals(FirstJoint,1.)&&
        FirstBlast->GetComponentScale().Equals(FVector(.36));
    Damage(0,MaxBossHealth*.30f/.8f,1);
    UpdateCrowd();
    Check(TEXT("boss damage starts at thirty percent and adds fires and detachable parts at later thresholds"),
        CleanBeforeThreshold&&StartsBurning&&FirstLegDetached&&KronexDebris.Num()==9&&
        TankDamageFire->GetInstanceCount()==6&&FKronexBoss::DamageStage(Orcs[0].Health,MaxBossHealth)==6);
    TSet<const UNiagaraSystem*> DetachmentVariants;
    for(const auto& Entry:ActiveCombatExplosions) {
        const auto* System=Entry.Key->GetAsset();
        if(System==TankExplosionSystems[0]||System==TankExplosionSystems[1])DetachmentVariants.Add(System);
    }
    Check(TEXT("each detached Kronex part gets one reduced Hunter explosion at the joint"),
        FirstBlastAtJoint&&ActiveCombatExplosions.Num()==3&&DetachmentVariants.Num()==2);
    const auto& BodyScorch=KronexMeshes[2]->PerInstanceSMCustomData;
    const auto& DetachedFinish=KronexMeshes[5]->PerInstanceSMCustomData;
    auto* DebrisMaterial=Cast<UMaterialInstanceDynamic>(KronexMeshes[5]->GetMaterial(0));
    auto* HunterWreckMaterial=Cast<UMaterialInstanceDynamic>(HunterWrecks->GetMaterial(0));
    const bool DebrisUsesHunterWreck=DetachedFinish.Num()==SiegeVehicleRender::KronexMotionIndex+1&&DetachedFinish[3]<0.f&&
        DebrisMaterial&&HunterWreckMaterial&&DebrisMaterial->K2_GetTextureParameterValue(TEXT("WreckMap"))==
            HunterWreckMaterial->K2_GetTextureParameterValue(TEXT("Color"));
    Check(TEXT("Kronex scorch follows fire anchors and detached parts use Hunter wreck texture"),
        FirstScorchLocal&&GunClean&&DebrisUsesHunterWreck&&BodyScorch.Num()==SiegeVehicleRender::KronexMotionIndex+1&&BodyScorch[3]>0.f&&BodyScorch[7]>0.f);
    const auto& LatestSite=FKronexBoss::DamageSites[5];
    const auto& DamagePose=KronexLastPose.FindChecked(Orcs[0].Id)[LatestSite.Piece];
    const FVector LastDamagePoint=DamagePose.TransformPosition(LatestSite.Offset);
    Check(TEXT("each damaging hit adds one compact spark burst at its latest damaged part"),
        BossSparkBursts.Num()==3&&FVector::Dist(LastDamagePoint,BossSparkBursts.Last().Origin)<12.f);
    GameTime+=.25f;
    UpdateWeaponFX(0.f);
    Check(TEXT("local boss sparks expire within a quarter second"),BossSparkBursts.IsEmpty());

    const int32 CratersBeforeKronexDeath=GroundCraters.Num();
    Damage(0,Orcs[0].Health,SiegeLaserTower);
    UpdateCrowd();
    const float KronexExpiry=GameTime+TankWreckBurnSeconds;
    Check(TEXT("Kronex leaves one ground crater for both death fireballs"),
        GroundCraters.Num()==CratersBeforeKronexDeath+1);
    const auto WreckPartCount=[&] {
        int32 Count=0;
        for(const auto& Mesh:KronexWreckMeshes) Count+=Mesh->GetInstanceCount();
        return Count;
    };
    Check(TEXT("Kronex leaves a burning wreck without the two legs and deck plate lost before death"),
        TankWrecks.Num()==1&&TankWrecks[0].KronexDamageStage==6&&WreckPartCount()==1&&
        KronexWreckMeshes[0]->GetInstanceCount()==1&&KronexDebris.Num()==9&&TankDamageFire->GetInstanceCount()>=2);
    GameTime+=1.f;
    SpawnHorde(1,true);
    Orcs[0].Kind=1;
    Orcs[0].Position={TerrainCenterX,0};
    Damage(0,Orcs[0].Health,1);
    GameTime=KronexExpiry-TankWreckFadeSeconds;
    UpdateCrowd();
    Check(TEXT("both wreck models keep full opacity through the Hunter burn interval"),
        KronexWreckMeshes[0]->PerInstanceSMCustomData==TArray<float>{1.f}&&
        HunterWrecks->PerInstanceSMCustomData==TArray<float>{1.f});
    GameTime=KronexExpiry-1.f;
    UpdateCrowd();
    Check(TEXT("the Kronex wreck fades with the Hunter timing while the newer Hunter stays visible"),
        KronexWreckMeshes[0]->PerInstanceSMCustomData==TArray<float>{.5f}&&
        HunterWrecks->PerInstanceSMCustomData==TArray<float>{1.f});
    GameTime=KronexExpiry;
    UpdateCrowd();
    Check(TEXT("Kronex expires independently of a newer Hunter wreck"),
        WreckPartCount()==0&&TankWrecks.Num()==1&&TankWrecks[0].KronexDamageStage==INDEX_NONE&&
        HunterWrecks->GetInstanceCount()==1&&TankDamageFire->GetInstanceCount()>=2);
    UpdateWaveProgress(0.f);
    for(int32 Frame=0;Frame<40;++Frame) {
        GameTime+=.05f;
        RefreshCombatMeshes();
    }
    const auto Landed=KronexDebris;
    GameTime+=24.f;
    RefreshCombatMeshes();
    bool DebrisPersisted=Landed.Num()==9&&KronexDebris.Num()==Landed.Num();
    for(int32 Index=0;DebrisPersisted&&Index<Landed.Num();++Index) {
        const auto& Part=KronexDebris[Index];
        FTransform RenderPose;
        DebrisPersisted=Landed[Index].Settled&&Part.Settled&&Part.Pose.Equals(Landed[Index].Pose)&&
            KronexMeshes[Part.Piece]->GetInstanceTransform(0,RenderPose)&&RenderPose.Equals(Part.Pose,.01);
        double GroundClearance=TNumericLimits<double>::Max();
        for(const FVector3f& Vertex:KronexPieces[Part.Piece].DebrisVertices) {
            const FVector Position=Part.Pose.TransformPosition(FVector(Vertex));
            GroundClearance=FMath::Min(GroundClearance,Position.Z-Height(Position.X,Position.Y));
        }
        DebrisPersisted&=FMath::IsNearlyZero(GroundClearance,.01);
    }
    Check(TEXT("detached Kronex parts remain grounded and burn after victory and wreck cleanup"),
        Finished&&DebrisPersisted&&TankWrecks.IsEmpty()&&TankDamageFire->GetInstanceCount()==Landed.Num());

    Reset();Wave=29;StartWave();
    Check(TEXT("a new mission clears the detached boss parts and their fires"),
        KronexDebris.IsEmpty()&&TankDamageFire->GetInstanceCount()==0);
    const float CombinedInterval=WaveRank(WaveFormation()).Interval();
    const int32 CombinedRankSize=WaveRank(WaveFormation()).Size;
    bool ContinuousConvoy=true;
    float Elapsed=0.f;
    for(int32 Frame=0;Frame<520;++Frame) {
        constexpr float Dt=.025f;
        SpawnWaveUnits(Dt);Simulate(Dt);
        Elapsed+=Dt;
        ContinuousConvoy&=Orcs.Num()==(1+FMath::FloorToInt(Elapsed/CombinedInterval))*CombinedRankSize;
    }
    for(int32 First=0;First+CombinedRankSize<=Orcs.Num();First+=CombinedRankSize) {
        const auto& Tank=Orcs[First];
        const auto& Infantry=Orcs[First+2];
        const auto& Copter=Orcs[First+CombinedRankSize-1];
        ContinuousConvoy&=IsTank(Tank.Kind)&&Infantry.Kind==0&&Copter.Kind==2&&
            FMath::IsNearlyEqual(Tank.Velocity.X,InfantryMarchSpeed,.05f)&&
            FMath::IsNearlyEqual(Infantry.Velocity.X,InfantryMarchSpeed,.05f)&&
            FMath::IsNearlyEqual(Copter.Velocity.X,InfantryMarchSpeed,.05f)&&
            FMath::Abs(Tank.Position.X-Copter.Position.X)<120.f;
        if(First>0)ContinuousConvoy&=FMath::IsNearlyEqual(Orcs[First-CombinedRankSize].Position.X-Tank.Position.X,
            InfantryMarchSpeed*CombinedInterval,.05f);
    }
    Check(TEXT("the final convoy keeps spawning tanks, infantry and helicopters together at a steady cadence"),
        ContinuousConvoy&&Orcs.Num()==4*CombinedRankSize&&WaveRemaining>0);
    for(int32 Step=0;Step<24&&WaveRemaining>0;++Step) {
        SpawnWaveUnits(CombinedInterval);
        Simulate(CombinedInterval);
    }
    const bool BossHasClearance=WaveRemaining==0&&!Orcs.IsEmpty()&&Orcs.Last().Kind==FSiegeOrc::KronexKind&&
        Algo::AllOf(MakeArrayView(Orcs).Left(Orcs.Num()-1),[&](const FSiegeOrc& Unit) {
            return Unit.Position.X-Orcs.Last().Position.X>210.f;
        });
    Check(TEXT("Kronex has road clearance behind the moving final convoy"),BossHasClearance);

    const FTransform SpawnView=Camera->GetComponentTransform();
    auto* Player=GetWorld()->GetFirstPlayerController();
    int32 SpawnViewWidth=0,SpawnViewHeight=0;
    Player->GetViewportSize(SpawnViewWidth,SpawnViewHeight);
    const auto SpawnIsOffScreen=[&](const FSiegeOrc& Enemy) {
        const FVector Center=EnemyLocation(Enemy);
        for(double X:{-140.,140.})for(double Y:{-140.,140.})for(double Z:{-70.,110.}) {
            FVector2D Pixel;
            if(Player->ProjectWorldLocationToScreen(Center+FVector(X,Y,Z),Pixel)&&
                Pixel.X>=0&&Pixel.X<SpawnViewWidth&&Pixel.Y>=0&&Pixel.Y<SpawnViewHeight)return false;
        }
        return Enemy.Position.X<MapEntranceX;
    };
    bool HiddenSpawns=true,NearViewShortensApproach=false,FarViewMovesEntry=false;
    for(const FTransform& View:{SpawnView,FTransform(FRotator(-30.,180.,0.),
        FVector(TerrainCenterX-900.,0.,0.)+FRotator(30.,0.,0.).Vector()*9200.)}) {
        Camera->SetWorldTransform(View);
        Player->PlayerCameraManager->UpdateCamera(0);
        for(int32 WaveBefore:{0,3,5,11,25,27}) {
            Reset();Wave=WaveBefore;StartWave();
            SpawnWaveUnits(.15f);Simulate(.15f);
            HiddenSpawns&=!Orcs.IsEmpty()&&Algo::AllOf(Orcs,SpawnIsOffScreen);
            if(View.Equals(SpawnView))NearViewShortensApproach|=WaveEntryX>RoadSpawnX+200.f;
            else FarViewMovesEntry|=WaveEntryX<RoadSpawnX;
        }
        Reset();SpawnTestCopters();
        HiddenSpawns&=Orcs.Num()==2*CopterColumns&&Algo::AllOf(Orcs,SpawnIsOffScreen);
    }
    Camera->SetWorldTransform(SpawnView);
    Player->PlayerCameraManager->UpdateCamera(0);
    Check(TEXT("waves enter sooner in the opening view and still spawn off screen at the far camera limits"),
        HiddenSpawns&&NearViewShortensApproach&&FarViewMovesEntry);

    Reset();Wave=21;StartWave();
    const FTransform ConvoyCamera=Camera->GetComponentTransform();
    Camera->SetWorldLocation(FVector(800,400,900));
    SpawnWaveUnits(.025f);Simulate(.025f);UpdateCrowd();
    TArray<FVector2f> Starts;
    TSet<int32> Ids;
    int32 Tanks=0,GapInfantry=0,ScatteredInfantry=0;
    const float LaneScale=IsPassMission()?2.f:1.f;
    for(const auto& O:Orcs) {
        Starts.Add(O.Position);Ids.Add(O.Id);Tanks+=IsTank(O.Kind);
        const float Y=FMath::Abs(O.Position.Y-RoadCenter(O.Position.X))/LaneScale;
        GapInfantry+=O.Kind==0&&O.Position.X>WaveEntryX-80.f&&Y<60.f;
        ScatteredInfantry+=O.Kind==0&&Y>60.f&&Y<135.f;
    }
    bool Convoy=Ids.Num()==Orcs.Num()&&Tanks==2&&GapInfantry>=3&&ScatteredInfantry>=4&&
        TankBodies->GetInstanceCount()==Tanks&&TankBodies->GetStaticMesh();
    for(int32 Step=0;Step<300;++Step) {
        Simulate(.025f);
        for(int32 I=0;I<Orcs.Num();++I) {
            const auto& O=Orcs[I];
            const float RoadOffset=O.Position.Y-RoadCenter(O.Position.X);
            const float StartOffset=Starts[I].Y-RoadCenter(Starts[I].X);
            Convoy&=FMath::IsNearlyEqual(O.Position.X-Starts[I].X,(Step+1)*.025f*InfantryMarchSpeed,.02f)&&
                FMath::IsNearlyEqual(RoadOffset,StartOffset,.01f);
            for(const auto& Tank:Orcs)if(O.Kind==0&&IsTank(Tank.Kind)) {
                const FVector Local=TankTransform(Tank).InverseTransformPosition(
                    FVector(O.Position.X,O.Position.Y,Height(Tank.Position.X,Tank.Position.Y)+5.f));
                Convoy&=FMath::Abs(Local.X)>45.f||FMath::Abs(Local.Y)>24.f;
            }
        }
    }
    Check(TEXT("infantry fills gaps and keeps its spacing from Hunter hulls while both march at the same speed"),Convoy);
    DrawVehicleTrails();
    const auto* ConvoyTracks=TankTrackMesh->GetProcMeshSection(0);
    const auto* ConvoyDust=TankDustMesh->GetProcMeshSection(0);
    bool TrailsFollowRoad=Starts.Num()>=2&&ConvoyTracks&&!ConvoyTracks->ProcIndexBuffer.IsEmpty()&&
        ConvoyDust&&!ConvoyDust->ProcIndexBuffer.IsEmpty();
    if(TrailsFollowRoad) {
        const float FirstOffset=Starts[0].Y-RoadCenter(Starts[0].X);
        const float SecondOffset=Starts[1].Y-RoadCenter(Starts[1].X);
        const float LaneOffsets[]={FMath::Min(FirstOffset,SecondOffset),FMath::Max(FirstOffset,SecondOffset)};
        uint32 TrackLanes=0,DustSides[2]={};
        for(const auto& Track:TankTracks) {
            const FVector& Left=Track.Corners[0];
            const FVector& Right=Track.Corners[FSiegeTankTrackSegment::RowSize-1];
            const FVector2D Across=FVector2D(Right-Left).GetSafeNormal();
            const FVector2D Hull=FVector2D((Left+Right)*.5)+FVector2D(Across.Y,-Across.X)*TankTrailRear;
            const double Offset=Hull.Y-RoadCenter(Hull.X);
            const int32 Lane=Offset<0.?0:1;
            TrailsFollowRoad&=FMath::IsNearlyEqual(Offset,double(LaneOffsets[Lane]),2.);
            TrackLanes|=1u<<Lane;
        }
        for(const auto& Puff:TankDust) {
            const double Offset=Puff.Origin.Y-RoadCenter(Puff.Origin.X);
            const int32 Lane=Offset<0.?0:1;
            const double Side=Offset-LaneOffsets[Lane];
            const double Slope=.5*(RoadCenter(Puff.Origin.X+1.)-RoadCenter(Puff.Origin.X-1.));
            TrailsFollowRoad&=FMath::IsNearlyEqual(FMath::Abs(Side)/FMath::Sqrt(1.+Slope*Slope),double(TankTrackOuter),2.);
            DustSides[Lane]|=Side>0.?1u:2u;
        }
        TrailsFollowRoad&=TrackLanes==3&&DustSides[0]==3&&DustSides[1]==3;
    }
    Check(TEXT("both convoy Hunters leave ground tracks and dust that follow the bends in the road"),TrailsFollowRoad);
    Camera->SetWorldTransform(ConvoyCamera);

    Reset();Wave=2;LegacyWaveSpawns=true;SpawnHorde(2);
    Orcs[0].Kind=1;Orcs[0].Health=TankMaxHealth(Wave);Orcs[0].Position={600.f,0.f};
    Orcs[0].Velocity={96.f,0.f};Orcs[1].Position={400.f,0.f};
    bool ClearWhilePassing=true;
    for(int32 Step=0;Step<1600;++Step) {
        Simulate(.025f);
        const FVector2f Offset=Orcs[1].Position-Orcs[0].Position;
        if(FMath::Abs(Offset.X)<135.f)ClearWhilePassing&=FMath::Abs(Offset.Y)>=72.f;
    }
    Check(TEXT("infantry overtaking a legacy convoy Hunter clears the enlarged hull"),
        ClearWhilePassing&&Orcs[1].Position.X>Orcs[0].Position.X+135.f);

    Reset();Wave=1;StartWave();
    const int32 WaveSize=WaveRemaining;
    const float FrameTimes[]={.025f,.075f,.125f};
    float StreamTime=0.f;
    for(int32 Frame=0;Frame<360;++Frame) {
        const float Dt=FrameTimes[Frame%UE_ARRAY_COUNT(FrameTimes)];
        StreamTime+=Dt;
        if(WaveRemaining>0)SpawnWaveUnits(Dt);
        const int32 Steps=FMath::CeilToInt(Dt/.025f);
        for(int32 Step=0;Step<Steps;++Step)Simulate(Dt/Steps);
    }
    int32 InfantrySlot=0;
    bool InfantryGrid=Orcs.Num()==WaveSize&&WaveRemaining==0;
    const float FrontRankX=WaveEntryX+InfantryMarchSpeed*StreamTime;
    for(const auto& O:Orcs) {
        InfantryGrid&=O.Kind==0&&FMath::IsNearlyEqual(O.Position.X,FrontRankX-(InfantrySlot/InfantryColumns)*360.f,.12f)&&
            FMath::IsNearlyEqual(O.Position.Y-RoadCenter(O.Position.X),InfantryFileOffset(InfantrySlot%InfantryColumns),.01f)&&
            O.InfantryHeading.X>0.f;
        ++InfantrySlot;
    }
    Check(TEXT("infantry-only ranks keep their spacing along the road across variable simulation steps"),
        InfantryGrid&&InfantrySlot>InfantryColumns);
    Reset();Wave=FirstPreviousAirWave;PreviousWavePlan=true;
    WaveRemaining=TutorialWaveSize(Wave,true);
    SpawnClock=WaveRank(WaveFormation()).Interval();
    for(int32 Frame=0;Frame<75;++Frame) {
        SpawnWaveUnits(.025f);Simulate(.025f);
    }
    bool AirGrid=true;
    int32 AirSlot=0;
    const float GridFrontX=WaveEntryX+CopterSpeed*1.875f;
    for(const auto& O:Orcs)if(O.Kind==2) {
        const FVector Expected(GridFrontX-(AirSlot/CopterColumns)*CopterSpacing,
            (AirSlot%CopterColumns-1)*CopterSpacing,CopterAltitude);
        AirGrid&=EnemyLocation(O).Equals(Expected,.01);
        ++AirSlot;
    }
    UpdateCrowd();
    Check(TEXT("copters from different spawn ticks fly in three equally spaced columns and rows"),
        AirGrid&&AirSlot==6&&Orcs.Num()==6&&Copters->GetInstanceCount()==6&&Copters->GetStaticMesh());
    const FVector AirAt=EnemyLocation(Orcs[0]);Check(TEXT("copters fly above the terrain"),AirAt.Z-Height(AirAt.X,AirAt.Y)>300);
    const float AirHP=Orcs[0].Health;
    for(int32 Kind:{0,1,2,4,5})Damage(0,9999,Kind);
    Check(TEXT("ground weapons cannot damage copters even through direct damage entry"),Orcs[0].Alive&&Orcs[0].Health==AirHP);
    Reset();StartBonusTankWave();
    bool QueuedAtEntrance=BonusTankWave&&Wave==0&&Orcs.Num()==12;
    for(int32 I=0;I<Orcs.Num();++I) {
        const auto& O=Orcs[I];
        QueuedAtEntrance&=IsTank(O.Kind)&&O.TankLane==I%3&&O.Position.X==MapEntranceX+65.f-(I/3)*TankGap;
    }
    Simulate(.25f);
    Check(TEXT("bonus Hunter columns queue at the left entrance and advance along the route"),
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
            FMath::IsNearlyEqual(FMath::Abs(AcrossTrack), double(TankTrackOuter), .01);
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
    FTransform AirPose;
    Check(TEXT("the copter is 30 percent larger than its previous size"),
        HadTankTransform&&TankBefore.GetScale3D().Equals(FVector(3.75))&&
        Copters->GetInstanceTransform(0,AirPose)&&AirPose.GetScale3D().Equals(FVector(2.625*1.3)));
    FTransform WheelBefore, WheelAfter, WheelPrevious, UpperBefore, UpperAfter, LowerBefore, LowerAfter;
    const bool HadWheels=HunterRoadWheels->GetInstanceCount()==12 && HunterSprockets->GetInstanceCount()==4 &&
        HunterRoadWheels->GetInstanceTransform(0,WheelBefore);
    const bool HadRotors=CopterUpperRotors->GetInstanceCount()==2 && CopterLowerRotors->GetInstanceCount()==2 &&
        CopterUpperRotors->GetInstanceTransform(0,UpperBefore) && CopterLowerRotors->GetInstanceTransform(0,LowerBefore);
    const float ScrollBefore=TankBodies->PerInstanceSMCustomData.IsEmpty()?0.f:TankBodies->PerInstanceSMCustomData[0];
    Simulate(.025f);UpdateCrowd();
    const bool HasTankTransform=TankBodies->GetInstanceTransform(0,TankAfter);
    Check(TEXT("moving Hunters provide their previous rendered transform"),
        HadTankTransform && HasTankTransform &&
        TankBodies->GetInstancePrevTransform(0,TankPrevious) && TankPrevious.Equals(TankBefore) &&
        TankAfter.GetLocation().X>TankBefore.GetLocation().X);
    const float ScrollAfter=TankBodies->PerInstanceSMCustomData.IsEmpty()?0.f:TankBodies->PerInstanceSMCustomData[0];
    Check(TEXT("Hunter movement scrolls the belt atlas and rolls the wheels on their axles"),
        HadWheels && ScrollAfter!=ScrollBefore && HunterRoadWheels->GetInstanceTransform(0,WheelAfter) &&
        HunterRoadWheels->GetInstancePrevTransform(0,WheelPrevious) && WheelPrevious.Equals(WheelBefore) &&
        !WheelAfter.GetRotation().Equals(WheelBefore.GetRotation()) &&
        WheelAfter.GetLocation().Equals(TankAfter.TransformPosition(HunterAxles[1])));
    Check(TEXT("airborne copters counter-rotate the two blades around each hub"),
        HadRotors && CopterUpperRotors->GetInstanceTransform(0,UpperAfter) &&
        CopterLowerRotors->GetInstanceTransform(0,LowerAfter) &&
        !UpperAfter.GetRotation().Equals(UpperBefore.GetRotation()) &&
        UpperAfter.GetRotation().Equals(LowerAfter.GetRotation().Inverse()) &&
        UpperAfter.GetLocation().Equals(LowerAfter.GetLocation()));
    const auto VehicleDetailEnabled=[&] {
        return Camera->PostProcessSettings.WeightedBlendables.Array.ContainsByPredicate([&](const FWeightedBlendable& Entry) {
            return Entry.Object.Get()==VehicleDetailMaterial.Get()&&Entry.Weight>0.f;
        });
    };
    const UInstancedStaticMeshComponent* MovingMeshes[]={TankBodies,HunterRoadWheels,HunterSprockets,
        Copters,CopterUpperRotors,CopterLowerRotors};
    const auto HasMotionResponse=[](const UInstancedStaticMeshComponent* Mesh) {
        constexpr int32 Index=SiegeVehicleRender::ArmorMotionIndex;
        return Mesh->PerInstanceSMCustomData.IsValidIndex(Index)&&Mesh->PerInstanceSMCustomData[Index]==1.f;
    };
    Check(TEXT("moving Hunter and copter parts share the detail pass and reject temporal history"),
        VehicleDetailEnabled()&&Algo::AllOf(MovingMeshes,HasMotionResponse)&&
        Algo::AllOf(MovingMeshes,[](const UInstancedStaticMeshComponent* Mesh) {
            return Mesh->bRenderCustomDepth&&Mesh->CustomDepthStencilValue==1;
        }));
    FTransform AirPrevious, UpperPrevious, LowerPrevious;
    Check(TEXT("copters provide the actual previous hull and rotor poses and scale the rotor hubs with the hull"),
        Copters->GetInstancePrevTransform(0,AirPrevious)&&AirPrevious.Equals(AirPose)&&
        CopterUpperRotors->GetInstancePrevTransform(0,UpperPrevious)&&UpperPrevious.Equals(UpperBefore)&&
        CopterLowerRotors->GetInstancePrevTransform(0,LowerPrevious)&&LowerPrevious.Equals(LowerBefore)&&
        UpperAfter.GetScale3D().Equals(AirPose.GetScale3D())&&LowerAfter.GetScale3D().Equals(AirPose.GetScale3D())&&
        UpperBefore.GetLocation().Equals(AirPose.TransformPosition(CopterRotorHubs[0])));
    SetPaused(true);
    RefreshCombatMeshes();
    Check(TEXT("paused Hunter and copter parts resume temporal accumulation"),
        HasTankTransform&&TankBodies->GetInstancePrevTransform(0,TankPrevious)&&TankPrevious.Equals(TankAfter)&&
        CopterUpperRotors->GetInstancePrevTransform(0,UpperPrevious)&&UpperPrevious.Equals(UpperAfter)&&
        !VehicleDetailEnabled()&&!Algo::AnyOf(MovingMeshes,HasMotionResponse));
    SetPaused(false);
    FTransform StillWheel, StillRotor;
    Check(TEXT("refreshing without a simulation step holds the belt, wheels and rotors in place"),
        !TankBodies->PerInstanceSMCustomData.IsEmpty() && TankBodies->PerInstanceSMCustomData[0]==ScrollAfter &&
        HunterRoadWheels->GetInstanceTransform(0,StillWheel) && StillWheel.Equals(WheelAfter) &&
        CopterUpperRotors->GetInstanceTransform(0,StillRotor) && StillRotor.Equals(UpperAfter));
    for (auto& Orc : Orcs) Orc.Alive=false;
    Simulate(2.5f);DrawVehicleTrails();
    Check(TEXT("emitted air and dust dissipate after a unit is gone while the tread marks linger"),
        AirTrails.IsEmpty() && TankDust.IsEmpty() && !TankTracks.IsEmpty() && TankTracks.First().Corners[0]==FirstMark);
    auto* HunterArmor=CombatModelMaterials[0].Get();
    auto* CopterArmor=CombatModelMaterials[1].Get();
    Check(TEXT("Hunter, copters and Virex share the same temporal armor material"),
        HunterArmor->GetMaterial()->GetFName()==TEXT("M_HunterMotionArmor_R2") &&
        CopterArmor->GetMaterial()==HunterArmor->GetMaterial() &&
        StrikeBombers->GetMaterial(0)->GetMaterial()==HunterArmor->GetMaterial() &&
        CopterArmor->K2_GetVectorParameterValue(TEXT("Team"))==HunterArmor->K2_GetVectorParameterValue(TEXT("Team")) &&
        CopterUpperRotors->GetMaterial(0)==CopterArmor && CopterLowerRotors->GetMaterial(0)==CopterArmor);
    Camera->SetWorldTransform(TrailCamera);
    Reset();
    Check(TEXT("reset clears all vehicle trails"), AirTrails.IsEmpty() && TankTracks.IsEmpty() && TankDust.IsEmpty());
    auto& AirStrike=AbilityProgress.Areas.AddDefaulted_GetRef();
    AirStrike.Ability=ESiegeAbility::Bombardment;
    AirStrike.Center={TerrainCenterX,0.};
    AirStrike.StartedAt=GameTime;
    AirStrike.FlightSequence=true;
    DrawStrikeEffects();
    FTransform BomberStart, BomberCurrent, BomberPrevious;
    const bool HadBomber=StrikeBombers->GetInstanceTransform(0,BomberStart);
    GameTime+=1.f/30.f;
    DrawStrikeEffects();
    Check(TEXT("moving Virex writes its previous pose and enables the shared detail pass"),
        HadBomber&&StrikeBombers->GetInstanceTransform(0,BomberCurrent)&&!BomberCurrent.Equals(BomberStart)&&
        StrikeBombers->GetInstancePrevTransform(0,BomberPrevious)&&BomberPrevious.Equals(BomberStart)&&
        HasMotionResponse(StrikeBombers)&&VehicleDetailEnabled());
    SetPaused(true);
    DrawStrikeEffects();
    Check(TEXT("on pause Virex resumes temporal accumulation at the same pose"),
        StrikeBombers->GetInstancePrevTransform(0,BomberPrevious)&&BomberPrevious.Equals(BomberCurrent)&&
        !HasMotionResponse(StrikeBombers)&&!VehicleDetailEnabled());
    Reset();
    DrawStrikeEffects();
    const FRandomStream SavedExplosionRandom = TankExplosionRandom;
    TankExplosionRandom.Initialize(61);
    SpawnHorde(24);
    bool OneExplosionPerTank = Orcs.Num() == 24;
    bool OneCraterPerTank = GroundCraters.IsEmpty();
    TSet<const USoundWave*> TankSamples;
    for (const USoundWave* Sound : TankDeathSounds) if (Sound && Sound->GetDuration() > 0) TankSamples.Add(Sound);
    bool DeathSoundsRotate = TankSamples.Num() == 4;
    for (int32 Index = 0; Index < Orcs.Num(); ++Index) {
        Orcs[Index].Kind = 1;
        const int32 PreviousSound = NextTankDeathSound;
        Damage(Index, 1, 0);
        OneExplosionPerTank &= ActiveCombatExplosions.Num() == Index;
        OneCraterPerTank &= GroundCraters.Num() == Index;
        DeathSoundsRotate &= NextTankDeathSound == PreviousSound;
        Damage(Index, 100000, 0);
        Damage(Index, 100000, 0);
        OneExplosionPerTank &= ActiveCombatExplosions.Num() == Index + 1;
        OneCraterPerTank &= GroundCraters.Num() == Index + 1;
        DeathSoundsRotate &= NextTankDeathSound == (PreviousSound + 1) % 4;
    }
    TSet<const UNiagaraSystem*> UsedExplosionSystems;
    for (const auto& Entry : ActiveCombatExplosions) UsedExplosionSystems.Add(Entry.Key->GetAsset());
    Check(TEXT("tanks spawn one of the two Hunter Niagara systems only when killed"),
        OneExplosionPerTank && UsedExplosionSystems.Num() == 2 &&
        UsedExplosionSystems.Contains(TankExplosionSystems[0]) && UsedExplosionSystems.Contains(TankExplosionSystems[1]) &&
        Effects.IsEmpty() && Kills == 24 && Alive == 0);
    Check(TEXT("either Hunter explosion leaves one ground crater only on death"),OneCraterPerTank);
    if(!GroundCraters.IsEmpty()) {
        const auto Crater=GroundCraters[0].Mesh;
        auto* Mesh=Crater.Get();
        const auto* Parent=Mesh?Mesh->GetMaterial(0)->GetMaterial():nullptr;
        const float TimeOfDeath=GameTime;
        Check(TEXT("crater samples the terrain without adding collision"),
            Mesh&&Mesh->GetCollisionEnabled()==ECollisionEnabled::NoCollision&&
            Mesh->GetProcMeshSection(0)&&Parent&&Parent->MaterialDomain==MD_DeferredDecal);
#if WITH_EDITOR
        const auto* Inputs=Parent?Parent->GetEditorOnlyData():nullptr;
        Check(TEXT("crater material connects the normal and circular opacity outputs"),
            Inputs&&Inputs->Normal.IsConnected()&&Inputs->Normal.OutputIndex==1&&
            Inputs->Opacity.IsConnected()&&Inputs->Opacity.OutputIndex==2);
#endif
        GameTime=TimeOfDeath+1.75f;
        UpdateGroundCraters();
        auto* Material=Mesh?Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0)):nullptr;
        Check(TEXT("blast craters fade during the last half-second"),
            Material&&FMath::IsNearlyEqual(Material->K2_GetScalarParameterValue(FName(TEXT("Fade"))),.5f));
        GameTime=TimeOfDeath+2.f;
        UpdateGroundCraters();
        Check(TEXT("blast craters expire and unregister after two seconds"),GroundCraters.IsEmpty()&&(!Crater.IsValid()||!Crater->IsRegistered()));
        GameTime=TimeOfDeath;
    }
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
    Check(TEXT("both Hunter variants render a single animated fireball"),
        HasOnlyEmitters(TankExplosionSystems[0], {TEXT("NE_Fireball01001")}) &&
        HasOnlyEmitters(TankExplosionSystems[1], {TEXT("NE_Fireball01001")}));
    auto SpriteMaterial = [](const UNiagaraSystem* System, FName Name) -> UMaterialInterface* {
        if (!System) return nullptr;
        const auto* Handle = System->GetEmitterHandles().FindByPredicate([Name](const FNiagaraEmitterHandle& Emitter) {
            return Emitter.GetName() == Name;
        });
        const auto* Emitter = Handle ? Handle->GetEmitterData() : nullptr;
        if (!Emitter || Emitter->GetRenderers().Num() != 1) return nullptr;
        const auto* Sprite = Cast<UNiagaraSpriteRendererProperties>(Emitter->GetRenderers()[0]);
        return Sprite ? Sprite->Material.Get() : nullptr;
    };
    auto* Round = SpriteMaterial(TankExplosionSystems[0], TEXT("NE_Fireball01001"));
    auto* Alternate = SpriteMaterial(TankExplosionSystems[1], TEXT("NE_Fireball01001"));
    auto UsesAtlas = [](const UMaterialInterface* Material, FName Parameter, FName Asset) {
        UTexture* Texture = nullptr;
        return Material->GetTextureParameterValue(FHashedMaterialParameterInfo(Parameter), Texture) &&
            Texture && Texture->GetFName() == Asset;
    };
    Check(TEXT("Hunter variants use independent fireball materials and atlases"),
        Round && Round->GetFName() == TEXT("M_CombatFireball") &&
        Alternate && Alternate->GetFName() == TEXT("M_HunterDeathAlternate") &&
        Round->GetMaterial() != Alternate->GetMaterial() &&
        UsesAtlas(Round, TEXT("Heat"), TEXT("T_Explosion_SubUV_8x8_015_E")) &&
        UsesAtlas(Round, TEXT("Density"), TEXT("T_Explosion_SubUV_8x8_015")) &&
        UsesAtlas(Alternate, TEXT("Heat"), TEXT("T_HunterAlternateHeat")) &&
        UsesAtlas(Alternate, TEXT("Density"), TEXT("T_HunterAlternateDensity")));
    const auto* TowerFireball=SpriteMaterial(TowerExplosion, TEXT("NE_Fireball01001"));
    Check(TEXT("tower destruction uses the complete archived 001 fireball and its heat atlas"),
        TowerFireball&&TowerFireball->GetFName()==TEXT("M_Explosion_Inst_029")&&
        UsesAtlas(TowerFireball, TEXT("01_MainTexPack"), TEXT("T_Explosion_SubUV_8x8_001"))&&
        UsesAtlas(TowerFireball, TEXT("02_EmissionTexPack"), TEXT("T_Explosion_SubUV_8x8_001_E")));
    Check(TEXT("tank kills rotate among four original Tech Front sound samples"), DeathSoundsRotate);
    Reset();
    TankExplosionRandom = SavedExplosionRandom;
    Check(TEXT("reset releases every active combat explosion"), ActiveCombatExplosions.IsEmpty());
    Gold = 100000;
    Build(4, TeslaTower);
    SpawnHorde(1);
    auto& ElectricTower = Pads[4];
    auto& ElectricTarget = Orcs[0];
    ElectricTarget.Kind = 1;
    ElectricTarget.Position = FVector2f(ElectricTower.Position.X + 850, ElectricTower.Position.Y + 450);
    ElectricTarget.Health = 100000.f;
    bool ElectricImpactsMatch = true;
    for (bool bVeteran : {false, true}) {
        ElectricTower.Experience = bVeteran ? VeteranKills : 0;
        ElectricTower.Cooldown = 0.f;
        const float ExpectedHealth = ElectricTarget.Health - TowerDamage(ElectricTower);
        FireVerificationTowers(.01f);
        UpdateWeaponFX(0);
        const auto* Beam=Effects.FindByPredicate([&](const FSiegeEffect& E){return E.Kind==13&&E.VeteranBeam==bVeteran;});
        ElectricImpactsMatch &= Beam&&ElectricTarget.Health == ExpectedHealth;
        bool FoundImpact = false;
        const FVector Eye=Camera->GetComponentLocation();
        const auto& Data=LaserImpactFX->PerInstanceSMCustomData;
        for(int32 Index=0;Beam&&Index<LaserImpactFX->GetInstanceCount();++Index) {
            FTransform Impact;
            const int32 Offset=Index*3;
            if(!Data.IsValidIndex(Offset+2)||!LaserImpactFX->GetInstanceTransform(Index,Impact,true))continue;
            const double DistanceToImpact=FVector::Dist(Impact.GetLocation(),Eye);
            const double Scale=Impact.GetScale3D().X*FVector::Dist(Beam->B,Eye)/FMath::Max(1.,DistanceToImpact);
            FoundImpact|=Data[Offset]==(bVeteran?16.f:14.f)&&Data[Offset+1]==1.f&&Data[Offset+2]==0.f&&
                FMath::PointDistToSegment(Impact.GetLocation(),Eye,Beam->B)<.01&&FMath::IsNearlyEqual(Scale,2.20,.001);
        }
        UpdateWeaponFX(.65f);
        ElectricImpactsMatch &= FoundImpact&&LaserImpactFX->GetInstanceCount()==1&&
            Data.IsValidIndex(2)&&Data[1]==1.f&&Data[2]>0.f;
    }
    Check(TEXT("normal and veteran Tesla shots show a full-size impact immediately and hold it with the beam"),
        ElectricImpactsMatch&&ActiveCombatExplosions.IsEmpty());
    UpdateWeaponFX(.43f);
    const auto& ElectricFade=LaserImpactFX->PerInstanceSMCustomData;
    const bool ElectricLingers=LaserImpactFX->GetInstanceCount()==1&&ElectricFade.IsValidIndex(2)&&
        ElectricFade[1]>0.f&&ElectricFade[1]<1.f&&NativeParticlesUsed.IsEmpty();
    UpdateWeaponFX(FSiegeEffect::LaserImpactLifetime);
    Check(TEXT("Tesla impact fades after the beam ends"),ElectricLingers&&LaserImpactFX->GetInstanceCount()==0);
    Reset();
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
    const bool NoEarlyExplosion = ActiveCombatExplosions.IsEmpty() && ActiveArtilleryDust.IsEmpty();
    UpdateWeaponFX(.5f);
    const UNiagaraComponent* ArtilleryImpact = nullptr;
    const UNiagaraComponent* GroundWave = nullptr;
    for (const auto& Entry : ActiveCombatExplosions) {
        if (Entry.Key->GetAsset() == ArtilleryExplosion) ArtilleryImpact = Entry.Key;
        if (Entry.Key->GetAsset() == ArtilleryGroundWave) GroundWave = Entry.Key;
    }
    const UHeterogeneousVolumeComponent* Dust = ActiveArtilleryDust.Num() == 1 ?
        ActiveArtilleryDust.CreateConstIterator().Key().Get() : nullptr;
    Check(TEXT("artillery spawns the animated DustExplosion01 volume at the shell impact"),
        Dust && Dust->IsRegistered() && Dust->GetOwner()->GetClass() == ArtilleryDustClass &&
        Dust->GetMaterial(0) && Dust->GetMaterial(0)->GetFName() == TEXT("MI_DustExplosion01") &&
        Dust->VolumeResolution == FIntVector(119, 91, 65) && Dust->EndFrame == 119.f &&
        Dust->GetComponentScale().Equals(FVector(4.3), .01) &&
        FMath::IsNearlyEqual(Dust->Frame, 6.f, 1.f) && FVector::Dist2D(Dust->GetComponentLocation(), Impact) < 40.f);
    Check(TEXT("the sun keeps forward lighting priority while artillery dust is lit"),
        WeatherSun && WeatherSun->IsVisible() && ArtilleryDustLight && ArtilleryDustLight->IsVisible() &&
        WeatherSun->ForwardShadingPriority > ArtilleryDustLight->ForwardShadingPriority);
    const auto* ArtilleryFireball = SpriteMaterial(ArtilleryExplosion, TEXT("NE_Fireball01001"));
    const auto* VeteranFireball = SpriteMaterial(VeteranArtilleryExplosion, TEXT("NE_Fireball01001"));
    Check(TEXT("both artillery impact colors have independent Niagara fireballs"), NoEarlyExplosion &&
        ArtilleryImpact && ArtilleryImpact->GetAsset() == ArtilleryExplosion &&
        ArtilleryImpact->GetComponentLocation().Equals(Impact) &&
        ArtilleryImpact->GetComponentScale().Equals(FVector(.5)) &&
        HasOnlyEmitters(ArtilleryExplosion, {TEXT("NE_Fireball01001")}) &&
        HasOnlyEmitters(VeteranArtilleryExplosion, {TEXT("NE_Fireball01001")}) &&
        ArtilleryFireball && ArtilleryFireball->GetFName() == TEXT("M_ArtilleryFireball") &&
        VeteranFireball && VeteranFireball->GetFName() == TEXT("M_ArtilleryVeteranFireball") &&
        VeteranFireball->GetMaterial() != ArtilleryFireball->GetMaterial() &&
        UsesAtlas(ArtilleryFireball, TEXT("Heat"), TEXT("T_HunterAlternateHeat")) &&
        UsesAtlas(ArtilleryFireball, TEXT("Density"), TEXT("T_HunterAlternateDensity")) &&
        UsesAtlas(VeteranFireball, TEXT("Heat"), TEXT("T_HunterAlternateHeat")) &&
        UsesAtlas(VeteranFireball, TEXT("Density"), TEXT("T_HunterAlternateDensity")));
    const bool CorrectDamage = Orcs[0].Health == 75.f && Orcs[1].Health == 75.f &&
        Orcs[2].Health == 100.f && Orcs[3].Health == 100.f;
    Check(TEXT("artillery fireball refraction and damage use their own radii"), ArtilleryImpact &&
        ArtilleryImpact->GetCustomPrimitiveData().Data.Num() >= 3 &&
        ArtilleryImpact->GetCustomPrimitiveData().Data[0] == ImpactXY.X &&
        ArtilleryImpact->GetCustomPrimitiveData().Data[1] == ImpactXY.Y &&
        ArtilleryImpact->GetCustomPrimitiveData().Data[2] == 105.f && CorrectDamage);
    const auto IsInsideSplash = [](const UPointLightComponent* Light, const FVector& Center) {
        return FVector::Dist2D(Light->GetComponentLocation(), Center) + Light->AttenuationRadius
            <= TowerSpec(1).Splash + .1;
    };
    const auto* WaveMesh = ArtilleryWaveMesh->GetProcMeshSection(0);
    Check(TEXT("T1 artillery spawns the archive ground wave at the shell impact"),
        GroundWave && ActiveCombatExplosions.Num() == 2 && HasOnlyEmitters(ArtilleryGroundWave, {TEXT("NE_Ref_Dish")}) &&
        GroundWave->GetComponentLocation().Equals(WorldAt(Impact.X, Impact.Y, 6.f)) &&
        (!WaveMesh || WaveMesh->ProcVertexBuffer.IsEmpty()));
    Reset();
    SpawnHorde(1);
    Orcs[0].Kind = 2;
    const FVector CopterAt = EnemyLocation(Orcs[0]);
    const FRandomStream SavedCopterRandom = CopterExplosionRandom;
    CopterExplosionRandom.Initialize(5); // The first roll selects the 60% variant.
    Damage(0, 100000, 3);
    const UNiagaraComponent* CopterBurst = ActiveCombatExplosions.Num() == 1 ?
        ActiveCombatExplosions.CreateConstIterator().Key().Get() : nullptr;
    const auto IsSparkFreeAirBurst = [](const UNiagaraSystem* System) {
        return System && System->GetNumEmitters() > 3 &&
            !System->GetEmitterHandles().ContainsByPredicate([](const FNiagaraEmitterHandle& Handle) {
                const auto* Emitter = Handle.GetEmitterData();
                const bool bVisible = Handle.GetIsEnabled() && Emitter && !Emitter->GetRenderers().IsEmpty();
                const FString Name = Handle.GetName().ToString();
                return bVisible && (Name == TEXT("RAY1") || (Name.Contains(TEXT("Spark")) && Name != TEXT("NE_SparkTrails_Smoke")));
            }) && System->GetEmitterHandles().ContainsByPredicate([](const FNiagaraEmitterHandle& Handle) {
                return Handle.GetIsEnabled() && Handle.GetName() == TEXT("NE_Smoke002");
            });
    };
    Check(TEXT("both copter death variants and the missile impact keep the air burst without sparks"), CopterBurst &&
        CopterBurst->GetAsset() == CopterFireball && CopterBurst->GetComponentLocation().Equals(CopterAt) &&
        CopterFireball != CopterFireballAlternate && IsSparkFreeAirBurst(CopterFireball) &&
        IsSparkFreeAirBurst(CopterFireballAlternate) && IsSparkFreeAirBurst(CopterMissileFireball));
    SpawnCombatExplosion(TankExplosionSystems[0], Impact + FVector(0, 240, 0));
    SpawnCombatExplosion(TankExplosionSystems[1], Impact - FVector(0, 240, 0));
    SpawnTowerExplosion(Pads[0]);
    SpawnArtilleryExplosion(Impact, false, .18f);
    const FVector VeteranImpact = Impact + FVector(420, 0, 0);
    Effects.Add({VeteranImpact + FVector(0,0,100), VeteranImpact, .1f, .1f, 1});
    Effects.Last().VeteranArtillery = true;
    UpdateWeaponFX(.18f);
    UsedExplosionSystems.Reset();
    for (const auto& Entry : ActiveCombatExplosions) UsedExplosionSystems.Add(Entry.Key->GetAsset());
    Check(TEXT("both Hunter variants, the tower explosion, the copter and both artillery impacts run together"),
        ActiveCombatExplosions.Num() == 7 && UsedExplosionSystems.Num() == 7 && ActiveArtilleryDust.Num() == 2 &&
        UsedExplosionSystems.Contains(TankExplosionSystems[0]) && UsedExplosionSystems.Contains(TankExplosionSystems[1]) &&
        UsedExplosionSystems.Contains(TowerExplosion) &&
        UsedExplosionSystems.Contains(ArtilleryExplosion) && UsedExplosionSystems.Contains(VeteranArtilleryExplosion) &&
        UsedExplosionSystems.Contains(ArtilleryGroundWave) && UsedExplosionSystems.Contains(CopterFireball));
    const auto* BlueMesh = ArtilleryWaveMesh->GetProcMeshSection(0);
    auto* HellcoreMaterial = Cast<UMaterialInstanceDynamic>(ArtilleryWaveMesh->GetMaterial(0));
    const auto* Ring = HellcoreMaterial ? Cast<UTexture2D>(HellcoreMaterial->K2_GetTextureParameterValue(TEXT("Ring"))) : nullptr;
    const bool SourceRing = Ring && Ring->GetSizeX()==1254 && Ring->GetSizeY()==1254 &&
        HellcoreMaterial->GetBlendMode()==BLEND_AlphaComposite && BlueMesh && !BlueMesh->ProcVertexBuffer.IsEmpty();
    bool FlatInsideSplash = SourceRing;
    if (BlueMesh) for (const auto& Vertex : BlueMesh->ProcVertexBuffer) {
        const FVector& Point = Vertex.Position;
        FlatInsideSplash &= FVector::Dist2D(Point,VeteranImpact)<=TowerSpec(1).Splash+.1
            && Point.Z-Height(Point.X,Point.Y)<=10.f;
    }
    Check(TEXT("Hellcore renders the original blue ring flat over the terrain within the splash radius"),FlatInsideSplash);
    Check(TEXT("a veteran shell adds a blue lit pressure wave while the Niagara ground wave is active"),
        UsedExplosionSystems.Contains(ArtilleryGroundWave) &&
        Effects.ContainsByPredicate([](const FSiegeEffect& E) {
            return E.Kind == FSiegeEffect::ArtilleryWave && E.VeteranArtillery;
        }) && CombatLights.ContainsByPredicate([](const UPointLightComponent* Light) {
            return Light->IsVisible() && Light->Intensity > 0.f && Light->GetLightColor().B > Light->GetLightColor().R;
        }) && !CombatLights.ContainsByPredicate([&](const UPointLightComponent* Light) {
            const FVector& Center = Light->GetLightColor().B > Light->GetLightColor().R ? VeteranImpact : Impact;
            return Light->IsVisible() && !IsInsideSplash(Light, Center);
        }));
    if (ActiveArtilleryDust.Num() == 2) {
        const UHeterogeneousVolumeComponent* LiveDust = ActiveArtilleryDust.CreateConstIterator().Key().Get();
        const float StartingFrame = LiveDust->Frame;
        SetPaused(true);
        UpdateArtilleryDust(.25f);
        const bool Held = LiveDust->Frame == StartingFrame;
        SetPaused(false);
        UpdateArtilleryDust(.25f);
        const bool Advanced = LiveDust->Frame > StartingFrame;
        UpdateArtilleryDust(2.f);
        Check(TEXT("artillery impact dust pauses and releases its volume at the end of the animation"),
            Held && Advanced && ActiveArtilleryDust.IsEmpty());
    }
    Reset();
    bool SourceMaps=true;
    for(auto M:CombatModelMaterials)for(const TCHAR* Channel:{TEXT("Color"),TEXT("Surface"),TEXT("NormalMap")}) {
        auto* T=Cast<UTexture2D>(M->K2_GetTextureParameterValue(Channel));SourceMaps&=T&&T->GetSizeX()<=2048&&T->GetSizeY()<=2048;
    }
    Check(TEXT("original model colour emission and normal maps are present within 2048px"),SourceMaps);
    const auto* DamageMap=Cast<UMaterialInstanceDynamic>(TankBodies->GetMaterial(0))->K2_GetTextureParameterValue(TEXT("DamageMap"));
    const auto* DamageTile=Cast<UTexture2D>(DamageMap);
    Check(TEXT("Hunter, copter and both infantry materials use the same seamless 1024px damage tile"),
        DamageTile&&DamageTile->GetSizeX()==1024&&DamageTile->GetSizeY()==1024&&
        DamageTile->AddressX==TA_Wrap&&DamageTile->AddressY==TA_Wrap&&
        Cast<UMaterialInstanceDynamic>(Copters->GetMaterial(0))->K2_GetTextureParameterValue(TEXT("DamageMap"))==DamageMap&&
        Cast<UMaterialInstanceDynamic>(Crowd->GetMaterial(0))->K2_GetTextureParameterValue(TEXT("DamageMap"))==DamageMap&&
        Cast<UMaterialInstanceDynamic>(Corpses->GetMaterial(0))->K2_GetTextureParameterValue(TEXT("DamageMap"))==DamageMap);
    const FLinearColor MissileTeam=CombatModelMaterials.Last()->K2_GetVectorParameterValue(TEXT("Team"));
    Check(TEXT("EDF missile markings use the blue team palette"),MissileTeam.B>MissileTeam.G&&MissileTeam.G>MissileTeam.R);
    const auto HasLODBudget=[](std::initializer_list<TPair<const UInstancedStaticMeshComponent*,int32>> Parts) {
        int32 Triangles[3]={};
        for (const auto& Part : Parts) {
            const auto& LODs=Part.Key->GetStaticMesh()->GetRenderData()->LODResources;
            if (LODs.Num()!=3) return false;
            for (int32 LOD=0; LOD<3; ++LOD)
                Triangles[LOD]+=Part.Value*LODs[LOD].GetNumTriangles();
        }
        return Triangles[1]<=Triangles[0]*.35f && Triangles[2]<=Triangles[0]*.12f;
    };
    Check(TEXT("each real 3D model including animated parts meets its medium and distant geometry budgets"),
        HasLODBudget({{TankBodies,1},{HunterRoadWheels,6},{HunterSprockets,2}}) &&
        HasLODBudget({{Copters,1},{CopterUpperRotors,2},{CopterLowerRotors,2}}) &&
        HasLODBudget({{HunterWrecks,1}}) && HasLODBudget({{Missiles,1}}));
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

    Reset();Gold=100000;Build(0,FortressTower);SpawnHorde(2);
    const FVector Fortress=Pads[0].Position;
    for(int32 I=0;I<2;++I) {
        Orcs[I].Kind=1;
        Orcs[I].Health=1000.f;
        Orcs[I].Position={float(Fortress.X)+650.f-I*100.f,float(Fortress.Y)+280.f};
    }
    auto FindFortressBeam=[&]() {
        return Effects.FindByPredicate([](const FSiegeEffect& E){return E.IsSustainedLaser()&&E.Kind==3;});
    };
    UpdateTowers(.05f);
    const double FirstLaserYaw=Pads[0].Head->GetComponentRotation().Yaw;
    const double LaserTargetYaw=(EnemyLocation(Orcs[0])-Fortress).Rotation().Yaw;
    const bool LaserTurnedBeforeFiring=FirstLaserYaw>1.&&LaserTargetYaw-FirstLaserYaw>1.&&Effects.IsEmpty();
    // The higher terraces can require more barrel travel to reach the same target.
    for(int32 Step=0;Step<24&&!FindFortressBeam();++Step)UpdateTowers(1.f/60.f);
    UpdateWeaponFX(.025f);
    const auto* FortressBeam=FindFortressBeam();
    const FVector FirstContact=FortressBeam?FortressBeam->B:FVector::ZeroVector;
    const FStaticMeshLODResources& ContactMesh=TankBodies->GetStaticMesh()->GetRenderData()->LODResources[0];
    const auto ContactIndices=ContactMesh.IndexBuffer.GetArrayView();
    const auto& ContactVertices=ContactMesh.VertexBuffers.PositionVertexBuffer;
    const FTransform ContactHull=TankTransform(Orcs[0]);
    auto HitsArmor=[&](const FVector& Origin,const FVector& Contact) {
        const FVector Start=ContactHull.InverseTransformPosition(Origin);
        const FVector Point=ContactHull.InverseTransformPosition(Contact);
        const FVector Ray=(Point-Start).GetSafeNormal();
        const FVector End=Point+Ray;
        for(int32 I=0;I+2<ContactIndices.Num();I+=3) {
            FVector Hit,Normal;
            if(FMath::SegmentTriangleIntersection(Start,End,
                FVector(ContactVertices.VertexPosition(ContactIndices[I])),
                FVector(ContactVertices.VertexPosition(ContactIndices[I+1])),
                FVector(ContactVertices.VertexPosition(ContactIndices[I+2])),Hit,Normal)&&
                FVector::DistSquared(Hit,Point)<.0025)return true;
        }
        return false;
    };
    const FVector HighOrigin=FirstContact+FVector(-480,-580,680);
    const FVector LowOrigin=FirstContact+FVector(510,600,25);
    Check(TEXT("elevated and low laser rays reach Hunter armor at their impact point"),
        HitsArmor(HighOrigin,LaserContact(Orcs[0],HighOrigin))&&HitsArmor(LowOrigin,LaserContact(Orcs[0],LowOrigin)));
    const FVector ImpactEye=Camera->GetComponentLocation();
    const auto& ImpactData=LaserImpactFX->PerInstanceSMCustomData;
    FTransform FirstPose;
    const float FirstFrame=ImpactData.IsValidIndex(2)?ImpactData[2]:-1.f;
    Check(TEXT("Fortress ball lightning is already bright at its first Hunter contact"),
        FortressBeam&&
        HitsArmor(FortressBeam->A,FirstContact)&&
        LaserImpactFX->GetInstanceCount()==1&&LaserImpactFX->GetInstanceTransform(0,FirstPose,true)&&
        FMath::PointDistToSegment(FirstPose.GetLocation(),ImpactEye,FirstContact)<.01&&
        FVector::Dist(FirstPose.GetLocation(),FirstContact)<80.&&FirstFrame>0.f&&ImpactData[0]==14.f&&
        FirstPose.GetScale3D().X>=.935&&FirstPose.GetScale3D().X<=1.10&&ImpactData[1]==1.f&&
        Orcs[0].Health==1000.f&&Orcs[1].Health==1000.f);
    UpdateWeaponFX(.06f);
    FTransform SecondPose;
    Check(TEXT("laser impact advances through the atlas with a fixed orientation"),
        ImpactData.IsValidIndex(2)&&ImpactData[2]>FirstFrame&&LaserImpactFX->GetInstanceTransform(0,SecondPose,true)&&
        SecondPose.GetRotation().Equals(FirstPose.GetRotation(),.001));
    const double YawBeforeTracking=Pads[0].Head->GetComponentRotation().Yaw;
    Orcs[0].Position.Y+=125.f;
    constexpr float TrackingFrame=.01f;
    UpdateWeaponFX(TrackingFrame);
    const double TrackedYaw=Pads[0].Head->GetComponentRotation().Yaw;
    const bool LaserTracksImmediately=FMath::Abs(FMath::FindDeltaAngleDegrees(YawBeforeTracking,TrackedYaw))>
        TowerTurnRate*TrackingFrame&&FMath::IsNearlyEqual(TrackedYaw,(EnemyLocation(Orcs[0])-Fortress).Rotation().Yaw,.01);
    bool Held=true;
    float MinImpactFrame=FSiegeEffect::LaserImpactFrameCount,MaxImpactFrame=0.f;
    for(int32 I=0;I<4;++I) {
        UpdateWeaponFX(.095f);
        const auto* Beam=FindFortressBeam();
        FTransform Pose;
        Held&=Beam&&LaserImpactFX->GetInstanceCount()==1&&ImpactData.IsValidIndex(2)&&
            ImpactData[2]>=0.f&&ImpactData[2]<FSiegeEffect::LaserImpactFrameCount&&ImpactData[1]==1.f&&
            LaserImpactFX->GetInstanceTransform(0,Pose,true)&&
            FMath::PointDistToSegment(Pose.GetLocation(),ImpactEye,Beam->B)<.01&&
            FVector::Dist(Pose.GetLocation(),Beam->B)<80.&&FVector::Dist(Beam->B,FirstContact)>60.f;
        if(ImpactData.IsValidIndex(2)) {
            MinImpactFrame=FMath::Min(MinImpactFrame,ImpactData[2]);
            MaxImpactFrame=FMath::Max(MaxImpactFrame,ImpactData[2]);
        }
    }
    Check(TEXT("Fortress turns gradually before firing and tracks immediately during the beam"),
        LaserTurnedBeforeFiring&&LaserTracksImmediately);
    Check(TEXT("Fortress animates the charged impact on the moving Hunter before its first damage pulse"),
        Held&&MaxImpactFrame-MinImpactFrame>15.f&&Orcs[0].Health==1000.f&&Orcs[1].Health==1000.f);
    Orcs[0].Health=1.f;
    UpdateWeaponFX(.06f);
    const bool Releases=!FindFortressBeam()&&LaserImpactFX->GetInstanceCount()==1&&!Orcs[0].Alive&&Orcs[1].Health==1000.f;
    const float ReleaseFrame=ImpactData.IsValidIndex(2)?ImpactData[2]:-1.f;
    UpdateWeaponFX(.07f);
    const float FrameCount=FSiegeEffect::LaserImpactFrameCount;
    const bool Fades=ReleaseFrame>=0.f&&ImpactData.IsValidIndex(2)&&ImpactData[1]>0.f&&ImpactData[1]<1.f&&
        FMath::IsNearlyEqual(FMath::Fmod(ImpactData[2]-ReleaseFrame+FrameCount,FrameCount),
            .07f*FrameCount/FSiegeEffect::LaserImpactCycle,.01f);
    UpdateWeaponFX(FSiegeEffect::LaserImpactLifetime);
    Check(TEXT("Fortress impact fades once after the beam destroys the target"),Releases&&Fades&&LaserImpactFX->GetInstanceCount()==0);

    Reset();Gold=100000;Build(0,3);SpawnHorde(1);
    {
        const auto& Pad=Pads[0];
        auto& Enemy=Orcs[0];
        Enemy.Kind=2;
        Enemy.Position=FVector2f(Pad.Position.X+180.,Pad.Position.Y);
        const int32 Muzzle=Pad.NextMuzzle;
        const FRotator Desired=TowerBarrelRotation(Pad,Muzzle,EnemyLocation(Enemy));
        constexpr float Frame=.02f;
        UpdateTowers(Frame);
        const double FirstPitch=Pad.Barrel->GetComponentRotation().Pitch;
        const bool Waiting=Effects.IsEmpty()&&FirstPitch>0.&&FirstPitch<=3.21&&Desired.Pitch>FirstPitch+.05;
        for(int32 Step=0;Step<60&&Effects.IsEmpty();++Step)UpdateTowers(Frame);
        Check(TEXT("air defense raises its barrel at a limited rate and fires after aligning"),
            Waiting&&!Effects.IsEmpty()&&Effects[0].Kind==5&&Pad.BarrelAim.Equals(Desired,.05)&&
            Effects[0].A.Equals(TowerMuzzle(Pad,Muzzle),.01));

        const double FiredPitch=Pad.BarrelAim.Pitch;
        const int32 ShotEffects=Effects.Num();
        Enemy.Position.X+=700.f;
        UpdateTowers(Frame);
        const double PitchDuringReload=Pad.BarrelAim.Pitch;
        Enemy.Alive=false;
        UpdateTowers(Frame);
        Check(TEXT("air defense adjusts elevation during reload and lowers gradually after losing its target"),
            Effects.Num()==ShotEffects&&FiredPitch-PitchDuringReload>0.&&FiredPitch-PitchDuringReload<=3.21&&
            PitchDuringReload-Pad.BarrelAim.Pitch>0.&&PitchDuringReload-Pad.BarrelAim.Pitch<=3.21);
    }

    Reset();Gold=100000;Build(0,3);SpawnHorde(2);
    for(int32 I=0;I<2;++I){Orcs[I].Kind=2;Orcs[I].Health=10000;Orcs[I].Position=FVector2f(Pads[0].Position.X+400+I*18,Pads[0].Position.Y);}
    FireVerificationTowers(.11f);const int32 Victim=1;Damage(Victim,20000,3);UpdateCrowd();
    UpdateWeaponFX(5);
    Check(TEXT("missile never damages another copter after its target dies and indices compact"),Orcs.Num()==1&&Orcs[0].Health==10000);
    Reset();Gold=100000;Build(0,3);SpawnHorde(1);
    Orcs[0].Kind=2;Orcs[0].Health=10000;
    Orcs[0].Position=FVector2f(Pads[0].Position.X+850,Pads[0].Position.Y+420);
    FireVerificationTowers(.11f);
    const bool bNoPrematureBurst = ActiveCombatExplosions.IsEmpty();
    const auto* Shot=Effects.FindByPredicate([](const FSiegeEffect& E){return E.Kind==5;});
    const float Flight=Shot?Shot->MaxLife:0;
    const FVector MissileOrigin=Shot?Shot->A:FVector::ZeroVector;
    UpdateWeaponFX(Flight*.54f);
    FTransform Rocket,Flame;
    const auto* Wake=MissileWakeMesh->GetProcMeshSection(0);
    constexpr int32 RingSides=FSiegeMissileWakePoint::RingSides;
    const bool Joined=Wake&&Wake->ProcVertexBuffer.Num()>=2*RingSides
        &&Wake->ProcVertexBuffer.Num()%RingSides==0
        &&Wake->ProcIndexBuffer.Num()==(Wake->ProcVertexBuffer.Num()/RingSides-1)*RingSides*6;
    auto RingCenter=[](const FProcMeshSection& Section,int32 Index=0) {
        const int32 Ring=Index*RingSides;
        return (Section.ProcVertexBuffer[Ring].Position+Section.ProcVertexBuffer[Ring+RingSides/2].Position)*.5;
    };
    const FVector FirstPoint=Joined?RingCenter(*Wake):FVector::ZeroVector;
    Check(TEXT("the joined missile wake has a round cross section"),
        Joined&&FVector::CrossProduct(Wake->ProcVertexBuffer[0].Position-FirstPoint,
                                     Wake->ProcVertexBuffer[RingSides/4].Position-FirstPoint).SizeSquared()>1);
    const int32 LastRing=Joined?Wake->ProcVertexBuffer.Num()/RingSides-1:0;
    Check(TEXT("missile smoke follows the climbing arc above the launch-to-nozzle chord"),
        LastRing>=2&&RingCenter(*Wake,LastRing/2).Z>FMath::Lerp(FirstPoint.Z,RingCenter(*Wake,LastRing).Z,
            double(LastRing/2)/LastRing)+35.);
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
    const UNiagaraComponent* MissileBurst = ActiveCombatExplosions.Num() == 1 ?
        ActiveCombatExplosions.CreateConstIterator().Key().Get() : nullptr;
    const FVector ImpactTarget = EnemyLocation(Orcs[0]);
    const FVector MissileContact = ImpactTarget + (MissileOrigin - ImpactTarget).GetSafeNormal() * (44.f*VehicleScaleMultiplier);
    Check(TEXT("a missile hit on a surviving copter spawns one small short fireball"), bNoPrematureBurst &&
        Orcs[0].Alive && Orcs[0].Health < 10000.f && MissileBurst && MissileBurst->GetAsset() == CopterMissileFireball &&
        MissileBurst->GetComponentLocation().Equals(MissileContact) &&
        MissileBurst->GetComponentScale().Equals(FVector(.075)) && Effects.IsEmpty());
    ClearCombatExplosions();
    Orcs[0].Health = 1.f;
    CopterExplosionRandom.Initialize(0); // The first roll selects the 40% variant.
    UpdateTowers(TowerReload(3,1));
    UpdateWeaponFX(5.f);
    const UNiagaraComponent* LethalBurst = ActiveCombatExplosions.Num() == 1 ?
        ActiveCombatExplosions.CreateConstIterator().Key().Get() : nullptr;
    Check(TEXT("a lethal missile spawns one copter death fireball"), !Orcs[0].Alive && LethalBurst &&
        LethalBurst->GetAsset() == CopterFireballAlternate && LethalBurst->GetComponentScale().Equals(FVector(.17)) && Effects.IsEmpty());
    CopterExplosionRandom = SavedCopterRandom;
    FString SaveDir;
    if(FParse::Value(FCommandLine::Get(),TEXT("SiegeSaveDir="),SaveDir)&&!IFileManager::Get().FileExists(*SaveSlotPath(3))) {
        Reset();Gold=100000;Wave=2;LegacyWaveSpawns=true;SpawnHorde(48);Build(0,SiegeLaserTower);Upgrade(0);Upgrade(0);Upgrade(0);
        Effects.Add({EnemyLocation(Orcs[0]),EnemyLocation(Orcs[8]),.3f,.6f,5,75,Orcs[8].Id,0});
        const bool Saved=SaveSlot(3);Reset();const bool Loaded=LoadSlot(3);
        int32 LoadedTanks=0,LoadedAir=0;for(const auto& O:Orcs){LoadedTanks+=O.Kind==1;LoadedAir+=O.Kind==2;}
        Check(TEXT("save load preserves enemy classes stable projectile targets and fourth tower level"),Saved&&Loaded&&LoadedTanks==2&&LoadedAir==4&&Pads[0].Kind==SiegeLaserTower&&Pads[0].Level==4&&Effects.Num()==1&&Effects[0].TargetId==Orcs[8].Id);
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
        Reset();Wave=12;PreviousWaveBalance=true;
        WaveRemaining=TutorialWaveSize(Wave,false,true);
        SpawnClock=WaveRank(WaveFormation()).Interval();
        SpawnWaveUnits(.025f);
        const bool PreviousBalanceLoaded=SaveSlot(3)&&LoadSlot(3)&&Wave==12&&PreviousWaveBalance&&
            WaveFormation()==EWaveFormation::GroundConvoy&&WaveRemaining==107&&Orcs.Num()==10;
        SpawnWaveUnits(WaveRank(WaveFormation()).Interval());
        Check(TEXT("a saved mixed wave 12 resumes the old formation and keeps spawning infantry"),
            PreviousBalanceLoaded&&WaveRemaining==97&&Orcs.Num()==20&&Orcs.Last().Kind==0);
        IFileManager::Get().Delete(*SaveSlotPath(3));
        Reset();Wave=28;StartWave();SpawnWaveUnits(.025f);Simulate(.025f);
        bool ConvoyLoaded=SaveSlot(3);
        const TArray<FSiegeOrc> SavedConvoy=Orcs;
        const int32 SavedRemaining=WaveRemaining;
        ConvoyLoaded&=LoadSlot(3)&&WaveFormation()==EWaveFormation::CombinedConvoy&&Wave==29&&
            WaveRemaining==SavedRemaining&&Orcs.Num()==SavedConvoy.Num();
        for(int32 I=0;ConvoyLoaded&&I<Orcs.Num();++I)
            ConvoyLoaded&=Orcs[I].Kind==SavedConvoy[I].Kind&&Orcs[I].Position.Equals(SavedConvoy[I].Position);
        SpawnWaveUnits(WaveRank(WaveFormation()).Interval());
        ConvoyLoaded&=Orcs.Num()==2*SavedConvoy.Num()&&WaveRemaining==SavedRemaining-SavedConvoy.Num()&&
            !Orcs.IsEmpty()&&Orcs.Last().Kind==2;
        Check(TEXT("saving and loading the final convoy preserves its current formation and spawns the next mixed group"),ConvoyLoaded);
        IFileManager::Get().Delete(*SaveSlotPath(3));
        Reset();
        SpawnKronex(TerrainCenterX);
        for(int32 Step=0;Step<90;++Step) Simulate(1.f/30.f);
        UpdateCrowd();
        const auto Walker=Orcs[0];
        const auto SavedFeet=ReadKronexFeet();
        bool WalkerLoaded=SaveSlot(3)&&LoadSlot(3)&&Orcs.Num()==1&&Orcs[0].Kind==FSiegeOrc::KronexKind&&
            Orcs[0].Id==Walker.Id&&Orcs[0].TravelDistance==Walker.TravelDistance&&Orcs[0].BossMaxHealth==Walker.BossMaxHealth;
        const auto LoadedFeet=ReadKronexFeet();
        WalkerLoaded&=SavedFeet.Num()==6&&LoadedFeet.Num()==6;
        for(int32 I=0;WalkerLoaded&&I<SavedFeet.Num();++I) WalkerLoaded&=SavedFeet[I].Equals(LoadedFeet[I]);
        Check(TEXT("saving and loading Kronex preserves all six articulated foot transforms"),WalkerLoaded);
        IFileManager::Get().Delete(*SaveSlotPath(3));
        Reset();Gold=100000;Build(0,0);SpawnKronex(AttackX);UpdateCrowd();
        for(int32 Step=0;Step<160&&Orcs[0].KronexScanElapsed==0.f;++Step)Simulate(.025f);
        Simulate(.5f);
        const auto SavedScan=Orcs[0];
        const bool ScanLoaded=SaveSlot(3)&&LoadSlot(3)&&Orcs.Num()==1;
        Check(TEXT("Kronex keeps its remaining scan and stops without firing after reloading"),
            ScanLoaded&&SavedScan.KronexScanElapsed>.5f&&Orcs[0].KronexScanElapsed==SavedScan.KronexScanElapsed&&
            Orcs[0].KronexHoldingPosition&&Orcs[0].KronexTargetTowerId==0&&KronexBeamAudio.IsEmpty()&&Pads[0].Health==1000.f);
        IFileManager::Get().Delete(*SaveSlotPath(3));
        for(int32 Step=0;Step<120&&!Orcs[0].KronexFiring&&
            (KronexTargetPad(Orcs[0])==INDEX_NONE||Orcs[0].KronexScanElapsed<.20f);++Step) {
            Simulate(.025f);
            UpdateCrowd();
        }
        const auto SavedTargetScan=Orcs[0];
        const bool TargetScanLoaded=SaveSlot(3)&&LoadSlot(3)&&Orcs.Num()==1;
        Check(TEXT("Kronex resumes scanning the same tower after reloading"),TargetScanLoaded&&
            SavedTargetScan.KronexScanElapsed>=.20f&&Orcs[0].KronexScanElapsed==SavedTargetScan.KronexScanElapsed&&
            KronexTargetPad(Orcs[0])==0&&Orcs[0].KronexHoldingPosition&&!Orcs[0].KronexFiring&&Pads[0].Health==1000.f);
        IFileManager::Get().Delete(*SaveSlotPath(3));
        const bool BurnTargetReady=AdvanceToKronexBeam();
        Simulate(2.f);
        Damage(0,Orcs[0].BossMaxHealth*.63f/.8f,1);
        UpdateCrowd();
        Orcs[0].KronexTowersBurned=2;
        const int32 LockedTower=Orcs[0].KronexTargetTowerId;
        const float TowerHealth=Pads[0].Health;
        const auto FlyingParts=KronexDebris;
        const bool BossSaved=SaveSlot(3);
        const bool BossLoaded=BossSaved&&LoadSlot(3)&&Orcs.Num()==1;
        Check(TEXT("Kronex reload keeps damage stages, target lock and its remaining tower budget"),BossLoaded&&BurnTargetReady&&
            Orcs[0].KronexFiring&&Orcs[0].KronexTargetTowerId==LockedTower&&LockedTower==Pads[0].TowerId&&Pads[0].Health==TowerHealth&&
            Orcs[0].KronexTowersBurned==2&&TankDamageFire->GetInstanceCount()==4);
        bool DebrisLoaded=BossLoaded&&FlyingParts.Num()==5&&KronexDebris.Num()==FlyingParts.Num();
        for(int32 Index=0;DebrisLoaded&&Index<FlyingParts.Num();++Index) {
            const auto& Before=FlyingParts[Index];
            const auto& After=KronexDebris[Index];
            DebrisLoaded=!Before.Settled&&!After.Settled&&After.Piece==Before.Piece&&After.BossId==Before.BossId&&
                After.Pose.Equals(Before.Pose)&&After.Velocity.Equals(Before.Velocity)&&After.SpinAxis.Equals(Before.SpinAxis);
        }
        Check(TEXT("saving and loading preserves detached parts in flight"),DebrisLoaded);
        for(int32 Hit=0;Hit<ExpectedTeslaHits-1;++Hit)Damage(0,1.f,TeslaTower);
        const bool ChargeLoaded=SaveSlot(3)&&LoadSlot(3)&&Orcs.Num()==1&&Orcs[0].TeslaCharge==ExpectedTeslaHits-1;
        Damage(0,1.f,TeslaTower);
        GameTime+=2.f;
        const bool StunLoaded=SaveSlot(3)&&LoadSlot(3)&&Orcs.Num()==1&&
            FMath::IsNearlyEqual(Orcs[0].StunTimeLeft(GameTime),3.f,.001f)&&
            FMath::IsNearlyEqual(Orcs[0].NextStunTime-GameTime,8.f,.001f);
        Check(TEXT("save and load preserve partial stun charge, time stunned and time until recharging"),ChargeLoaded&&StunLoaded);
        IFileManager::Get().Delete(*SaveSlotPath(3));
    }
    Reset();VerifyVeterancy(Check);
}

void ASiegeGameMode::ReviewDesertCombat() {
    static int32 Frame=0;
    static bool Passed=true;
    static FString Dir;
    static TArray<FVector2f> Starts;
    static int32 MarkCount=0;
    auto Check=[](const TCHAR* Name,bool Result) {
        Passed&=Result;
        UE_LOG(LogTemp,Display,TEXT("DESERT COMBAT CHECK %s: %s"),Name,Result?TEXT("PASS"):TEXT("FAIL"));
    };
    if(Frame==0) {
        if(!FParse::Value(FCommandLine::Get(),TEXT("SiegeVerificationDir="),Dir)||
            !FPaths::ConvertRelativePathToFull(Dir).StartsWith(TEXT("F:/"),ESearchCase::IgnoreCase)) {
            FPlatformMisc::RequestExitWithStatus(false,1);
            return;
        }
        IFileManager::Get().MakeDirectory(*Dir,true);
        Reset();
        DesignPhoto=true;
        Wave=12;
        WaveRemaining=TutorialWaveSize(Wave);
        const auto Formation=WaveFormation();
        const int32 Count=WaveRank(Formation).Size;
        SpawnWaveRank(Formation,Count,2430.f);
        WaveRemaining-=Count;
        SpawnWaveRank(Formation,Count,2670.f);
        WaveRemaining-=Count;
        for(const auto& Unit:Orcs)Starts.Add(Unit.Position);
        UpdateCrowd();
    }
    if(Frame>=15&&Frame<63) {
        constexpr float Step=1.f/30.f;
        GameTime+=Step;
        Simulate(Step);
        UpdateCrowd();
        DrawVehicleTrails();
    }
    if(Frame==59)
        FScreenshotRequest::RequestScreenshot(Dir/TEXT("DesertTanksMoving.png"),false,false);
    if(Frame==63) {
        int32 Tanks[2]{},TrackSegments[2]{};
        bool Advanced=true;
        for(int32 I=0;I<Orcs.Num();++I) {
            const auto& Unit=Orcs[I];
            const int32 Route=GroundRouteAt(Starts[I].X,Starts[I].Y);
            ++Tanks[Route];
            Advanced&=IsTank(Unit.Kind)&&Unit.Position.X>Starts[I].X+120.f&&
                GroundRouteAt(Unit.Position.X,Unit.Position.Y)==Route&&Walkable(Unit.Position.X,Unit.Position.Y);
        }
        for(const auto& Track:TankTracks) {
            const FVector& Corner=Track.Corners[0];
            ++TrackSegments[GroundRouteAt(Corner.X,Corner.Y)];
        }
        Check(TEXT("Hunter columns follow both roads and leave tracks in both basins"),
            Advanced&&Tanks[0]>0&&Tanks[1]>0&&TrackSegments[0]>0&&TrackSegments[1]>0);
        MarkCount=TankTracks.Num();
        SetPaused(true);
        RefreshCombatMeshes();
    }
    if(Frame==66) {
        Check(TEXT("pause keeps both Hunter columns and their tracks in place"),
            Paused&&TankBodies->GetInstanceCount()==Orcs.Num()&&TankTracks.Num()==MarkCount);
        FScreenshotRequest::RequestScreenshot(Dir/TEXT("DesertTanksPaused.png"),false,false);
    }
    if(++Frame==70)FPlatformMisc::RequestExitWithStatus(false,Passed?0:1);
}

void ASiegeGameMode::ReviewCombat() {
    if(IsRockyDesert()) {
        ReviewDesertCombat();
        return;
    }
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
    constexpr int32 KronexWarmup=40,KronexPreviewEnd=166;
    static int32 KronexPreviewFrame=-KronexWarmup;
    static double KronexPreviewStart=0.;
    if(KronexPreviewFrame<KronexPreviewEnd) {
        const auto SetView=[&](const FVector& Offset) {
            const FVector Focus=EnemyLocation(Orcs[0]);
            Camera->SetWorldLocationAndRotation(Focus+Offset,(-Offset).Rotation());
        };
        if(KronexPreviewFrame==-KronexWarmup) {
            Reset();
            DesignPhoto=true;
            SpawnKronex(TerrainCenterX-240.f);
            SetView({825.,-725.,475.});
            UpdateCrowd();
            UpdateWeaponFX(0.f);
            KronexPreviewStart=Now;
        }
        if(KronexPreviewFrame==-1&&Now-KronexPreviewStart<1.15) return;
        if(KronexPreviewFrame>=0&&KronexPreviewFrame<36) {
            GameTime+=1.f/30.f;
            Simulate(1.f/30.f);
            UpdateCrowd();
            UpdateWeaponFX(1.f/30.f);
            if(KronexPreviewFrame%8==0)
                FScreenshotRequest::RequestScreenshot(Dir/FString::Printf(TEXT("KronexWalk_%02d.png"),KronexPreviewFrame),false,false);
        }
        if(KronexPreviewFrame==36) {
            SetPaused(true);
            RefreshCombatMeshes();
        }
        if(KronexPreviewFrame==38)
            FScreenshotRequest::RequestScreenshot(Dir/TEXT("KronexPaused.png"),false,false);
        if(KronexPreviewFrame==39) {
            SetRainyWeather(true);
            UpdateWeather(SurfaceSoakSeconds);
            SetView({-830.,725.,490.});
        }
        if(KronexPreviewFrame==43)
            FScreenshotRequest::RequestScreenshot(Dir/TEXT("KronexWet.png"),false,false);
        if(KronexPreviewFrame==44) {
            SetPaused(false);
            SetRainyWeather(false);
            UpdateWeather(SurfaceSoakSeconds);
            for(int32 Step=0;Step<160&&Orcs[0].KronexScanElapsed<.30f;++Step) {
                GameTime+=.025f;
                Simulate(.025f);
            }
            SetView({1050.,-950.,650.});
            UpdateCrowd();
        }
        if(KronexPreviewFrame>=44&&KronexPreviewFrame<=47)
            UpdateWeaponFX(0.f);
        if(KronexPreviewFrame==47) {
            Check(TEXT("the Kronex radar capture submits all three rays before acquiring a target"),
                Orcs[0].KronexScanElapsed>0.f&&LaserImpactFX->GetInstanceCount()==7);
            FScreenshotRequest::RequestScreenshot(Dir/TEXT("KronexRadar.png"),false,false);
        }
        if(KronexPreviewFrame==48) {
            Gold=100000;
            const int32 Pad=Pads.IndexOfByPredicate([&](const FSiegePad& Entry) {
                return Entry.Position.X>Orcs[0].Position.X+120.f&&Entry.Position.Y<0.;
            });
            if(Pad!=INDEX_NONE) {
                Build(Pad,SiegeLaserTower);
                for(int32 Step=0;Step<150&&!Orcs[0].KronexFiring&&
                    (KronexTargetPad(Orcs[0])==INDEX_NONE||Orcs[0].KronexScanElapsed<.22f);++Step) {
                    GameTime+=.025f;
                    Simulate(.025f);
                    UpdateCrowd();
                }
                const FVector Focus=FMath::Lerp(EnemyLocation(Orcs[0]),KronexTowerContact(Pads[Pad]),.54);
                const FVector Offset(1360.,-225.,1360.);
                Camera->SetWorldLocationAndRotation(Focus+Offset,(-Offset).Rotation());
            }
        }
        if(KronexPreviewFrame==50)
            FScreenshotRequest::RequestScreenshot(Dir/TEXT("KronexTargetScan.png"),false,false);
        if(KronexPreviewFrame==52) {
            for(int32 Step=0;Step<40&&!Orcs[0].KronexFiring;++Step) {
                GameTime+=.025f;
                Simulate(.025f);
            }
        }
        if(KronexPreviewFrame>=48) {
            GameTime+=1.f/30.f;
            Simulate(1.f/30.f);
            UpdateCrowd();
            UpdateWeaponFX(1.f/30.f);
        }
        if(KronexPreviewFrame==59)
            FScreenshotRequest::RequestScreenshot(Dir/TEXT("KronexLaser.png"),false,false);
        if(KronexPreviewFrame==62) {
            Damage(0,Orcs[0].BossMaxHealth*.51f/.8f,1);
            SetView({940.,1030.,650.});
        }
        if(KronexPreviewFrame==67)
            FScreenshotRequest::RequestScreenshot(Dir/TEXT("KronexDamage.png"),false,false);
        if(KronexPreviewFrame==72)
            FScreenshotRequest::RequestScreenshot(Dir/TEXT("KronexDetachment.png"),false,false);
        if(KronexPreviewFrame==77) {
            SetView({1450.,1450.,970.});
            Damage(0,Orcs[0].Health,SiegeLaserTower);
        }
        if(KronexPreviewFrame==92||KronexPreviewFrame==105)
            FScreenshotRequest::RequestScreenshot(Dir/FString::Printf(TEXT("KronexDeath_%02d.png"),KronexPreviewFrame),false,false);
        if(KronexPreviewFrame==161)
            FScreenshotRequest::RequestScreenshot(Dir/TEXT("KronexWreck.png"),false,false);
        if(KronexPreviewFrame==164) {
            Wave=TutorialWaveCount;
            UpdateWaveProgress(0.f);
            GameTime+=24.f;
            ClearCombatExplosions();
            UpdateGroundCraters();
            UpdateCrowd();
            UpdateWeaponFX(0.f);
            FScreenshotRequest::RequestScreenshot(Dir/TEXT("KronexDebrisAfterVictory.png"),false,false);
        }
        ++KronexPreviewFrame;
        return;
    }
    constexpr int32 HunterWarmupFrames=32, HunterMotionFrames=24, HunterPausedFrames=24;
    constexpr int32 HunterReviewFrames=HunterWarmupFrames+HunterMotionFrames+HunterPausedFrames;
    constexpr float HunterStartX=TerrainCenterX-240.f;
    static int32 HunterReviewFrame=0;
    if(HunterReviewFrame<2*HunterReviewFrames) {
        const bool bFar=HunterReviewFrame>=HunterReviewFrames;
        const int32 HunterMotionFrame=HunterReviewFrame++%HunterReviewFrames-HunterWarmupFrames;
        const TCHAR* Prefix=bFar?TEXT("HunterFar"):TEXT("Hunter");
        if(HunterMotionFrame==-HunterWarmupFrames) {
            Reset();DesignPhoto=true;SpawnHorde(3);
            Orcs[0].Kind=1;
            Orcs[0].Health=TankMaxHealth(Wave);
            Orcs[0].Position=FVector2f(HunterStartX,0);
            Orcs[2].Kind=2;
            Orcs[2].Health=140.f+22.f*Wave;
            Orcs[2].Position=FVector2f(HunterStartX+60.f,-440.f);
            Orcs[0].Velocity=FVector2f(96.f,0);
            Orcs[1].Position=FVector2f(HunterStartX-130.f,175.f);
            Orcs[1].Velocity=FVector2f(InfantryMarchSpeed,0);
            const FVector Focus=WorldAt(HunterStartX,0,40);
            FVector Offset(1750,2300,2200);
            if(bFar)Offset=FRotator(76.,Offset.Rotation().Yaw,0.).Vector()*9200.;
            Camera->SetWorldLocationAndRotation(Focus+Offset,(-Offset).Rotation());
            SetRainyWeather(true);
            UpdateWeather(SurfaceSoakSeconds);
            UpdateCrowd();
        }
        if(HunterMotionFrame<0)return;
        if(HunterMotionFrame<HunterMotionFrames) {
            FTransform InfantryBefore;
            const bool HadInfantry=Crowd->GetInstanceTransform(1,InfantryBefore);
            Simulate(1.f/30.f);
            Camera->AddWorldOffset(Camera->GetRightVector()*.5);
            UpdateCrowd();
            if(HunterMotionFrame==HunterMotionFrames-1) {
                FTransform InfantryAfter, InfantryPrevious;
                Check(bFar?TEXT("marching infantry writes a previous pose at maximum zoom"):
                    TEXT("marching infantry writes a previous pose at normal zoom"),
                    HadInfantry&&Crowd->GetInstancePrevTransform(1,InfantryPrevious)&&InfantryPrevious.Equals(InfantryBefore)&&
                    Crowd->GetInstanceTransform(1,InfantryAfter)&&InfantryAfter.GetLocation().X>InfantryBefore.GetLocation().X&&
                    Crowd->PerInstanceSMCustomData[Crowd->NumCustomDataFloats+3]==1.f);
                Check(bFar?TEXT("moving Hunter and copter suppress temporal history at maximum zoom"):
                    TEXT("moving Hunter and copter suppress temporal history at normal zoom"),
                    TankBodies->PerInstanceSMCustomData[2]==1.f&&HunterRoadWheels->PerInstanceSMCustomData[2]==1.f&&
                    HunterSprockets->PerInstanceSMCustomData[2]==1.f&&Copters->PerInstanceSMCustomData[2]==1.f&&
                    CopterUpperRotors->PerInstanceSMCustomData[2]==1.f&&CopterLowerRotors->PerInstanceSMCustomData[2]==1.f);
            }
            FScreenshotRequest::RequestScreenshot(Dir/FString::Printf(TEXT("%sMotion_%02d.png"),Prefix,HunterMotionFrame),false,false);
        } else {
            if(HunterMotionFrame==HunterMotionFrames) {
                SetPaused(true);
                UpdateCrowd();
                Check(bFar?TEXT("Hunter advances at maximum zoom with both lenses present"):
                    TEXT("Hunter advances before the pause capture with both lenses present"),
                    Orcs[0].Position.X>HunterStartX+50.f && TankLensGlows->GetInstanceCount()==2);
                Check(bFar?TEXT("paused copter accumulates temporal history at maximum zoom"):
                    TEXT("paused copter accumulates temporal history at normal zoom"),
                    Copters->PerInstanceSMCustomData[2]==0.f&&CopterUpperRotors->PerInstanceSMCustomData[2]==0.f&&
                    CopterLowerRotors->PerInstanceSMCustomData[2]==0.f);
                WriteChecks();
            }
            const int32 PausedFrame=HunterMotionFrame-HunterMotionFrames;
            FScreenshotRequest::RequestScreenshot(Dir/FString::Printf(TEXT("%sPaused_%02d.png"),Prefix,PausedFrame),false,false);
        }
        return;
    }
    const TCHAR* Names[]={
        TEXT("Guardian"), TEXT("Artillery"), TEXT("Giant"), TEXT("AntiAir"), TEXT("Fortress"), TEXT("Commander"),
        TEXT("Tiers"), TEXT("Army"), TEXT("Overview"), TEXT("Headlights"), TEXT("AntiAirClose"), TEXT("AntiAirWake"),
        TEXT("CopterTrail"), TEXT("TankTracksAndDust"), TEXT("TankBurn"), TEXT("TankBurnMoving"), TEXT("HeadlightsDay"),
        TEXT("TankTracksAndDustSide"), TEXT("BurningHunterWreck"), TEXT("HunterMapDay"), TEXT("HunterMapRain"),
        TEXT("D04Barrel1"), TEXT("D04Barrel2"), TEXT("D04Barrel3"), TEXT("Flamethrower"),
        TEXT("HunterArmorClean"), TEXT("HunterArmorScorched"), TEXT("HunterArmorBurning"),
        TEXT("HunterArmorMapClean"), TEXT("HunterArmorMapScorched")
    };
    constexpr int32 PerformanceShot=UE_ARRAY_COUNT(Names);
    constexpr int32 HunterArmorMapScorchedShot=PerformanceShot-1;
    constexpr int32 HunterArmorMapCleanShot=HunterArmorMapScorchedShot-1;
    constexpr int32 HunterArmorBurningShot=HunterArmorMapCleanShot-1;
    constexpr int32 HunterArmorScorchedShot=HunterArmorBurningShot-1;
    constexpr int32 HunterArmorCleanShot=HunterArmorScorchedShot-1;
    constexpr int32 FlamethrowerShot=HunterArmorCleanShot-1;
    constexpr int32 D04FirstShot=FlamethrowerShot-PulseBarrelCount;
    constexpr int32 MapRainShot=D04FirstShot-1;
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
    if (Shot>=HunterArmorCleanShot) {
        SpawnHorde(1);
        auto& Tank=Orcs[0];
        Tank.Kind=1;
        Tank.Position={2250.f,0.f};
        Tank.Health=TankMaxHealth(Wave);
        if (Shot!=HunterArmorCleanShot&&Shot!=HunterArmorMapCleanShot)
            Damage(0,Tank.Health*.72f,1);
        const FVector Focus=WorldAt(Tank.Position.X,Tank.Position.Y,67.f);
        const FVector CloseOffset(-350.,640.,515.);
        const FVector Offset=Shot>=HunterArmorMapCleanShot?CloseOffset.GetSafeNormal()*7200.:CloseOffset;
        Camera->SetWorldLocationAndRotation(Focus+Offset,(-Offset).Rotation());
        SetRainyWeather(false);
        UpdateWeather(SurfaceSoakSeconds);
        GameTime=1.6f;
    } else if (Shot==FlamethrowerShot) {
        Build(4,FlamethrowerTower);
        const FVector At=Pads[4].Position;
        const float Outward=FMath::Sign(At.Y);
        SpawnHorde(4);
        const float TankX=At.X+95;
        Orcs[0].Position={TankX,Outward*185};
        Orcs[0].Kind=1;
        for(int32 Index=1;Index<Orcs.Num();++Index) {
            const float X=At.X-110+(Index-1)*80;
            Orcs[Index].Position={X,RoadCenter(X)+Outward*(60+(Index%2)*54)};
        }
        for(auto& Enemy:Orcs) Enemy.Health=1000.f;
        Orcs[2].Health=1.f;
        const FVector Focus=At+FVector(20,-Outward*545,-45),Eye=Focus+FVector(-920,Outward*910,1270);
        Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());
        FireVerificationTowers(.11f);
        UpdateWeaponFX(0.f);
        for (int32 Step=0; Step<24; ++Step) {
            constexpr float StepTime=.025f;
            GameTime+=StepTime;
            UpdateTowers(StepTime);
            UpdateWeaponFX(StepTime);
        }
    } else if (Shot>=D04FirstShot&&Shot<FlamethrowerShot) {
        auto& Tower=Pads[4];
        Build(4,PulseTower);
        SpawnHorde(1);
        auto& Target=Orcs[0];
        Target.Position=FVector2f(Tower.Position.X+780,Tower.Position.Y-FMath::Sign(Tower.Position.Y)*590);
        Target.Health=10000;
        const FVector Focus=FMath::Lerp(Tower.Position,EnemyLocation(Target),.5);
        const FVector Offset(-550.,-920.,1040.);
        Camera->SetWorldLocationAndRotation(Focus+Offset,(-Offset).Rotation());
        const FRandomStream OriginalRandom=PulseImpactRandom;
        PulseImpactRandom.Initialize(42);
        const int32 WantedShots=Shot-D04FirstShot+1;
        int32 Shots=0;
        constexpr float StepTime=.02f;
        for(int32 Step=0;Step<160&&Shots<WantedShots;++Step) {
            const int32 Next=Tower.NextMuzzle;
            UpdateTowers(StepTime);
            UpdateWeaponFX(StepTime);
            Shots+=int32(Tower.NextMuzzle!=Next);
        }
        Check(TEXT("D04 review captures the intended barrel after it has fired"),Shots==WantedShots);
        UpdateWeaponFX(.065f);
        PulseImpactRandom=OriginalRandom;
        WriteChecks();
    } else if (Shot==MapDayShot || Shot==MapRainShot) {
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
        constexpr int32 ReviewTowers[]={0,1,FortressTower,3,FortressTower,SiegeLaserTower};
        Build(4,MissilePhoto?3:ReviewTowers[Shot]);Selected=DesignPhoto?INDEX_NONE:4;
        if(Shot==2){Pads[4].Experience=VeteranKills;CreateTower(4);}
        const FVector P=Pads[4].Position;SpawnHorde(MissilePhoto?1:7);
        for(int32 I=0;I<Orcs.Num();++I){Orcs[I].Position=MissilePhoto?FVector2f(P.X+755,P.Y+535):FVector2f(P.X+360+I*45,P.Y+460);Orcs[I].Kind=MissilePhoto?2:I==6?1:0;Orcs[I].Health=10000;}
        FireVerificationTowers(.11f);
        if(MissilePhoto) {
            if(const auto* Missile=Effects.FindByPredicate([](const FSiegeEffect& E){return E.Kind==5;})) {
                const float Elapsed=Shot==11?Missile->MaxLife+.12f:Missile->MaxLife*.66f;
                UpdateWeaponFX(Elapsed);
            }
        } else if(Shot==2||Shot==4) {
            UpdateWeaponFX(.65f);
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
        for(int32 I=0;I<4;++I){Build(3+I,FortressTower);for(int32 T=0;T<I;++T)Upgrade(3+I);}
        Selected=5;const FVector Target=(Pads[3].Position+Pads[6].Position)*.5+FVector(0,0,90),Eye=Target+FVector(700,-1550,1600);
        Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    } else if(Shot==7) {
        SpawnHorde(12);for(int32 I=0;I<Orcs.Num();++I){Orcs[I].Position=FVector2f(1800+(I%4)*230,-180+(I/4)*200);Orcs[I].Kind=I<4?1:I<8?2:0;}
        UpdateCrowd();const FVector Target=WorldAt(2200,40,120),Eye=Target+FVector(1100,1500,1200);Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    } else if(Shot==8) {
        for(int32 I=0;I<Pads.Num();++I)Build(I,I%TowerTypes);Wave=3;SpawnHorde(100,true);UpdateCrowd();FireVerificationTowers(.11f);UpdateWeaponFX(0);
        const FVector Target(2400,0,0),Eye(3150,4000,5700);Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());Selected=4;
    } else {
        SpawnHorde(6);for(int32 I=0;I<Orcs.Num();++I){Orcs[I].Kind=1;Orcs[I].Health=TankMaxHealth(Wave);Orcs[I].Position=FVector2f(2000+(I/3)*360,((I%3)-1)*185);}
        const FVector Target=WorldAt(2200,0,45),Eye=Target+FVector(1050,600,850);Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
        SetRainyWeather(Shot!=DayHeadlightsShot);UpdateWeather(SurfaceSoakSeconds);
    }
    NoticeTime=0;UpdateCrowd();UpdateWeaponFX(0);
    if (Shot==HunterArmorScorchedShot||Shot==HunterArmorMapScorchedShot) {
        // Reveal the rendered armor for the matched comparison frames.
        TankDamageFire->ClearInstances();
        TankDamageSmoke->ClearInstances();
    }
    UE_LOG(LogTemp,Display,TEXT("COMBAT PHOTO prepared %s"),Names[Shot]);Last=Now;
}
