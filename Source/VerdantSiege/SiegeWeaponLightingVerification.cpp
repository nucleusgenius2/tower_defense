#include "SiegeWorld.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/LocalFogVolumeComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "StaticMeshResources.h"
#include "Particles/ParticleSystem.h"
#include "Particles/ParticleSystemComponent.h"
#include "ParticleEmitterInstances.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "HAL/IConsoleManager.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealClient.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif

void ASiegeGameMode::ReviewWeaponLighting() {
#if WITH_EDITOR
    if(GShaderCompilingManager&&GShaderCompilingManager->IsCompiling()) {
        // Review time is held while a newly visible permutation compiles.
        // Hold particle time too, otherwise this wait ages a live shot before
        // the first flight sample and falsely reports a clock mismatch.
        for(auto C:NativeParticles)C->CustomTimeDilation=0;
        return;
    }
#endif
    static const TCHAR* Names[]={TEXT("ArtilleryLightOn"),TEXT("ArtilleryLightOff"),TEXT("ArtillerySide"),TEXT("SmokeAfterImpact"),TEXT("GiantLightOn"),TEXT("GiantLightOff"),TEXT("RedBranches"),TEXT("TracksPhase0"),TEXT("TracksPhase1"),TEXT("TankGrounding"),TEXT("FortressLightOn"),TEXT("FortressLightOff"),TEXT("SmokeOnly"),TEXT("SmokeDisabled"),TEXT("ElectricTower"),TEXT("NewTracerTower"),TEXT("OriginalGuardianTower"),TEXT("BulletComparison"),
        TEXT("HellcoreFlight"),TEXT("ArtilleryGroundWave"),TEXT("ArtilleryPressureBlue"),TEXT("ArtilleryPressureBlueLightsOff"),
        TEXT("ArtilleryMuzzle60"),TEXT("ArtilleryMuzzle60Off"),TEXT("ArtilleryMuzzleSmoke"),
        TEXT("VeteranArtilleryMuzzleSmoke"),TEXT("ArtilleryImpactCloud")};
    constexpr int32 StillCount=UE_ARRAY_COUNT(Names);
    constexpr int32 ArtilleryCloudStill=StillCount-1;
    constexpr int32 VeteranMuzzleSmokeStill=ArtilleryCloudStill-1;
    constexpr int32 MuzzleSmokeStill=VeteranMuzzleSmokeStill-1;
    constexpr int32 MuzzleFlashOffStill=MuzzleSmokeStill-1;
    constexpr int32 MuzzleFlashStill=MuzzleFlashOffStill-1;
    static int32 Shot=-1;static double Last=0;static bool Captured=false,Passed=true;static FString Dir;
    const double Now=FPlatformTime::Seconds();
    auto ShellLayersVisible=[&]() {
        int32 Layers[5]={};
        const auto& Data=WeaponFX->PerInstanceSMCustomData;
        for(int32 I=0;I<Data.Num();I+=WeaponFX->NumCustomDataFloats) {
            const int32 Style=FMath::RoundToInt(Data[I]);
            if(Style==1)++Layers[0];
            if(Style>=25&&Style<=28)++Layers[Style-24];
        }
        return Layers[0]==2&&Layers[1]==2&&Layers[2]==2&&Layers[3]==2&&Layers[4]==1;
    };
    auto ElectricBeamMatches=[&](const FSiegeEffect& E) {
        const int32 Index=NativeParticleIds.Find(E.VisualId);
        if(!NativeParticlesUsed.Contains(Index))return false;
        auto* Beam=NativeParticles[Index].Get();
        const auto* Template=E.VeteranBeam?M5VeteranLightning.Get():M5Lightning.Get();
        if(!Beam->IsVisible()||Beam->Template!=Template)return false;
        Beam->ForceAsyncWorkCompletion(UParticleSystemComponent::STALL);
        for(int32 I=0;I<Template->Emitters.Num();++I) {
            FVector Source,Target;
            if(!Beam->GetBeamSourcePoint(I,0,Source)||!Beam->GetBeamTargetPoint(I,0,Target)||
                FVector::DistSquared(Source,E.A)>=1||FVector::DistSquared(Target,E.B)>=1)return false;
        }
        return Beam->GetNumActiveParticles()>0;
    };
    if(Shot>=StillCount) {
        // Exercise real tower shots over successive game frames. Unlike the
        // still comparisons below, particles advance through the engine's
        // ordinary world manager and are never warmed or frozen for a shot.
        static int32 Group=0,Sample=0;static float Time=0,InitialParticleAge=0,PreviousImpactFrame=-1.f;static double Previous=0;
        static bool Started=false,FlightPassed=true,ImpactMotionPassed=true;
        static TArray<TSharedPtr<FJsonValue>> Frames,ImpactMotionFrames;
        constexpr int32 TowerKinds[]={1,TeslaTower,TracerTower,TeslaTower,FortressTower,FortressTower,SiegeLaserTower};
        constexpr int32 EffectKinds[]={1,13,14,13,FSiegeEffect::BlueLaserBeam,FSiegeEffect::VioletLaserBeam,FSiegeEffect::RedLaserImpact};
        constexpr float Times[][3]={{.07f,.18f,.30f},{.08f,.40f,.85f},{.02f,.06f,.10f},{.08f,.40f,.85f},
            {0.f,.27f,.46f},{0.f,.27f,.46f},{0.f,.15f,.23f}};
        const TCHAR* Prefix[]={TEXT("ArtilleryFlight"),TEXT("ElectricFlight"),TEXT("TracerFlight"),TEXT("VeteranElectricFlight"),
            TEXT("LaserImpactMotion"),TEXT("VioletLaserImpactMotion"),TEXT("RedLaserImpactMotion")};
        const bool bElectric=TowerKinds[Group]==TeslaTower;
        const bool bVeteran=Group==3;
        const bool bLaserImpact=Group>=4;
        const auto* ElectricTemplate=bVeteran?M5VeteranLightning.Get():M5Lightning.Get();
        if(!Started) {
            if(auto* Limit=IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS")))Limit->Set(10.f,ECVF_SetByCode);
            Reset();Gold=100000;DesignPhoto=true;Build(4,TowerKinds[Group]);SpawnHorde(1);
            if(bVeteran)Pads[4].Experience=VeteranKills;
            if(Group==5){Pads[4].Experience=VeteranKills;CreateTower(4);}
            const FVector Pad=Pads[4].Position;
            Orcs[0].Kind=bLaserImpact?1:0;Orcs[0].Position=FVector2f(Pad.X+850,Pad.Y+450);Orcs[0].Health=10000;
            const FVector Target=bLaserImpact?EnemyLocation(Orcs[0]):Pad+FVector(430,220,80);
            const FVector Eye=Target+(bLaserImpact?FVector(-390,-650,455):FVector(950,-1300,1150));
            Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
            Pads[4].Cooldown=0;UpdateCrowd();FireVerificationTowers(.001f);UpdateWeaponFX(0);NoticeTime=0;
            InitialParticleAge=0;for(int32 I:NativeParticlesUsed){auto* C=NativeParticles[I].Get();if(bElectric&&C->Template!=ElectricTemplate)continue;if(C->EmitterInstances.Num()&&C->EmitterInstances[0])InitialParticleAge=C->EmitterInstances[0]->SecondsSinceCreation;}
            Time=0;Sample=0;Previous=Now;PreviousImpactFrame=-1.f;Started=true;return;
        }
        const float Dt=bLaserImpact&&Sample==0?0.f:FMath::Clamp(GetWorld()->GetDeltaSeconds(),.001f,.05f);Previous=Now;Time+=Dt;
        UpdateWeaponFX(Dt);
        if(Sample<3&&Time>=Times[Group][Sample]) {
            const auto* E=Effects.FindByPredicate([&](const FSiegeEffect& FX){return FX.Kind==EffectKinds[Group];});
            int32 Particles=0;float ParticleAge=0;FVector At=FVector::ZeroVector;
            for(int32 I:NativeParticlesUsed){auto* C=NativeParticles[I].Get();if(bElectric&&C->Template!=ElectricTemplate)continue;C->ForceAsyncWorkCompletion(UParticleSystemComponent::STALL);Particles+=C->GetNumActiveParticles();At=C->GetComponentLocation();if(C->EmitterInstances.Num()&&C->EmitterInstances[0])ParticleAge=C->EmitterInstances[0]->SecondsSinceCreation-InitialParticleAge;}
            FTransform Shell;
            const bool HasShell=Group==0&&WeaponFX->GetInstanceTransform(0,Shell,true)&&ShellLayersVisible();
            if(HasShell)At=Shell.GetLocation();
            if(E&&Group==2)At=FMath::Lerp(E->A,E->B,1-E->Life/E->MaxLife);
            if(E&&bElectric)At=(E->A+E->B)*.5;
            float ImpactFrame=-1.f;
            bool Visible=E&&(Group==0?HasShell:bElectric?ElectricBeamMatches(*E)&&ParticleAge<=Time+.06f:NativeTracers->GetInstanceCount()>0);
            if(bElectric) {
                const auto& Impact=LaserImpactFX->PerInstanceSMCustomData;
                Visible&=LaserImpactFX->GetInstanceCount()==1&&Impact.IsValidIndex(2)&&
                    Impact[0]==(bVeteran?16.f:14.f)&&Impact[1]==1.f;
            }
            if(bLaserImpact) {
                FTransform Impact;
                const auto& Data=LaserImpactFX->PerInstanceSMCustomData;
                ImpactFrame=Data.IsValidIndex(2)?Data[2]:-1.f;
                const bool HasImpact=LaserImpactFX->GetInstanceCount()==1&&LaserImpactFX->GetInstanceTransform(0,Impact,true);
                const bool HasCenterLight=HasImpact&&CombatLights.ContainsByPredicate([&](const UPointLightComponent* L) {
                    return L->IsVisible()&&L->LightingChannels.bChannel2&&!L->LightingChannels.bChannel0&&
                        L->Intensity>0.f&&L->GetComponentLocation().Equals(Impact.GetLocation(),.01);
                });
                constexpr float ImpactStyles[]={14.f,13.f,15.f};
                const FVector Contact=E?(E->IsEnergyImpact()?E->A:E->B):FVector::ZeroVector;
                const bool StartedAtContact=Sample==0?ImpactFrame==0.f&&Data.IsValidIndex(1)&&Data[1]==1.f:
                    FMath::Abs(ImpactFrame-PreviousImpactFrame)>1.f;
                Visible=E&&HasCenterLight&&
                    FMath::PointDistToSegment(Impact.GetLocation(),Camera->GetComponentLocation(),Contact)<.01&&
                    ImpactFrame>=0.f&&ImpactFrame<FSiegeEffect::LaserImpactFrameCount&&
                    Data[0]==ImpactStyles[Group-4]&&Data[1]>0.f&&StartedAtContact;
                if(E)At=Contact;
                PreviousImpactFrame=ImpactFrame;
                ImpactMotionPassed&=Visible;
            } else {
                FlightPassed&=Visible;
            }
            FVector2D Screen;GetWorld()->GetFirstPlayerController()->ProjectWorldLocationToScreen(At,Screen);
            const FString Name=FString(Prefix[Group])+FString::FromInt(Sample+1);
            auto Frame=MakeShared<FJsonObject>();Frame->SetStringField(TEXT("name"),Name);Frame->SetBoolField(TEXT("passed"),Visible);
            Frame->SetNumberField(TEXT("time"),Time);Frame->SetNumberField(TEXT("particles"),Particles);Frame->SetNumberField(TEXT("screen_x"),Screen.X);Frame->SetNumberField(TEXT("screen_y"),Screen.Y);
            Frame->SetNumberField(TEXT("particle_sim_age"),ParticleAge);
            Frame->SetNumberField(TEXT("particle_initial_age"),InitialParticleAge);
            if(Group==0) {
                const auto& MuzzleData=MuzzleFX->PerInstanceSMCustomData;
                if(MuzzleData.IsValidIndex(2)&&MuzzleData[0]==9.f) {
                    Frame->SetNumberField(TEXT("muzzle_atlas_frame"),1.f+MuzzleData[2]);
                }
            }
            if(E&&bElectric)Frame->SetNumberField(TEXT("beam_age"),1-E->Life/E->MaxLife);
            if(bLaserImpact) {
                Frame->SetNumberField(TEXT("impact_atlas_frame"),1.f+ImpactFrame);
                if(E) {
                    FVector2D BeamStart;
                    const FVector Origin=E->IsEnergyImpact()?E->B:E->A;
                    GetWorld()->GetFirstPlayerController()->ProjectWorldLocationToScreen(Origin,BeamStart);
                    Frame->SetNumberField(TEXT("beam_start_x"),BeamStart.X);
                    Frame->SetNumberField(TEXT("beam_start_y"),BeamStart.Y);
                }
            }
            Frame->SetNumberField(TEXT("world_frame_seconds"),GetWorld()->GetDeltaSeconds());
            Frame->SetNumberField(TEXT("world_x"),At.X);Frame->SetNumberField(TEXT("world_y"),At.Y);Frame->SetNumberField(TEXT("world_z"),At.Z);
            (bLaserImpact?ImpactMotionFrames:Frames).Add(MakeShared<FJsonValueObject>(Frame));
            UE_LOG(LogTemp,Display,TEXT("FLIGHT CHECK %s: %s (%d particles, %s)"),*Name,Visible?TEXT("PASS"):TEXT("FAIL"),Particles,*At.ToString());
            FScreenshotRequest::RequestScreenshot(Dir/(Name+TEXT(".png")),true,false);++Sample;return;
        }
        if(Sample==3&&Time>Times[Group][2]+.08f) {
            Started=false;if(++Group==UE_ARRAY_COUNT(TowerKinds)) {
                auto R=MakeShared<FJsonObject>();R->SetBoolField(TEXT("passed"),FlightPassed);R->SetArrayField(TEXT("checks"),Frames);
                FString JSON;auto W=TJsonWriterFactory<>::Create(&JSON);FJsonSerializer::Serialize(R,W);FFileHelper::SaveStringToFile(JSON,*(Dir/TEXT("NativeFlightChecks.json")));
                auto Motion=MakeShared<FJsonObject>();Motion->SetBoolField(TEXT("passed"),ImpactMotionPassed);Motion->SetArrayField(TEXT("checks"),ImpactMotionFrames);
                FString MotionJson;auto MotionWriter=TJsonWriterFactory<>::Create(&MotionJson);FJsonSerializer::Serialize(Motion,MotionWriter);
                FFileHelper::SaveStringToFile(MotionJson,*(Dir/TEXT("LaserImpactMotionChecks.json")));
                FPlatformMisc::RequestExitWithStatus(false,Passed&&FlightPassed&&ImpactMotionPassed?0:1);
            }
        }
        return;
    }
    auto VisibleLights=[&](){int32 N=0;for(auto L:CombatLights)N+=L->IsVisible()&&L->LightingChannels.bChannel0;return N;};
    auto VisibleVolumes=[&](){int32 N=0;for(auto V:CombatVolumes)N+=V->IsVisible();return N;};
    if(Shot==-1) {
        check(FParse::Value(FCommandLine::Get(),TEXT("SiegeVerificationDir="),Dir)&&FPaths::ConvertRelativePathToFull(Dir).StartsWith(TEXT("F:/")));
        IFileManager::Get().MakeDirectory(*Dir,true);TArray<TSharedPtr<FJsonValue>> Checks;
        auto Check=[&](const TCHAR* Name,bool OK){auto C=MakeShared<FJsonObject>();C->SetStringField(TEXT("name"),Name);C->SetBoolField(TEXT("passed"),OK);Checks.Add(MakeShared<FJsonValueObject>(C));Passed&=OK;UE_LOG(LogTemp,Display,TEXT("LIGHT CHECK %s: %s"),Name,OK?TEXT("PASS"):TEXT("FAIL"));};
        Reset();Gold=100000;Build(4,SiegeLaserTower);SpawnHorde(5);const FVector P=Pads[4].Position;
        const FVector2f Primary(P.X+650,P.Y+300);
        for(int32 I=0;I<5;++I){Orcs[I].Position=Primary+FVector2f(I==0?0:I==1?-70:I==2?-110:I==3?-50:-450,I*12);Orcs[I].Health=10000;Orcs[I].Kind=I==3?2:0;}
        // A lethal primary must not prevent the secondary branches or damage.
        Orcs[0].Health=30;FireVerificationTowers(.1f);
        int32 Branches=0;for(const auto& E:Effects)if(E.Kind==4&&FVector::DistSquared(E.A,EnemyLocation(Orcs[0]))<1)++Branches;
        Check(TEXT("red laser kills primary and damages both nearby ground targets exactly once"),!Orcs[0].Alive&&Orcs[1].Health==9900&&Orcs[2].Health==9900);
        Check(TEXT("red laser excludes airborne and out of radius targets"),Orcs[3].Health==10000&&Orcs[4].Health==10000);
        Check(TEXT("each secondary hit has a beam starting at the primary impact"),Branches==2);
        const int32 SecondaryId=Orcs[1].Id;Orcs[1].Position.X+=20;UpdateWeaponFX(0);bool Followed=false;
        for(const auto& E:Effects)if(E.Kind==4&&E.TargetId==SecondaryId)Followed=FVector::DistSquared(E.B,EnemyLocation(Orcs[1]))<1;
        Check(TEXT("branch endpoints follow stable victim IDs"),Followed);
        Check(TEXT("red laser branches share one muzzle flash"),LaserMuzzleFX->GetInstanceCount()==1);
        const auto& RedImpacts=LaserImpactFX->PerInstanceSMCustomData;
        const auto* BranchImpact=Effects.FindByPredicate([&](const FSiegeEffect& E){return E.Kind==FSiegeEffect::RedLaserImpact&&E.TargetId==SecondaryId;});
        Check(TEXT("red ball lightning appears immediately on primary and branch victims"),LaserImpactFX->GetInstanceCount()==3&&
            RedImpacts.IsValidIndex(8)&&RedImpacts[0]==15.f&&RedImpacts[3]==15.f&&RedImpacts[6]==15.f&&
            RedImpacts[1]>0.f&&RedImpacts[4]>0.f&&RedImpacts[7]>0.f&&RedImpacts[2]==0.f&&RedImpacts[5]==0.f&&RedImpacts[8]==0.f&&
            BranchImpact&&BranchImpact->A.Equals(EnemyLocation(Orcs[1]),.01));
        UpdateWeaponFX(.15f);
        const float FirstRedFrame=RedImpacts.IsValidIndex(2)?RedImpacts[2]:-1.f;
        UpdateWeaponFX(.065f);
        int32 LitCenters=0;
        for(int32 I=0;I<LaserImpactFX->GetInstanceCount();++I) {
            FTransform Flash;
            if(LaserImpactFX->GetInstanceTransform(I,Flash,true)&&CombatLights.ContainsByPredicate([&](const UPointLightComponent* L) {
                return L->IsVisible()&&L->LightingChannels.bChannel2&&!L->LightingChannels.bChannel0&&
                    !L->LightingChannels.bChannel1&&L->Intensity>0.f&&L->GetComponentLocation().Equals(Flash.GetLocation(),.01);
            }))++LitCenters;
        }
        Check(TEXT("red impacts remain visible after the beam with no ground lights"),
            LaserImpactFX->GetInstanceCount()==3&&VisibleLights()==0&&
            FirstRedFrame>=0.f&&RedImpacts.IsValidIndex(2)&&RedImpacts[2]>FirstRedFrame&&
            RedImpacts[2]<FSiegeEffect::LaserImpactFrameCount&&RedImpacts[1]>0.f&&RedImpacts[1]<1.f);
        Check(TEXT("the red impact lights are centered on all three flashes and restricted to enemy meshes"),LitCenters==3&&TankBodies->LightingChannels.bChannel2);
        UpdateWeaponFX(.35f);
        Check(TEXT("red ball lightning clears after its fade"),LaserImpactFX->GetInstanceCount()==0);
        for(int32 BeamKind:{FSiegeEffect::BlueLaserBeam,FSiegeEffect::VioletLaserBeam,4}) {
            const bool bSiegeLaser=BeamKind==4;
            const int32 Kind=bSiegeLaser?SiegeLaserTower:FortressTower;
            Reset();Gold=100000;Build(4,Kind);SpawnHorde(1);
            auto& Pad=Pads[4];
            if(BeamKind==FSiegeEffect::VioletLaserBeam){Pad.Experience=VeteranKills;CreateTower(4);}
            auto& Enemy=Orcs[0];
            Enemy.Kind=0;Enemy.Health=10000;
            Enemy.Position=FVector2f(Pad.Position.X+730,Pad.Position.Y+285);
            Pad.Cooldown=0;
            FireVerificationTowers(.016f);UpdateWeaponFX(0);
            const auto& Data=LaserMuzzleFX->PerInstanceSMCustomData;
            auto FindBeam=[&]() {
                return Effects.FindByPredicate([&](const FSiegeEffect& E){return E.Kind==BeamKind&&E.SourceTowerId==Pad.TowerId;});
            };
            const auto* FirstBeam=FindBeam();
            const auto& ImpactData=LaserImpactFX->PerInstanceSMCustomData;
            FTransform Impact;
            const FVector Eye=Camera->GetComponentLocation();
            const bool HasImpact=FirstBeam&&LaserImpactFX->GetInstanceCount()==1&&LaserImpactFX->GetInstanceTransform(0,Impact,true);
            const double ProjectedScale=HasImpact?Impact.GetScale3D().X*FVector::Dist(Eye,FirstBeam->B)/
                FMath::Max(1.,FVector::Dist(Eye,Impact.GetLocation())):0.;
            Check(*FString::Printf(TEXT("laser effect %d shows the half-size impact on its first contact frame"),BeamKind),
                HasImpact&&ImpactData.IsValidIndex(2)&&ImpactData[0]==BeamKind+11.f&&ImpactData[1]==1.f&&ImpactData[2]==0.f&&
                FMath::PointDistToSegment(Impact.GetLocation(),Eye,FirstBeam->B)<.01&&FMath::IsNearlyEqual(ProjectedScale,1.10,.001));
            UpdateWeaponFX(.08f);
            const auto* Beam=FindBeam();
            FTransform Flash;
            const bool AtMuzzle=Beam&&LaserMuzzleFX->GetInstanceCount()==1&&Data.IsValidIndex(2)&&Data[0]==BeamKind+8.f&&
                LaserMuzzleFX->GetInstanceTransform(0,Flash,true)&&
                Flash.TransformPosition(FVector(100.*(23.5-4.5)/183.-50.,0,0)).Equals(TowerMuzzle(Pad,0),.01)&&
                Flash.GetUnitAxis(EAxis::X).Equals((Beam->B-Beam->A).GetSafeNormal(),.001);
            Check(*FString::Printf(TEXT("laser effect %d colors and aligns the atlas at its muzzle"),BeamKind),AtMuzzle);
            if(!bSiegeLaser) {
                Check(*FString::Printf(TEXT("laser effect %d holds a visible impact at its beam contact"),BeamKind),Beam&&LaserImpactFX->GetInstanceCount()==1&&
                    ImpactData.IsValidIndex(2)&&ImpactData[0]==BeamKind+11.f&&ImpactData[1]==1.f&&
                    ImpactData[2]>0.f&&ImpactData[2]<FSiegeEffect::LaserImpactFrameCount&&
                    LaserImpactFX->GetInstanceTransform(0,Impact,true)&&
                    FMath::PointDistToSegment(Impact.GetLocation(),Camera->GetComponentLocation(),Beam->B)<.01);
            }
            if(bSiegeLaser) {
                UpdateWeaponFX(.08f);
                const bool Fades=Data.IsValidIndex(2)&&Data[1]>0.f&&Data[1]<1.f&&Data[2]>45.f;
                UpdateWeaponFX(.02f);
                Check(TEXT("red muzzle flash advances across the atlas and fades with the short shot"),Fades&&LaserMuzzleFX->GetInstanceCount()==0);
            } else {
                const float Frame=Data.IsValidIndex(2)?Data[2]:-1.f;
                UpdateWeaponFX(.14f);
                const bool Advances=Data.IsValidIndex(2)&&Data[2]>Frame;
                UpdateWeaponFX(7*.42f-.14f);
                const bool Loops=Data.IsValidIndex(2)&&LaserMuzzleFX->GetInstanceCount()==1&&FMath::IsNearlyEqual(Data[2],Frame,.005f);
                UpdateWeaponFX(LaserDuration);
                Check(*FString::Printf(TEXT("laser effect %d loops the atlas until the beam expires"),BeamKind),Advances&&Loops&&LaserMuzzleFX->GetInstanceCount()==0);
            }
        }
        Reset();const FVector A=WorldAt(2100,0,170),B=WorldAt(3000,350,40);
        Effects.Add({A,B,.4f,.8f,1,0,0,300});Effects.Add({A,B,1.8f,2.2f,12,0,0,.8f});UpdateWeaponFX(0);
        Check(TEXT("artillery draws the crossed shell layers and a separate luminous center"),ShellLayersVisible()&&WeaponFX->GetInstanceCount()==9&&ProjectileCores->GetInstanceCount()==0&&NativeParticlesUsed.IsEmpty());
        const FVector Nose=(A+B)*.5+FVector(0,0,FMath::Min(430.f,float(FVector::Dist(A,B))*.20f));
        bool SourceGeometry=true;
        constexpr float Lengths[]={2.492308f,2.243077f,1.121539f,2.367693f};
        constexpr float HalfWidths[]={11.4f,22.8f,18.24f,6.27f};
        for(int32 I=0;I<4;++I) {
            FTransform Sides[2];
            for(int32 Side=0;Side<2;++Side) {
                if(!WeaponFX->GetInstanceTransform(I*2+Side,Sides[Side],true)) {
                    SourceGeometry=false;
                    continue;
                }
                const FVector Scale=Sides[Side].GetScale3D();
                const FVector Tip=Sides[Side].GetLocation()+Sides[Side].GetUnitAxis(EAxis::X)*Scale.X*50;
                SourceGeometry&=Tip.Equals(Nose,.1)&&FMath::IsNearlyEqual(Scale.X,Lengths[I]*.6,.001)
                    &&FMath::IsNearlyEqual(Scale.Y,HalfWidths[I]*.06,.001);
            }
            SourceGeometry&=FMath::Abs(FVector::DotProduct(Sides[0].GetUnitAxis(EAxis::Z),Sides[1].GetUnitAxis(EAxis::Z)))<.001;
        }
        Check(TEXT("all crossed layers use the source dimensions and meet at the shell nose"),SourceGeometry);
        FTransform Sphere,InnerGlow;
        Check(TEXT("the round luminous core is centered within the inner glow"),
            WeaponFX->GetInstanceTransform(8,Sphere,true)&&WeaponFX->GetInstanceTransform(2,InnerGlow,true)
            &&Sphere.GetLocation().Equals(InnerGlow.GetLocation(),.1)
            &&Sphere.GetScale3D().Equals(FVector(.28,.28,1),.001));
        Check(TEXT("artillery has three local surface lights and a textured volumetric wake"),VisibleLights()==3&&VisibleVolumes()>0&&CombatSmoke->GetInstanceCount()>0);
        bool Physical=true;float MaxRadius=0;
        for(auto L:CombatLights)if(L->IsVisible()){Physical&=L->IntensityUnits==ELightUnits::Lumens&&L->bUseInverseSquaredFalloff&&!L->CastShadows&&L->VolumetricScatteringIntensity>0;MaxRadius=FMath::Max(MaxRadius,L->AttenuationRadius);}
        Check(TEXT("shell light is local with a maximum terrain radius of 240cm"),Physical&&MaxRadius==240);
        UpdateWeaponFX(.42f);
        Check(TEXT("textured smoke and projectile wake volumes persist after impact"),!Effects.ContainsByPredicate([](const FSiegeEffect& E){return E.Kind==1;})&&VisibleVolumes()>0&&CombatSmoke->GetInstanceCount()>0);
        UpdateWeaponFX(3);Check(TEXT("expired effects release weapon layers lights and smoke"),Effects.IsEmpty()&&NativeParticlesUsed.IsEmpty()&&WeaponFX->GetInstanceCount()==0&&ProjectileCores->GetInstanceCount()==0&&VisibleLights()==0&&VisibleVolumes()==0&&CombatSmoke->GetInstanceCount()==0);
        Effects.Add({A,B,.41f,.8f,1});
        Effects.Last().VeteranArtillery=true;
        Effects.Add_GetRef({A,B,.41f+FSiegeEffect::HellcoreSmokeLifetime,.8f+FSiegeEffect::HellcoreSmokeLifetime,
            FSiegeEffect::ArtilleryWake,0,0,.8f}).VeteranArtillery=true;
        UpdateWeaponFX(0);
        const auto& WakeData=CombatSmoke->PerInstanceSMCustomData;
        bool GrayWisps=CombatSmoke->GetInstanceCount()==36 && VisibleVolumes()==0;
        for(int32 I=0;I<WakeData.Num();I+=CombatSmoke->NumCustomDataFloats)GrayWisps&=WakeData[I]==2.f;
        Check(TEXT("Hellcore emits three gray wisps per point after the wake delay"),GrayWisps);
        auto* HellcoreMaterial=Cast<UMaterialInstanceDynamic>(HellcoreProjectiles->GetMaterial(0));
        const FLinearColor Emission=HellcoreMaterial?HellcoreMaterial->K2_GetVectorParameterValue(TEXT("EmissiveColor")):FLinearColor::Black;
        FTransform BeforeTurn,AfterTurn;
        const bool HasMesh=HellcoreProjectiles->GetInstanceCount()==1&&
            HellcoreProjectiles->GetInstanceTransform(0,BeforeTurn,true);
        const FTransform View=Camera->GetComponentTransform();
        Camera->SetWorldLocationAndRotation(View.GetLocation()+FVector(300,-500,200),FRotator(-45,0,0));
        UpdateWeaponFX(0);
        Camera->SetWorldTransform(View);
        const float FlightT=1-Effects[0].Life/Effects[0].MaxLife;
        const FVector FlightTangent=TowerShotDirection(1,A,B,FlightT).GetSafeNormal();
        Check(TEXT("Hellcore uses the bullet tracer mesh with blue emission and follows the flight tangent from every view"),
            HasMesh&&HellcoreProjectiles->GetInstanceTransform(0,AfterTurn,true)&&BeforeTurn.Equals(AfterTurn,.001)&&
            BeforeTurn.GetRotation().RotateVector(TracerAxis).Equals(FlightTangent,.001)&&
            HellcoreProjectiles->GetStaticMesh()==NativeTracers->GetStaticMesh()&&
            HellcoreMaterial&&HellcoreMaterial->Parent==NativeTracers->GetMaterial(0)&&
            Emission.B>Emission.G&&Emission.G>Emission.R&&VisibleLights()==2);
        FTransform Halo;
        Check(TEXT("Hellcore draws one wide halo along the flight tangent"),WeaponFX->GetInstanceCount()==1&&
            WeaponFX->GetInstanceTransform(0,Halo,true)&&Halo.GetUnitAxis(EAxis::X).Equals(FlightTangent,.001)&&
            Halo.GetScale3D().Y>.5);
        UpdateWeaponFX(1.9f);
        Check(TEXT("Hellcore gray smoke lingers beyond the EDF wake duration"),
            CombatSmoke->GetInstanceCount()>0&&HellcoreProjectiles->GetInstanceCount()==0&&
            !Effects.ContainsByPredicate([](const FSiegeEffect& E){return E.Kind==1;}));
        Reset();
        for(int32 I=0;I<100;++I)Effects.Add({A+FVector(I*3,0,0),B,.4f,.8f,1});UpdateWeaponFX(0);
        Check(TEXT("one hundred shells share one mesh and the 64-light pool"),WeaponFX->GetInstanceCount()==900&&NativeParticlesUsed.IsEmpty()&&CombatLights.Num()<=64&&VisibleLights()==64&&CombatVolumes.Num()<=64);
        Reset();SpawnHorde(1);Orcs[0].Kind=1;Orcs[0].Position=FVector2f(A.X+1750,A.Y+300);
        Effects.Add({A,EnemyLocation(Orcs[0]),1,1,13,0,Orcs[0].Id});UpdateWeaponFX(0);
        Check(TEXT("the distant blue shot uses the archive beam and muzzle"),ElectricBeamMatches(Effects[0])&&NativeParticlesUsed.Num()==2&&WeaponFX->GetInstanceCount()==0&&VisibleLights()==3&&VisibleVolumes()==0);
        if(const int32 Index=NativeParticleIds.Find(Effects[0].VisualId);NativeParticlesUsed.Contains(Index)) {
            auto* C=NativeParticles[Index].Get();const float Age=C->EmitterInstances[0]->SecondsSinceCreation;DesignPhoto=false;
            Paused=true;FinishNativeWeapons();AdvanceNativeWeapon(*C,.5f);
            Check(TEXT("manual pause preserves native beam particle state"),C->CustomTimeDilation==0&&C->EmitterInstances[0]->SecondsSinceCreation==Age);
            Paused=false;MenuOpen=true;FinishNativeWeapons();AdvanceNativeWeapon(*C,.5f);
            Check(TEXT("escape menu freezes native particles as well as gameplay"),C->CustomTimeDilation==0&&C->EmitterInstances[0]->SecondsSinceCreation==Age);
            MenuOpen=false;Speed=2;FinishNativeWeapons();AdvanceNativeWeapon(*C,.05f);
            const float WorldDt=GetWorld()->GetDeltaSeconds(),ExpectedRate=2*FMath::Min(WorldDt,.05f)/FMath::Max(WorldDt,.0001f);
            Check(TEXT("resuming restores native particles at the game clock and selected speed"),FMath::IsNearlyEqual(C->CustomTimeDilation,ExpectedRate)&&C->EmitterInstances[0]->SecondsSinceCreation>Age);
            Speed=1;
        }
        Orcs[0].Position.Y+=75;UpdateWeaponFX(.1f);
        Check(TEXT("the electric beam follows the moving tank"),ElectricBeamMatches(Effects[0])&&Effects[0].B.Equals(LaserContact(Orcs[0],Effects[0].A)));
        UpdateWeaponFX(1);
        Check(TEXT("expired electric beam leaves only its fading impact"),Effects.Num()==1&&Effects[0].IsElectricImpact()&&
            LaserImpactFX->GetInstanceCount()==1&&WeaponFX->GetInstanceCount()==0&&VisibleLights()==0&&
            !NativeParticles.ContainsByPredicate([&](auto C){return C->Template==M5Lightning&&C->IsVisible();}));
        UpdateWeaponFX(FSiegeEffect::LaserImpactLifetime);
        Check(TEXT("the electric impact releases its atlas and center light at the end of its fade"),
            Effects.IsEmpty()&&LaserImpactFX->GetInstanceCount()==0&&
            !CombatLights.ContainsByPredicate([](const UPointLightComponent* L){return L->IsVisible();}));
        {
            Reset();Gold=100000;Build(4,TracerTower);Upgrade(4);SpawnHorde(1);
            const FVector Pad=Pads[4].Position;
            Orcs[0].Kind=0;Orcs[0].Position=FVector2f(Pad.X+850,Pad.Y+450);Orcs[0].Health=10000;
            Pads[4].Cooldown=0.f;
            FireVerificationTowers(0);UpdateWeaponFX(0);
            const auto& Data=WeaponFX->PerInstanceSMCustomData;
            const auto& MuzzleData=MuzzleFX->PerInstanceSMCustomData;
            const bool StartsSoft=WeaponFX->GetInstanceCount()==4&&Data.IsValidIndex(1)&&Data[1]==1&&
                MuzzleFX->GetInstanceCount()==5&&MuzzleData.IsValidIndex(3)&&MuzzleData[3]==0.f&&VisibleLights()==1;
            UpdateWeaponFX(.13f);
            Check(TEXT("level two Tracer fires the Guardian bullet and muzzle flash without lighting the ground after the flash"),
                StartsSoft&&WeaponFX->GetInstanceCount()==4&&Data.IsValidIndex(1)&&Data[1]==0&&
                MuzzleFX->GetInstanceCount()<=1&&VisibleLights()==0);
            UpdateWeaponFX(.5f);
            Check(TEXT("level two Tracer keeps the Guardian impact effect and damage without lighting the ground"),
                WeaponFX->GetInstanceCount()==1&&Data.IsValidIndex(0)&&Data[0]==7&&Orcs[0].Health<10000&&VisibleLights()==0);
        }
        {
            Reset();Gold=100000;Build(4,TracerTower);SpawnHorde(1);
            auto& Pad=Pads[4];
            Orcs[0].Kind=0;Orcs[0].Position=FVector2f(Pad.Position.X+850,Pad.Position.Y+450);Orcs[0].Health=10000;
            const auto& MuzzleData=MuzzleFX->PerInstanceSMCustomData;
            bool Aligned=true,NoGroundFlashes=true;
            for(int32 Index=0;Index<TowerModels[TracerTower].Muzzles.Num();++Index) {
                Pad.Cooldown=0;
                const float PreviousHealth=Orcs[0].Health;
                FireVerificationTowers(0);
                UpdateWeaponFX(.04f);
                FTransform Flash;
                Aligned&=MuzzleFX->GetInstanceCount()==1&&MuzzleData.IsValidIndex(2)&&MuzzleData[0]==9.f&&
                    FMath::IsNearlyEqual(MuzzleData[2],29.f,.01f)&&MuzzleFX->GetInstanceTransform(0,Flash,true)&&
                    Flash.TransformPosition(FVector(-50.+100.*.08/1.20,0,0)).Equals(TowerMuzzle(Pad,Index),.01)&&
                    Flash.GetUnitAxis(EAxis::X).Equals(Pad.Barrel->GetForwardVector(),.001)&&
                    FMath::IsNearlyEqual(Flash.GetScale3D().X,.42,.001);
                NoGroundFlashes&=NativeTracers->GetInstanceCount()==1&&WeaponFX->GetInstanceCount()==0&&VisibleLights()==0;
                UpdateWeaponFX(.10f);
                NoGroundFlashes&=MuzzleFX->GetInstanceCount()==0&&NativeTracers->GetInstanceCount()==1&&VisibleLights()==0;
                UpdateWeaponFX(.5f);
                NoGroundFlashes&=Effects.IsEmpty()&&NativeTracers->GetInstanceCount()==0&&
                    WeaponFX->GetInstanceCount()==0&&VisibleLights()==0&&Orcs[0].Health<PreviousHealth;
            }
            Check(TEXT("Tracer plays a quarter-size artillery flash at each barrel outlet"),Aligned);
            Check(TEXT("Tracer flights and hits produce no terrain lights or impact flashes and still deal damage"),NoGroundFlashes);
        }
        for(int32 Kind:{2,3}) {
            bool StableGroundLight=true;
            float PreviousDensity=0;
            for(float TargetDistance:{1190.f,1210.f}) {
                Reset();
                const FVector Target=WorldAt(A.X+TargetDistance,A.Y,TargetDistance>1200?300:40);
                Effects.Add({A,Target,.2f,.3f,Kind});
                UpdateWeaponFX(0);
                float BeamLumens=0;
                for(auto Light:CombatLights)if(Light->IsVisible()) {
                    const FVector At=Light->GetComponentLocation();
                    StableGroundLight&=FMath::IsNearlyEqual(At.Z-Height(At.X,At.Y),115.,.01)&&
                        Light->Intensity>100&&Light->Intensity<260&&Light->SourceLength>0;
                    BeamLumens+=Light->Intensity;
                }
                const float Density=BeamLumens/TargetDistance;
                StableGroundLight&=VisibleLights()==6&&Density>0&&
                    (PreviousDensity==0||FMath::IsNearlyEqual(Density,PreviousDensity,.001f));
                PreviousDensity=Density;
            }
            Check(Kind==2?TEXT("violet laser ground lighting stays soft at different target distances and heights"):
                TEXT("blue laser ground lighting stays visible at different target distances and heights"),StableGroundLight);
        }
        Reset();StartBonusTankWave();
        Check(TEXT("bonus wave spawns twelve Hunter meshes without consuming a standard wave"),
            Wave==0&&Alive==12&&BonusTankWave&&TankBodies->GetStaticMesh()&&TankBodies->GetInstanceCount()==12&&
            !Orcs.ContainsByPredicate([](const FSiegeOrc& Orc){return !IsTank(Orc.Kind)||Orc.Health!=BonusTankHealth;}));
        UpdateCrowd();
        FTransform Before,After;
        const bool HadTank=TankBodies->GetInstanceTransform(0,Before);
        Simulate(.25f);UpdateCrowd();
        Check(TEXT("bonus wave Hunter meshes advance along their lanes"),
            HadTank&&TankBodies->GetInstanceTransform(0,After)&&After.GetLocation().X>Before.GetLocation().X&&
            FMath::IsNearlyEqual(After.GetLocation().Y,Before.GetLocation().Y));
        bool Grounded=TankBodies->GetInstanceCount()==Orcs.Num();
        for(int32 I=0;I<Orcs.Num();++I) {
            FTransform Tank;
            Grounded&=TankBodies->GetInstanceTransform(I,Tank)&&
                Tank.GetLocation().Equals(WorldAt(Orcs[I].Position.X,Orcs[I].Position.Y,5),.01);
        }
        Check(TEXT("each Hunter mesh follows the sampled terrain height"),Grounded);
        Reset();Gold=100000;Build(4,1);SpawnHorde(1);
        Orcs[0].Kind=0;Orcs[0].Health=10000;
        Orcs[0].Position=FVector2f(Pads[4].Position.X+830,Pads[4].Position.Y+400);
        Pads[4].Cooldown=0;
        FireVerificationTowers(.016f);UpdateWeaponFX(.11f);
        Check(TEXT("artillery shell flies without a wake during the opening flash"),
            Effects.ContainsByPredicate([](const FSiegeEffect& Effect){return Effect.Kind==1;})&&
            Effects.ContainsByPredicate([](const FSiegeEffect& Effect){return Effect.Kind==FSiegeEffect::ArtilleryWake;})&&
            CombatSmoke->GetInstanceCount()==0&&VisibleVolumes()==0&&ActiveCombatExplosions.IsEmpty());
        const auto& FlashData=MuzzleFX->PerInstanceSMCustomData;
        FTransform Flash;
        Check(TEXT("artillery flash starts at the active muzzle and follows the barrel"),
            MuzzleFX->GetInstanceCount()==1&&FlashData.IsValidIndex(2)&&FlashData[0]==9.f&&
            MuzzleFX->GetInstanceTransform(0,Flash,true)&&
            Flash.TransformPosition(FVector(-50.+100.*.08/1.20,0,0)).Equals(TowerMuzzle(Pads[4],0),.01)&&
            Flash.GetUnitAxis(EAxis::X).Equals(Pads[4].Barrel->GetForwardVector(),.001));
        const float FirstFrame=FlashData.IsValidIndex(2)?FlashData[2]:0.f;
        UpdateWeaponFX(.05f);
        FTransform FirstWisp;
        Check(TEXT("artillery wake starts downrange after the opening flash"),
            CombatSmoke->GetInstanceTransform(0,FirstWisp,true)&&VisibleVolumes()>0&&
            FVector::Dist(FirstWisp.GetLocation(),TowerMuzzle(Pads[4],0))>140.f);
        UpdateWeaponFX(.05f);
        Check(TEXT("artillery flash plays successive atlas frames"),FlashData.IsValidIndex(2)&&FlashData[2]>FirstFrame);
        UpdateWeaponFX(.50f);
        const TArray<float> NormalSmoke=FlashData;
        bool PlumeVisible=MuzzleFX->GetInstanceCount()>=12;
        for(int32 I=0;I<NormalSmoke.Num();I+=MuzzleFX->NumCustomDataFloats)
            PlumeVisible&=NormalSmoke[I]>=4.f&&NormalSmoke[I]<=7.f;
        Check(TEXT("artillery still emits its original muzzle smoke after the flash ends"),PlumeVisible);
        Reset();Gold=100000;Build(4,1);SpawnHorde(1);
        Orcs[0].Kind=0;Orcs[0].Health=10000;
        Orcs[0].Position=FVector2f(Pads[4].Position.X+830,Pads[4].Position.Y+400);
        Pads[4].Experience=VeteranKills;
        Pads[4].Cooldown=0;
        FireVerificationTowers(.016f);UpdateWeaponFX(.08f);
        Check(TEXT("Hellcore shell flies without a wake during the opening flash"),
            HellcoreProjectiles->GetInstanceCount()==1&&WeaponFX->GetInstanceCount()==1&&
            CombatSmoke->GetInstanceCount()==0&&VisibleVolumes()==0);
        UpdateWeaponFX(.63f);
        bool SameSmoke=PlumeVisible&&NormalSmoke.Num()==FlashData.Num();
        for(int32 I=0;SameSmoke&&I<NormalSmoke.Num();++I)
            SameSmoke=FMath::IsNearlyEqual(NormalSmoke[I],FlashData[I],.001f);
        Check(TEXT("veteran artillery emits the same original muzzle smoke"),SameSmoke);
        UpdateWeaponFX(FSiegeEffect::ArtilleryMuzzleSmokeDuration);
        Check(TEXT("the original artillery muzzle plume expires"),MuzzleFX->GetInstanceCount()==0);
        for(int32 Kind:{0,1,3,TracerTower}) {
            Reset();Gold=100000;Build(4,Kind);
            auto& Pad=Pads[4];
            Pad.Level=MaxTowerLevel;
            CreateTower(4);
            const auto& Model=TowerModels[Kind];
            const FVector Target=Pad.Position+FVector(780,250,Kind==3?440:-35);
            TurnTower(Pad,Target,1.f);
            bool Aligned=true;
            for(int32 Index=0;Index<Model.Muzzles.Num();++Index) {
                const FVector Muzzle=AimTowerBarrel(Pad,Index,Target);
                const FVector Direction=TowerShotDirection(Kind,Muzzle,Target).GetSafeNormal();
                const FVector Mount=Pad.Head->GetComponentTransform().TransformPosition(Model.BarrelPivot);
                Aligned&=FVector::DotProduct(Direction,Pad.Barrel->GetForwardVector())>.99995&&
                    Pad.Barrel->GetComponentTransform().TransformPosition(Model.BarrelPivot).Equals(Mount,.01);
            }
            Check(*FString::Printf(TEXT("type %d rotates every barrel outlet along its launch direction while holding the mount"),Kind),Aligned);
        }
        VerifyCombat(Check);
        auto R=MakeShared<FJsonObject>();R->SetBoolField(TEXT("passed"),Passed);R->SetArrayField(TEXT("checks"),Checks);FString JSON;auto W=TJsonWriterFactory<>::Create(&JSON);FJsonSerializer::Serialize(R,W);FFileHelper::SaveStringToFile(JSON,*(Dir/TEXT("WeaponLightingChecks.json")));
        Shot=FParse::Param(FCommandLine::Get(),TEXT("SiegeNativeOnly"))?14:0;
    }
    const double CaptureDelay=Shot==19||Shot==ArtilleryCloudStill?.16:Shot>=20?.23:1.3;
    if(Now-Last<(Captured?1.3:CaptureDelay))return;
    if(Captured) {
        Captured=false;
        ++Shot;
        if(FParse::Param(FCommandLine::Get(),TEXT("SiegeNativeOnly"))) {
            if(Shot==19)Shot=MuzzleFlashStill;
            else if(Shot==ArtilleryCloudStill)Shot=StillCount;
        }
        if(Shot>=StillCount)return;
    }
    else if(Last>0) {
        FScreenshotRequest::RequestScreenshot(Dir/(FString(Names[Shot])+TEXT(".png")),true,false);
        Captured=true;Last=Now;return;
    }
    Reset();Gold=100000;Paused=true;DesignPhoto=true;const FVector P=WorldAt(2400,0,0);
    const FVector Focus=P+FVector(420,190,120);FVector Eye=Focus+FVector(900,-1500,1250);
    if(Shot<=3||Shot==12||Shot==13||Shot==18) {
        const FVector A=P+FVector(0,0,165),B=WorldAt(3250,350,40);
        const bool bHellcore=Shot==18;
        const float SmokeLifetime=bHellcore?FSiegeEffect::HellcoreSmokeLifetime:FSiegeEffect::ArtillerySmokeLifetime;
        Effects.Add_GetRef({A,B,.33f,.8f,1,0,0,300}).VeteranArtillery=bHellcore;
        Effects.Add_GetRef({A,B,.33f+SmokeLifetime,.8f+SmokeLifetime,FSiegeEffect::ArtilleryWake,0,0,.8f}).VeteranArtillery=bHellcore;
        if(Shot==2||bHellcore)Eye=Focus+FVector(-1300,700,780);
        if(Shot==3||Shot==12||Shot==13)UpdateWeaponFX(.75f);
        if(Shot==12||Shot==13)Effects.RemoveAll([](const FSiegeEffect& E){return E.Kind!=12;});
    } else if(Shot==4||Shot==5||Shot==10||Shot==11) {
        const int32 Kind=Shot>=10?3:2;Effects.Add({P+FVector(-200,-120,160),WorldAt(3200,350,40),.2f,.3f,Kind});
        FadeEnergyImpact(Effects.Last(),.13f,0.f);
    } else if(Shot==6) {
        Build(4,SiegeLaserTower);SpawnHorde(5);const FVector Pad=Pads[4].Position;
        for(int32 I=0;I<5;++I){Orcs[I].Kind=0;Orcs[I].Health=10000;Orcs[I].Position=FVector2f(Pad.X+650-I*45,Pad.Y+300+(I%2?100:-100));}
        Pads[4].Cooldown=0.f;
        FireVerificationTowers(.02f);UpdateWeaponFX(.105f);
        const FVector Target=Pad+FVector(360,190,70);Eye=Target+FVector(750,-1100,1050);Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    } else if(Shot==ArtilleryCloudStill) {
        const FVector Impact=WorldAt(2850,270,15);
        const FVector Target=Impact+FVector(0,0,155);
        Eye=Target+FVector(660,-880,590);
        Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
        SetPaused(false);
        SpawnArtilleryExplosion(Impact,true,.18f);
    } else if(Shot>=MuzzleFlashStill&&Shot<=VeteranMuzzleSmokeStill) {
        Build(4,1);SpawnHorde(1);
        const FVector Pad=Pads[4].Position;
        Orcs[0].Kind=0;Orcs[0].Health=10000;Orcs[0].Position=FVector2f(Pad.X+850,Pad.Y+430);
        if(Shot==VeteranMuzzleSmokeStill)Pads[4].Experience=VeteranKills;
        Pads[4].Cooldown=0;
        FireVerificationTowers(.02f);
        const bool SmokeOnly=Shot>=MuzzleSmokeStill;
        const FVector Target=SmokeOnly?Pad+FVector(190,75,145):TowerMuzzle(Pads[4],0)+Pads[4].Barrel->GetForwardVector()*55;
        Eye=Target+(SmokeOnly?FVector(760,-1160,910):FVector(260,-650,455));
        Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
        UpdateWeaponFX(SmokeOnly?.65f:.02f+FSiegeEffect::ArtilleryMuzzlePeakTime);
    } else if(Shot>=18) {
        const FVector Impact=WorldAt(2850,270,15);
        const FVector Target=Impact+FVector(0,0,80);
        Eye=Target+FVector(670,-750,570);
        Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
        SetPaused(false);
        SpawnArtilleryExplosion(Impact,Shot>=20,.33f);
    } else if(Shot>=14) {
        const int32 Kind=Shot==14?TeslaTower:Shot==15?TracerTower:0;Build(4,Kind);Selected=4;SpawnHorde(1);const FVector Pad=Pads[4].Position;
        Orcs[0].Kind=0;Orcs[0].Position=FVector2f(Pad.X+850,Pad.Y+450);Orcs[0].Health=10000;
        FireVerificationTowers(.1f);for(auto& E:Effects)if(E.Kind==14||E.Kind==0)E.Life=E.MaxLife*.45f;
        if(Shot==15)for(auto& E:Effects)if(E.Kind==FSiegeEffect::TracerMuzzle)
            E.Life=E.MaxLife-FSiegeEffect::TracerMuzzleDuration*(FSiegeEffect::ArtilleryMuzzlePeakTime/FSiegeEffect::ArtilleryMuzzleDuration);
        if(Shot==17){Build(5,TracerTower);Pads[4].Cooldown=0;Pads[5].Cooldown=0;FireVerificationTowers(.01f);for(auto& E:Effects)if(E.Kind==14||E.Kind==0)E.Life=E.MaxLife*.45f;}
        const FVector Target=Pad+FVector(430,220,80);Eye=Target+FVector(950,-1300,1150);Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    } else {
        StartBonusTankWave();Paused=true;for(auto& O:Orcs)O.Position.X+=2350-MapEntranceX;
        Eye=P+FVector(700,1100,900);if(Shot==9)Eye=P+FVector(300,1300,680);
        Camera->SetWorldLocationAndRotation(Eye,(P-Eye).Rotation());
        if(Shot!=9) {
            for(int32 Step=0;Step<(Shot==7?80:120);++Step)Simulate(.025f);
            DrawVehicleTrails();
        }
    }
    if((Shot!=6&&Shot<14&&!(Shot>=7&&Shot<=9))||Shot==18)Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());
    NoticeTime=0;UpdateCrowd();UpdateWeaponFX(0);
    if(Shot==MuzzleFlashOffStill&&MuzzleFX->GetInstanceCount()>0)MuzzleFX->RemoveInstance(0);
    for(int32 I:NativeParticlesUsed) {
        auto* C=NativeParticles[I].Get();
        C->CustomTimeDilation=1;
        AdvanceNativeWeapon(*C,.36f);
        C->CustomTimeDilation=0;
    }
    if(Shot==1||Shot==5||Shot==11||Shot==21)for(auto L:CombatLights)L->SetVisibility(false);
    CombatSmoke->SetVisibility(Shot!=13);
    if(Shot==13)for(auto V:CombatVolumes)V->SetVisibility(false);
    Last=Now;
}
