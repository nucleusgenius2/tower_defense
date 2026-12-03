#include "SiegeWorld.h"
#include "SiegeTankSpriteLayout.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/LocalFogVolumeComponent.h"
#include "Engine/StaticMesh.h"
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
    static int32 Shot=-1;static double Last=0;static bool Captured=false,Passed=true;static FString Dir;
    const double Now=FPlatformTime::Seconds();
    if(Shot>=18) {
        // Exercise real tower shots over successive game frames. Unlike the
        // still comparisons below, particles advance through the engine's
        // ordinary world manager and are never warmed or frozen for a shot.
        static int32 Group=0,Sample=0;static float Time=0,InitialParticleAge=0;static double Previous=0;
        static bool Started=false,FlightPassed=true;static TArray<TSharedPtr<FJsonValue>> Frames;
        constexpr int32 TowerKinds[]={1,6,7},EffectKinds[]={1,13,14};
        constexpr float Times[3][3]={{.07f,.18f,.30f},{.08f,.40f,.70f},{.02f,.06f,.10f}};
        const TCHAR* Prefix[]={TEXT("ArtilleryFlight"),TEXT("ElectricFlight"),TEXT("TracerFlight")};
        if(!Started) {
            if(auto* Limit=IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS")))Limit->Set(10.f,ECVF_SetByCode);
            Reset();Gold=100000;DesignPhoto=true;Build(4,TowerKinds[Group]);SpawnHorde(1);
            const FVector Pad=Pads[4].Position,Target=Pad+FVector(430,220,80),Eye=Target+FVector(950,-1300,1150);
            Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
            Orcs[0].Kind=0;Orcs[0].Position=FVector2f(Pad.X+850,Pad.Y+450);Orcs[0].Health=10000;
            Pads[4].Cooldown=0;UpdateCrowd();UpdateTowers(.001f);UpdateWeaponFX(0);NoticeTime=0;
            InitialParticleAge=0;for(int32 I:NativeParticlesUsed){auto* C=NativeParticles[I].Get();if(Group==1&&C->Template!=M5Lightning)continue;if(C->EmitterInstances.Num()&&C->EmitterInstances[0])InitialParticleAge=C->EmitterInstances[0]->SecondsSinceCreation;}
            Time=0;Sample=0;Previous=Now;Started=true;return;
        }
        const float Dt=FMath::Clamp(GetWorld()->GetDeltaSeconds(),.001f,.05f);Previous=Now;Time+=Dt;
        UpdateWeaponFX(Dt);
        if(Sample<3&&Time>=Times[Group][Sample]) {
            const auto* E=Effects.FindByPredicate([&](const FSiegeEffect& FX){return FX.Kind==EffectKinds[Group];});
            int32 Particles=0;float ParticleAge=0;FVector At=FVector::ZeroVector;
            for(int32 I:NativeParticlesUsed){auto* C=NativeParticles[I].Get();if(Group==1&&C->Template!=M5Lightning)continue;C->ForceAsyncWorkCompletion(UParticleSystemComponent::STALL);Particles+=C->GetNumActiveParticles();At=C->GetComponentLocation();if(C->EmitterInstances.Num()&&C->EmitterInstances[0])ParticleAge=C->EmitterInstances[0]->SecondsSinceCreation-InitialParticleAge;}
            if(E&&Group==2)At=FMath::Lerp(E->A,E->B,1-E->Life/E->MaxLife);
            const bool Visible=E&&(Group==2?NativeTracers->GetInstanceCount()>0:Particles>0&&(Group==0||ParticleAge<=Time+.06f));FlightPassed&=Visible;
            FVector2D Screen;GetWorld()->GetFirstPlayerController()->ProjectWorldLocationToScreen(Group==1&&E?(E->A+E->B)*.5:At,Screen);
            const FString Name=FString(Prefix[Group])+FString::FromInt(Sample+1);
            auto Frame=MakeShared<FJsonObject>();Frame->SetStringField(TEXT("name"),Name);Frame->SetBoolField(TEXT("passed"),Visible);
            Frame->SetNumberField(TEXT("time"),Time);Frame->SetNumberField(TEXT("particles"),Particles);Frame->SetNumberField(TEXT("screen_x"),Screen.X);Frame->SetNumberField(TEXT("screen_y"),Screen.Y);
            Frame->SetNumberField(TEXT("particle_sim_age"),ParticleAge);
            Frame->SetNumberField(TEXT("particle_initial_age"),InitialParticleAge);
            Frame->SetNumberField(TEXT("world_frame_seconds"),GetWorld()->GetDeltaSeconds());
            Frame->SetNumberField(TEXT("world_x"),At.X);Frame->SetNumberField(TEXT("world_y"),At.Y);Frame->SetNumberField(TEXT("world_z"),At.Z);Frames.Add(MakeShared<FJsonValueObject>(Frame));
            UE_LOG(LogTemp,Display,TEXT("FLIGHT CHECK %s: %s (%d particles, %s)"),*Name,Visible?TEXT("PASS"):TEXT("FAIL"),Particles,*At.ToString());
            FScreenshotRequest::RequestScreenshot(Dir/(Name+TEXT(".png")),true,false);++Sample;return;
        }
        if(Sample==3&&Time>Times[Group][2]+.08f) {
            Started=false;if(++Group==3) {
                auto R=MakeShared<FJsonObject>();R->SetBoolField(TEXT("passed"),FlightPassed);R->SetArrayField(TEXT("checks"),Frames);
                FString JSON;auto W=TJsonWriterFactory<>::Create(&JSON);FJsonSerializer::Serialize(R,W);FFileHelper::SaveStringToFile(JSON,*(Dir/TEXT("NativeFlightChecks.json")));
                FPlatformMisc::RequestExitWithStatus(false,Passed&&FlightPassed?0:1);
            }
        }
        return;
    }
    auto VisibleLights=[&](){int32 N=0;for(auto L:CombatLights)N+=L->IsVisible();return N;};
    auto VisibleVolumes=[&](){int32 N=0;for(auto V:CombatVolumes)N+=V->IsVisible();return N;};
    if(Shot==-1) {
        check(FParse::Value(FCommandLine::Get(),TEXT("SiegeVerificationDir="),Dir)&&FPaths::ConvertRelativePathToFull(Dir).StartsWith(TEXT("F:/")));
        IFileManager::Get().MakeDirectory(*Dir,true);TArray<TSharedPtr<FJsonValue>> Checks;
        auto Check=[&](const TCHAR* Name,bool OK){auto C=MakeShared<FJsonObject>();C->SetStringField(TEXT("name"),Name);C->SetBoolField(TEXT("passed"),OK);Checks.Add(MakeShared<FJsonValueObject>(C));Passed&=OK;UE_LOG(LogTemp,Display,TEXT("LIGHT CHECK %s: %s"),Name,OK?TEXT("PASS"):TEXT("FAIL"));};
        Reset();Gold=100000;Build(4,5);SpawnHorde(5);const FVector P=Pads[4].Position;
        const FVector2f Primary(P.X+650,P.Y+300);
        for(int32 I=0;I<5;++I){Orcs[I].Position=Primary+FVector2f(I==0?0:I==1?-70:I==2?-110:I==3?-50:-450,I*12);Orcs[I].Health=10000;Orcs[I].Kind=I==3?2:0;}
        // A lethal primary must not prevent the secondary branches or damage.
        Orcs[0].Health=30;UpdateTowers(.1f);
        int32 Branches=0;for(const auto& E:Effects)if(E.Kind==4&&FVector::DistSquared(E.A,EnemyLocation(Orcs[0]))<1)++Branches;
        Check(TEXT("red laser kills primary and damages both nearby ground targets exactly once"),!Orcs[0].Alive&&Orcs[1].Health==9900&&Orcs[2].Health==9900);
        Check(TEXT("red laser excludes airborne and out of radius targets"),Orcs[3].Health==10000&&Orcs[4].Health==10000);
        Check(TEXT("each secondary hit has a beam starting at the primary impact"),Branches==2);
        const int32 SecondaryId=Orcs[1].Id;Orcs[1].Position.X+=20;UpdateWeaponFX(0);bool Followed=false;
        for(const auto& E:Effects)if(E.Kind==4&&E.TargetId==SecondaryId)Followed=FVector::DistSquared(E.B,EnemyLocation(Orcs[1]))<1;
        Check(TEXT("branch endpoints follow stable victim IDs"),Followed);
        Reset();const FVector A=WorldAt(2100,0,170),B=WorldAt(3000,350,40);
        Effects.Add({A,B,.4f,.8f,1,0,0,300});Effects.Add({A,B,1.8f,2.2f,12,0,0,.8f});UpdateWeaponFX(0);
        Check(TEXT("artillery has no solid core mesh and no billboard light cards"),ProjectileCores->GetInstanceCount()==0&&WeaponFX->GetInstanceCount()==0&&CombatSmoke->GetInstanceCount()==0);
        Check(TEXT("artillery uses the three authored emitters of the native M5 projectile"),M5Artillery&&M5Artillery->Emitters.Num()==3&&NativeParticlesUsed.Num()==1&&NativeParticles.ContainsByPredicate([&](auto C){return C->IsVisible()&&C->Template==M5Artillery;}));
        Check(TEXT("artillery has three local surface lights and persistent volumetric smoke"),VisibleLights()==3&&VisibleVolumes()>0);
        bool Physical=true;float MaxRadius=0;
        for(auto L:CombatLights)if(L->IsVisible()){Physical&=L->IntensityUnits==ELightUnits::Lumens&&L->bUseInverseSquaredFalloff&&!L->CastShadows&&L->VolumetricScatteringIntensity>0;MaxRadius=FMath::Max(MaxRadius,L->AttenuationRadius);}
        Check(TEXT("shell light is local with a maximum terrain radius of 240cm"),Physical&&MaxRadius==240);
        UpdateWeaponFX(.42f);
        Check(TEXT("smoke remains a real volume after shell impact"),!Effects.ContainsByPredicate([](const FSiegeEffect& E){return E.Kind==1;})&&VisibleVolumes()>0);
        UpdateWeaponFX(3);Check(TEXT("expired effects release native particles lights and smoke"),Effects.IsEmpty()&&NativeParticlesUsed.IsEmpty()&&ProjectileCores->GetInstanceCount()==0&&VisibleLights()==0&&VisibleVolumes()==0);
        for(int32 I=0;I<100;++I)Effects.Add({A+FVector(I*3,0,0),B,.4f,.8f,1});UpdateWeaponFX(0);
        Check(TEXT("one hundred shells keep the native effect pool below 48 and light pool below 64"),ProjectileCores->GetInstanceCount()==0&&NativeParticles.Num()<=48&&NativeParticlesUsed.Num()==48&&CombatLights.Num()<=64&&VisibleLights()==64&&CombatVolumes.Num()<=64);
        Reset();Effects.Add({A,B,.28f,.28f,13});UpdateWeaponFX(0);bool BeamEndpoints=false;
        for(int32 I:NativeParticlesUsed){auto* C=NativeParticles[I].Get();if(C->Template!=M5Lightning)continue;FVector From,To;C->CustomTimeDilation=1;AdvanceNativeWeapon(*C,.05f);BeamEndpoints=C->GetBeamSourcePoint(0,0,From)&&C->GetBeamTargetPoint(0,0,To)&&FVector::DistSquared(From,A)<1&&FVector::DistSquared(To,B)<1&&C->GetNumActiveParticles()>0;UE_LOG(LogTemp,Display,TEXT("Native beam after pool reuse: particles %d, source %s, target %s"),C->GetNumActiveParticles(),*From.ToString(),*To.ToString());}
        Check(TEXT("electric beam retains source target and active particles after reusing artillery pool slots"),BeamEndpoints&&NativeParticles.Num()<=48);
        bool OriginalPreset=M5Lightning==LoadObject<UParticleSystem>(nullptr,TEXT("/Game/M5VFXRPG2/Projectile/Beam_Proj/Proj_00_B_S_Lightning.Proj_00_B_S_Lightning"));
        for(auto* Template:{M5Lightning.Get(),M5LightningMuzzle.Get(),M5LightningImpact.Get(),M5LightningEnd.Get()})OriginalPreset&=NativeParticles.ContainsByPredicate([&](auto C){return C->Template==Template&&C->IsVisible();});
        Check(TEXT("Beam_00 uses its four original pack systems without editing the beam asset"),OriginalPreset&&NativeParticlesUsed.Num()==4);
        for(int32 I:NativeParticlesUsed) {
            auto* C=NativeParticles[I].Get();if(C->Template!=M5Lightning)continue;const float Age=C->EmitterInstances[0]->SecondsSinceCreation;DesignPhoto=false;
            Paused=true;FinishNativeWeapons();AdvanceNativeWeapon(*C,.5f);
            Check(TEXT("manual pause preserves the projectile's native particle state"),C->CustomTimeDilation==0&&C->EmitterInstances[0]->SecondsSinceCreation==Age&&C->GetNumActiveParticles()>0);
            Paused=false;MenuOpen=true;FinishNativeWeapons();AdvanceNativeWeapon(*C,.5f);
            Check(TEXT("escape menu freezes native particles as well as gameplay"),C->CustomTimeDilation==0&&C->EmitterInstances[0]->SecondsSinceCreation==Age&&C->GetNumActiveParticles()>0);
            MenuOpen=false;Speed=2;FinishNativeWeapons();AdvanceNativeWeapon(*C,.05f);
            const float WorldDt=GetWorld()->GetDeltaSeconds(),ExpectedRate=2*FMath::Min(WorldDt,.05f)/FMath::Max(WorldDt,.0001f);
            Check(TEXT("resuming restores native particles at the game clock and selected speed"),FMath::IsNearlyEqual(C->CustomTimeDilation,ExpectedRate)&&C->EmitterInstances[0]->SecondsSinceCreation>Age);
        }
        Reset();Effects.Add({A,B,.2f,.3f,2});UpdateWeaponFX(0);
        Check(TEXT("laser has continuous sampled real lighting and a bright ground impact"),VisibleLights()>=5&&CombatLights.ContainsByPredicate([&](auto L){return L->IsVisible()&&L->Intensity>=2500&&FVector::DistSquared(L->GetComponentLocation(),B+FVector(0,0,20))<1;}));
        Reset();StartTankSpriteWave();for(auto& O:Orcs)O.Position.X+=2300;UpdateCrowd();FTransform Before,After;
        TankSprites->GetInstanceTransform(0,Before);const float View=TankSprites->PerInstanceSMCustomData[0];
        UpdateCrowd();Check(TEXT("stopped sprite tanks preserve their atlas view"),TankSprites->PerInstanceSMCustomData[0]==View);
        Orcs[0].Position.X+=9;UpdateCrowd();TankSprites->GetInstanceTransform(0,After);
        Check(TEXT("moving tank keeps its fixed atlas image"),TankSprites->PerInstanceSMCustomData[0]==View&&After.GetLocation().X>Before.GetLocation().X);
        // Reconstruct the authored lowest tread point in world space.
        const auto& Rows=SiegeTankArt::ContactRow;bool Grounded=true;
        for(int32 I=0;I<Orcs.Num();++I){FTransform T;TankSprites->GetInstanceTransform(I,T);const int32 Frame=FMath::RoundToInt(TankSprites->PerInstanceSMCustomData[I]);const FVector Foot=T.GetLocation()-Camera->GetUpVector()*((Rows[Frame]/512-.5f)*280);Grounded&=Foot.Z>=Height(Orcs[I].Position.X,Orcs[I].Position.Y)+3.9f;}
        Check(TEXT("each sprite view anchors the lowest tread above sampled terrain"),Grounded);
        VerifyCombat(Check);
        auto R=MakeShared<FJsonObject>();R->SetBoolField(TEXT("passed"),Passed);R->SetArrayField(TEXT("checks"),Checks);FString JSON;auto W=TJsonWriterFactory<>::Create(&JSON);FJsonSerializer::Serialize(R,W);FFileHelper::SaveStringToFile(JSON,*(Dir/TEXT("WeaponLightingChecks.json")));
        Shot=FParse::Param(FCommandLine::Get(),TEXT("SiegeNativeOnly"))?14:0;
    }
    const TCHAR* Names[]={TEXT("ArtilleryLightOn"),TEXT("ArtilleryLightOff"),TEXT("ArtillerySide"),TEXT("SmokeAfterImpact"),TEXT("GiantLightOn"),TEXT("GiantLightOff"),TEXT("RedBranches"),TEXT("TracksPhase0"),TEXT("TracksPhase1"),TEXT("TankGrounding"),TEXT("FortressLightOn"),TEXT("FortressLightOff"),TEXT("SmokeOnly"),TEXT("SmokeDisabled"),TEXT("ElectricTower"),TEXT("NewTracerTower"),TEXT("OriginalGuardianTower"),TEXT("BulletComparison")};
    if(Now-Last<1.3)return;
    if(Captured){Captured=false;++Shot;if(Shot>=UE_ARRAY_COUNT(Names))return;}
    else if(Last>0){FScreenshotRequest::RequestScreenshot(Dir/(FString(Names[Shot])+TEXT(".png")),true,false);Captured=true;Last=Now;return;}
    Reset();Gold=100000;Paused=true;DesignPhoto=true;const FVector P=WorldAt(2400,0,0);
    const FVector Focus=P+FVector(420,190,120);FVector Eye=Focus+FVector(900,-1500,1250);
    if(Shot<=3||Shot==12||Shot==13) {
        const FVector A=P+FVector(0,0,165),B=WorldAt(3250,350,40);
        Effects.Add({A,B,.33f,.8f,1,0,0,300});Effects.Add({A,B,1.73f,2.2f,12,0,0,.8f});
        if(Shot==2)Eye=Focus+FVector(-1300,700,780);
        if(Shot==3||Shot==12||Shot==13)UpdateWeaponFX(.75f);
        if(Shot==12||Shot==13)Effects.RemoveAll([](const FSiegeEffect& E){return E.Kind!=12;});
    } else if(Shot==4||Shot==5||Shot==10||Shot==11) {
        const int32 Kind=Shot>=10?3:2;Effects.Add({P+FVector(-200,-120,160),WorldAt(3200,350,40),.2f,.3f,Kind});
    } else if(Shot==6) {
        Build(4,5);SpawnHorde(5);const FVector Pad=Pads[4].Position;
        for(int32 I=0;I<5;++I){Orcs[I].Kind=0;Orcs[I].Health=10000;Orcs[I].Position=FVector2f(Pad.X+650-I*45,Pad.Y+300+(I%2?100:-100));}
        UpdateTowers(.1f);const FVector Target=Pad+FVector(360,190,70);Eye=Target+FVector(750,-1100,1050);Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    } else if(Shot>=14) {
        const int32 Kind=Shot==14?6:Shot==15?7:0;Build(4,Kind);Selected=4;SpawnHorde(1);const FVector Pad=Pads[4].Position;
        Orcs[0].Kind=0;Orcs[0].Position=FVector2f(Pad.X+850,Pad.Y+450);Orcs[0].Health=10000;
        UpdateTowers(.1f);for(auto& E:Effects)if(E.Kind==14||E.Kind==0)E.Life=E.MaxLife*.45f;
        if(Shot==17){Build(5,7);Pads[4].Cooldown=0;Pads[5].Cooldown=0;UpdateTowers(.01f);for(auto& E:Effects)if(E.Kind==14||E.Kind==0)E.Life=E.MaxLife*.45f;}
        const FVector Target=Pad+FVector(430,220,80);Eye=Target+FVector(950,-1300,1150);Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    } else {
        StartTankSpriteWave();Paused=true;for(auto& O:Orcs)O.Position.X+=2350;
        Eye=P+FVector(700,1100,900);if(Shot==9)Eye=P+FVector(300,1300,680);
        Camera->SetWorldLocationAndRotation(Eye,(P-Eye).Rotation());
    }
    if(Shot!=6&&Shot<14&&!(Shot>=7&&Shot<=9))Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());
    NoticeTime=0;UpdateCrowd();UpdateWeaponFX(0);
    // Sample the original moving ribbon before freezing each comparison shot.
    // Native components keep their authored particle simulation in gameplay.
    for(int32 I:NativeParticlesUsed){auto* C=NativeParticles[I].Get();const FVector End=C->GetComponentLocation();const FVector Direction=C->GetForwardVector();C->CustomTimeDilation=1;C->ResetParticles(true);C->ActivateSystem(true);
        for(int32 S=0;S<18;++S){if(C->Template==M5Artillery)C->SetWorldLocation(End-Direction*(17-S)*12);else for(const auto& E:Effects)if(E.VisualId==NativeParticleIds[I])for(int32 J=0;J<M5Lightning->Emitters.Num();++J){C->SetBeamSourcePoint(J,E.A,0);C->SetBeamTargetPoint(J,E.B,0);C->SetBeamEndPoint(J,E.B);}AdvanceNativeWeapon(*C,.02f);}C->SetWorldLocation(End);C->CustomTimeDilation=0;}
    if(Shot==1||Shot==5||Shot==11)for(auto L:CombatLights)L->SetVisibility(false);
    if(Shot==13)for(auto V:CombatVolumes)V->SetVisibility(false);
    Last=Now;
}
