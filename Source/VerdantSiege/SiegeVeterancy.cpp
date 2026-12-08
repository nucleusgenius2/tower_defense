#include "SiegeWorld.h"
#include "SiegeSaveGame.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Particles/ParticleSystem.h"
#include "Particles/ParticleSystemComponent.h"
#include "ParticleEmitterInstances.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/SecureHash.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealClient.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif

void ASiegeGameMode::VerifyVeterancy(TFunctionRef<void(const TCHAR*,bool)> Check) {
    Reset();Gold=100000;Build(0,TeslaTower);Build(1,TeslaTower);SpawnHorde(24);
    auto& P=Pads[0];bool Stages=true;
    bool RankAnimation=true;
    Damage(0,1,6,P.TowerId);Check(TEXT("nonlethal damage grants no experience"),P.Experience==0);
    for(int32 I=0;I<24;++I) {
        P.RankAnimationStart=-1.0;
        Damage(I,10000,6,P.TowerId);
        const bool Promoted=I+1<=VeteranKills&&(I+1)%KillsPerBar==0;
        RankAnimation&=(P.RankAnimationStart>=0)==Promoted;
        P.RankAnimationStart=-1.0;
        Damage(I,10000,6,P.TowerId);
        RankAnimation&=P.RankAnimationStart<0&&Pads[1].RankAnimationStart<0;
        Stages&=P.Experience==FMath::Min(I+1,VeteranKills)&&VeteranBars(P)==(I+1>=20?0:(I+1)/5)&&IsVeteran(P)==(I+1>=20);
    }
    Check(TEXT("three gold bars at 5 10 15 kills then one star at 20 with no duplicate credit"),Stages);
    Check(TEXT("each earned rank starts one chevron on the promoted turret"),RankAnimation);
    Check(TEXT("only the turret that killed earns experience"),Pads[1].Experience==0);
    auto UsesMaterial=[](const FSiegePad& Pad,const UMaterialInterface* Material) {
        return Pad.Parts.Num()==3 && !Pad.Parts.ContainsByPredicate([Material](const UStaticMeshComponent* Part){
            return Part->GetMaterial(0)!=Material;
        });
    };
    Check(TEXT("promotion applies the orange Tesla material only to the veteran"),
        UsesMaterial(P,VeteranTowerMaterials[0])&&UsesMaterial(Pads[1],TowerMaterials[TeslaTower][0]));
    Upgrade(0);Check(TEXT("paid upgrades preserve the veteran rank and multiply upgraded damage by 1.30"),IsVeteran(P)&&FMath::IsNearlyEqual(TowerDamage(P),TowerDamage(TeslaTower,2)*1.3f));
    Check(TEXT("rebuilding an upgraded veteran preserves its orange accents at the new tier"),
        UsesMaterial(P,VeteranTowerMaterials[1]));

    bool AllKills=true,AllDamage=true;
    for(int32 Kind=0;Kind<TowerTypes;++Kind) {
        Reset();Gold=100000;Build(0,Kind);SpawnHorde(3);
        const FVector At=Pads[0].Position;
        for(int32 I=0;I<3;++I){Orcs[I].Position=FVector2f(At.X+400+I*18,At.Y);Orcs[I].Kind=I;Orcs[I].Health=1;}
        // Keep every target inside the intended splash when verifying kill attribution.
        if(Kind==1||Kind==PulseTower)Pads[0].ArtilleryOffset=FVector2f::ZeroVector;
        FireVerificationTowers(.11f);UpdateWeaponFX(4);
        const int32 ExpectedKills=TowerSpec(Kind).Splash>0||Kind==FlamethrowerTower?2:1;
        AllKills&=Pads[0].Experience==ExpectedKills;
        Reset();Gold=100000;Build(0,Kind);for(int32 T=1;T<MaxTowerLevel;++T)Upgrade(0);
        Pads[0].Experience=VeteranKills;SpawnHorde(1);Orcs[0].Kind=Kind==3?2:0;
        Orcs[0].Position=FVector2f(Pads[0].Position.X+400,Pads[0].Position.Y);Orcs[0].Health=2000;
        if(Kind==1||Kind==PulseTower)Pads[0].ArtilleryOffset=FVector2f::ZeroVector;
        FireVerificationTowers(.11f);UpdateWeaponFX(4);
        const float BaseHit=TowerDamage(Kind,4)*(Kind==SiegeLaserTower?1.2f:1.f);
        AllDamage&=FMath::IsNearlyEqual(2000-Orcs[0].Health,BaseHit*1.3f,.002f);
    }
    Check(TEXT("all turrets credit real hits including delayed bullets missiles and area kills"),AllKills);
    Check(TEXT("all veteran turrets deliver exactly 30 percent extra damage at tier four"),AllDamage);

    FString LaserSaveDir;
    const bool TestLaserSave=FParse::Value(FCommandLine::Get(),TEXT("SiegeSaveDir="),LaserSaveDir)&&!IFileManager::Get().FileExists(*SaveSlotPath(4));
    bool LaserDelay=true,LaserRetarget=true,LaserPulses=true,LaserSave=true;
    for(bool bVeteran:{false,true}) {
        Reset();Gold=100000;Build(0,FortressTower);SpawnHorde(4);
        Pads[0].Experience=bVeteran?VeteranKills:0;
        CreateTower(0);
        const FVector At=Pads[0].Position;
        const float PulseDamage=TowerDamage(Pads[0])/LaserPulseCount;
        const FVector2f TargetPositions[]={
            FVector2f(At.X+900,At.Y),FVector2f(At.X+650,At.Y),
            FVector2f(At.X+750,At.Y),FVector2f(At.X+950,At.Y+TowerRange(FortressTower)+50)
        };
        for(int32 I=0;I<4;++I){Orcs[I].Position=TargetPositions[I];Orcs[I].Kind=I==2?1:0;Orcs[I].Health=1000.f;}
        Orcs[0].Health=PulseDamage*.5f;
        const int32 NextId=Orcs[1].Id;
        const int32 TankId=Orcs[2].Id;
        UpdateTowers(.11f);UpdateWeaponFX(.25f);
        LaserDelay&=Orcs[0].Alive&&Orcs[0].Health==PulseDamage*.5f;
        if(TestLaserSave) {
            const bool Saved=SaveSlot(4);
            LaserSave&=Saved&&LoadSlot(4);
            if(Saved)IFileManager::Get().Delete(*SaveSlotPath(4));
        }
        UpdateWeaponFX(.25f);
        LaserRetarget&=Kills==1&&Pads[0].Experience==(bVeteran?VeteranKills:1)&&Effects.ContainsByPredicate([&](const FSiegeEffect& E){
            return E.IsSustainedLaser()&&E.Kind==(bVeteran?FSiegeEffect::VioletLaserBeam:FSiegeEffect::BlueLaserBeam)&&E.TargetId==NextId&&E.Life==3.5f;
        });
        UpdateCrowd();UpdateWeaponFX(.25f);
        const auto* Next=Orcs.FindByPredicate([&](const FSiegeOrc& O){return O.Id==NextId;});
        LaserPulses&=Next&&Next->Health==1000.f;
        UpdateWeaponFX(.25f);
        LaserPulses&=Next&&FMath::IsNearlyEqual(Next->Health,1000.f-PulseDamage,.002f);
        UpdateWeaponFX(3.f);
        const auto* Tank=Orcs.FindByPredicate([&](const FSiegeOrc& O){return O.Id==TankId;});
        LaserPulses&=Next&&FMath::IsNearlyEqual(Next->Health,1000.f-7*PulseDamage,.002f)&&Tank&&Tank->Health==1000.f&&
            !Effects.ContainsByPredicate([](const FSiegeEffect& E){return E.IsSustainedLaser();});
        UpdateWeaponFX(FSiegeEffect::LaserImpactLifetime);
        LaserPulses&=Effects.IsEmpty();
    }
    Check(TEXT("sustained lasers wait half a second before doing damage"),LaserDelay);
    Check(TEXT("sustained lasers retarget in-range infantry immediately and credit the original tower"),LaserRetarget);
    Check(TEXT("sustained laser pulses stay on half-second boundaries and end after four seconds"),LaserPulses);
    if(TestLaserSave)Check(TEXT("sustained lasers resume their pulse timing and infantry retargeting after loading"),LaserSave&&LaserDelay&&LaserRetarget&&LaserPulses);

    Reset();Gold=100000;Build(0,FortressTower);Upgrade(0);SpawnHorde(2);
    auto& Fortress=Pads[0];
    Fortress.Experience=VeteranKills-1;
    auto* Head=Fortress.Head;
    auto* BaseMaterial=Fortress.Parts[0]->GetMaterial(0);
    auto* BarrelMaterial=Fortress.Barrel->GetMaterial(0);
    Orcs[0].Health=1.f;
    Orcs[0].Position=FVector2f(Fortress.Position.X+600,Fortress.Position.Y);
    Orcs[1].Position=FVector2f(Fortress.Position.X+500,Fortress.Position.Y);
    const int32 RetargetId=Orcs[1].Id;
    UpdateTowers(.11f);UpdateWeaponFX(0);
    const int32 AccentSlot=Fortress.Barrel->GetMaterialIndex(TEXT("FortressAccent"));
    const bool BlueBeforePromotion=AccentSlot>0&&Fortress.Barrel->GetMaterial(AccentSlot)==TowerMaterials[FortressTower][0]&&
        Effects.ContainsByPredicate([](const FSiegeEffect& E){return E.Kind==FSiegeEffect::BlueLaserBeam&&E.IsSustainedLaser();});
    UpdateWeaponFX(LaserPulseInterval);
    Check(TEXT("the twentieth kill switches the ongoing Fortress beam and only the upper insert to violet"),
        BlueBeforePromotion&&IsVeteran(Fortress)&&Fortress.Level==2&&Fortress.Head==Head&&Head->GetMaterial(0)==BaseMaterial&&
        Fortress.Parts[0]->GetMaterial(0)==BaseMaterial&&Fortress.Barrel->GetMaterial(0)==BarrelMaterial&&
        Fortress.Barrel->GetMaterial(AccentSlot)==VeteranFortressMaterial&&
        Effects.ContainsByPredicate([&](const FSiegeEffect& E){return E.Kind==FSiegeEffect::VioletLaserBeam&&E.IsSustainedLaser()&&E.TargetId==RetargetId;}));

    Reset();Gold=100000;Build(0,1);SpawnHorde(2);
    for(auto& O:Orcs){O.Position=FVector2f(Pads[0].Position.X+400,Pads[0].Position.Y);O.Health=1;}
    Pads[0].ArtilleryOffset=FVector2f::ZeroVector;
    FireVerificationTowers(.11f);const int32 OldId=Pads[0].TowerId;Sell(0);Build(0,1);UpdateWeaponFX(4);
    Check(TEXT("a sold turret projectile still hits but never credits a replacement turret"),Kills==2&&Pads[0].Experience==0&&Pads[0].TowerId!=OldId);
    Reset();Gold=100000;Build(0,TracerTower);Pads[0].Experience=19;SpawnHorde(2);
    for(int32 I=0;I<2;++I){Orcs[I].Position=FVector2f(Pads[0].Position.X+400+I*18,Pads[0].Position.Y);Orcs[I].Health=10000;}
    UpdateTowers(.11f);Damage(0,10000,7,Pads[0].TowerId);UpdateWeaponFX(4);
    Check(TEXT("projectiles retain their launch damage when the turret becomes veteran in flight"),IsVeteran(Pads[0])&&FMath::IsNearlyEqual(Orcs[1].Health,9982.f));
    Pads[0].Cooldown=0;UpdateTowers(.11f);UpdateWeaponFX(4);
    Check(TEXT("the next projectile receives the veteran damage bonus"),FMath::IsNearlyEqual(Orcs[1].Health,9982.f-18*1.3f,.002f));

    Reset();Gold=100000;Build(0,TeslaTower);Pads[0].Experience=20;SpawnHorde(1);
    Orcs[0].Position=FVector2f(Pads[0].Position.X+500,Pads[0].Position.Y);Orcs[0].Health=10000;
    UpdateTowers(.11f);UpdateWeaponFX(0);
    Check(TEXT("veteran electric selects the orange beam within the electric tower type"),Effects.ContainsByPredicate([](const FSiegeEffect& E){return E.Kind==13&&E.VeteranBeam;}));
    const auto& ImpactData=LaserImpactFX->PerInstanceSMCustomData;
    bool Original=NativeParticlesUsed.Num()==2&&WeaponFX->GetInstanceCount()==0&&
        LaserImpactFX->GetInstanceCount()==1&&ImpactData.IsValidIndex(2)&&ImpactData[0]==16.f&&ImpactData[1]==1.f;
    for(auto* Template:{M5VeteranLightning.Get(),M5VeteranMuzzle.Get()}) {
        Original&=NativeParticles.ContainsByPredicate([&](auto C){return C->Template==Template&&C->IsVisible();});
    }
    Check(TEXT("the veteran shot combines the orange beam and muzzle with an orange atlas impact"),Original);
    Check(TEXT("only the first orange muzzle emitter spawns particles"),NativeParticles.ContainsByPredicate([&](auto C){
        if(C->Template!=M5VeteranMuzzle||!C->IsVisible()||C->EmitterInstances.IsEmpty()) return false;
        C->ForceAsyncWorkCompletion(UParticleSystemComponent::STALL);
        const auto* First=C->EmitterInstances[0];
        for(int32 Index=1;Index<C->EmitterInstances.Num();++Index) {
            const auto* Emitter=C->EmitterInstances[Index];
            if(Emitter&&(Emitter->ActiveParticles!=0||!Emitter->bHaltSpawningExternal)) return false;
        }
        return First&&First->ActiveParticles>0;
    }));
    Pads[0].Cooldown=0;UpdateTowers(.11f);UpdateWeaponFX(0);
    const int32 MainBeams=NativeParticles.FilterByPredicate([&](auto C){return C->Template==M5VeteranLightning&&C->IsVisible();}).Num();
    Check(TEXT("a new shot replaces the same tower's previous main beam"),
        Effects.FilterByPredicate([](const FSiegeEffect& E){return E.Kind==13;}).Num()==1&&MainBeams==1);
    bool OrangeLight=false;for(auto L:CombatLights)if(L->IsVisible()){const auto C=L->GetLightColor();OrangeLight|=C.R>C.G*2&&C.G>C.B;}
    Check(TEXT("orange beam also illuminates the ground orange"),OrangeLight);

    FString SaveDir;
    if(FParse::Value(FCommandLine::Get(),TEXT("SiegeSaveDir="),SaveDir)&&!IFileManager::Get().FileExists(*SaveSlotPath(3))) {
        Build(1,2);Pads[1].Experience=15;const int32 FiringTower=Pads[0].TowerId;
        const bool Saved=SaveSlot(3);Reset();const bool Loaded=LoadSlot(3);
        Check(TEXT("save load preserves star three bars damage bonus orange beam and shot owner"),Saved&&Loaded&&IsVeteran(Pads[0])&&VeteranBars(Pads[1])==3&&Pads[0].TowerId==FiringTower&&NextTowerId>FiringTower&&Effects.ContainsByPredicate([&](const FSiegeEffect& E){return E.Kind==13&&E.VeteranBeam&&E.SourceTowerId==FiringTower;}));
        Pads[0].Cooldown=0;UpdateTowers(.01f);UpdateWeaponFX(0);
        bool HasOrangeImpact=false;
        for(int32 I=0;I+2<ImpactData.Num();I+=3)
            HasOrangeImpact|=ImpactData[I]==16.f&&ImpactData[I+1]==1.f;
        Check(TEXT("veteran remains orange after loading and firing again"),
            Effects.ContainsByPredicate([&](const FSiegeEffect& E){return E.Kind==13&&E.VeteranBeam&&E.SourceTowerId==FiringTower;})&&
            HasOrangeImpact);
        Sell(0);Build(0,TeslaTower);Check(TEXT("selling and rebuilding resets rank"),Pads[0].Experience==0&&!IsVeteran(Pads[0])&&Pads[0].TowerId!=FiringTower);
        // Version-2 snapshots migrate without requiring identity/progress.
        auto* Legacy=NewObject<USiegeSaveGame>();Legacy->Version=2;
        Legacy->CameraFocus=CameraFocus;Legacy->CameraOrbit=CameraOrbit;Legacy->CameraZoom=CameraZoom;
        Legacy->Pads.SetNum(Pads.Num());Legacy->Pads[0].Kind=6;
        Legacy->Pads[1].Kind=2;
        Legacy->Pads[2].Kind=4;
        Legacy->Pads[2].Level=3;
        Legacy->Pads[3].Kind=8;
        TArray<uint8> Bytes;bool LegacyWritten=UGameplayStatics::SaveGameToMemory(Legacy,Bytes);
        if(LegacyWritten){uint8 Digest[16];FMD5 Hash;Hash.Update(Bytes.GetData(),Bytes.Num());Hash.Final(Digest);Bytes.Append(Digest,16);LegacyWritten=FFileHelper::SaveArrayToFile(Bytes,*SaveSlotPath(3));}
        const bool LegacyLoaded=LegacyWritten&&LoadSlot(3);
        Check(TEXT("version two saves migrate to fresh turret identities with zero experience"),LegacyLoaded&&Pads[0].Kind==TeslaTower&&Pads[0].Experience==0&&Pads[0].TowerId>0&&NextTowerId>Pads[0].TowerId);
        Check(TEXT("both old laser entries migrate to Fortress and preserve upgrade levels"),LegacyLoaded&&
            Pads[1].Kind==FortressTower&&Pads[1].Level==1&&Pads[2].Kind==FortressTower&&Pads[2].Level==3&&Pads[3].Kind==FlamethrowerTower);
        IFileManager::Get().Delete(*SaveSlotPath(3));
    }
    Pads[0].RankAnimationStart=GetWorld()->GetRealTimeSeconds();
    Reset();Check(TEXT("new match clears all veteran progress and the chevron"),NextTowerId==1&&!Pads.ContainsByPredicate([](const FSiegePad& Pad){return Pad.Experience!=0||Pad.TowerId!=0||Pad.RankAnimationStart>=0;}));
}

void ASiegeGameMode::ReviewVeterancy() {
#if WITH_EDITOR
    if(GShaderCompilingManager&&GShaderCompilingManager->IsCompiling())return;
#endif
    static int32 Shot=-1;static double Last=0;static bool Captured=false,Passed=true;static FString Dir;
    const double Now=FPlatformTime::Seconds();
    if(Shot==-1) {
        check(FParse::Value(FCommandLine::Get(),TEXT("SiegeVerificationDir="),Dir)&&FPaths::ConvertRelativePathToFull(Dir).StartsWith(TEXT("F:/")));
        IFileManager::Get().MakeDirectory(*Dir,true);TArray<TSharedPtr<FJsonValue>> Checks;
        auto Check=[&](const TCHAR* Name,bool OK){auto C=MakeShared<FJsonObject>();C->SetStringField(TEXT("name"),Name);C->SetBoolField(TEXT("passed"),OK);Checks.Add(MakeShared<FJsonValueObject>(C));Passed&=OK;UE_LOG(LogTemp,Display,TEXT("VETERAN CHECK %s: %s"),Name,OK?TEXT("PASS"):TEXT("FAIL"));};
        VerifyCombat(Check);
        auto R=MakeShared<FJsonObject>();R->SetBoolField(TEXT("passed"),Passed);R->SetArrayField(TEXT("checks"),Checks);FString JSON;auto W=TJsonWriterFactory<>::Create(&JSON);FJsonSerializer::Serialize(R,W);FFileHelper::SaveStringToFile(JSON,*(Dir/TEXT("VeteranChecks.json")));Shot=0;
    }
    const TCHAR* Names[]={TEXT("RecruitBlue"),TEXT("OneGoldBar"),TEXT("TwoGoldBars"),TEXT("ThreeGoldBars"),TEXT("VeteranOrange"),TEXT("VeteranHUD")};
    if(Shot>=8) {
        static int32 Phase=0;
        if(Shot==10) {
            if(Now-Last>1)FPlatformMisc::RequestExitWithStatus(false,Passed?0:1);
            return;
        }
        const double Delays[]={.6,.6,.27,.95};
        if(Now-Last<Delays[Phase])return;
        if(Phase==0) {
            FApp::SetUseFixedTimeStep(false);
            Reset();Gold=100000;DesignPhoto=true;Paused=true;
            Build(3,0);Build(4,TeslaTower);
            Pads[3].Experience=KillsPerBar-1;
            Pads[4].Experience=VeteranKills;
            CreateTower(4);
            for(int32 I:{3,4})Pads[I].Head->SetWorldRotation(FRotator(0,18,0));
            const FVector Target=(Pads[3].Position+Pads[4].Position)*.5+FVector(0,0,100);
            const FVector Offset=FVector(1100,-2000,1950).GetSafeNormal()*(Shot==8?3600.f:9200.f);
            Camera->SetWorldLocationAndRotation(Target+Offset,(-Offset).Rotation());
            NoticeTime=0;
        } else {
            if(Phase==1){SpawnHorde(1);Damage(0,10000,0,Pads[3].TowerId);}
            // PNG encoding can take longer than the interval between samples at 4K.
            if(Phase==2)Pads[3].RankAnimationStart=GetWorld()->GetRealTimeSeconds()-.27;
            const TCHAR* Suffixes[]={TEXT(""),TEXT("Rising"),TEXT("Done")};
            const FString FrameName=FString::Printf(TEXT("RankBadges%s%s.png"),Shot==8?TEXT("Near"):TEXT("Far"),Suffixes[Phase-1]);
            FScreenshotRequest::RequestScreenshot(Dir/FrameName,true,false);
        }
        if(++Phase==UE_ARRAY_COUNT(Delays)){Phase=0;++Shot;}
        Last=Now;return;
    }
    if(Shot>=6) {
        static int32 Frame=INDEX_NONE;
        constexpr float FrameStep=.04f;
        if(Frame==INDEX_NONE) {
            FApp::SetUseFixedTimeStep(true);FApp::SetFixedDeltaTime(FrameStep);
            Reset();Gold=100000;DesignPhoto=true;Build(4,TeslaTower);
            auto& Pad=Pads[4];Pad.Level=MaxTowerLevel;Pad.Experience=Shot==7?VeteranKills:0;CreateTower(4);
            SpawnHorde(1);auto& Tank=Orcs[0];Tank.Kind=1;Tank.Health=100000;
            const FVector Offset=FVector(850,450,0).GetSafeNormal()*(TowerRange(6,Pad.Level)-25);
            Tank.Position=FVector2f(Pad.Position.X+Offset.X,Pad.Position.Y+Offset.Y);
            const FVector Aim=(Pad.Position+EnemyLocation(Tank))*.5,Eye=Aim+FVector(1350,-1800,1675);
            Camera->SetWorldLocationAndRotation(Eye,(Aim-Eye).Rotation());
            NoticeTime=0;UpdateCrowd();UpdateWeaponFX(0);Frame=0;Last=Now;return;
        }
        if(Frame==0) {
            if(Now-Last<.6)return;
            FireVerificationTowers(.11f);
            check(Effects.ContainsByPredicate([&](const FSiegeEffect& E){return E.Kind==13&&E.VeteranBeam==(Shot==7);}));
        }
        UpdateWeaponFX(Frame==0?0.f:FrameStep);
        if(Frame==0) {
            const auto* Effect=Effects.FindByPredicate([](const FSiegeEffect& E){return E.Kind==13;});
            check(Effect);
            const auto* Beam=NativeParticles[NativeParticleIds.Find(Effect->VisualId)].Get();
            for(int32 I=0;I<Beam->Template->Emitters.Num();++I) {
                auto* Material=Cast<UMaterialInstanceDynamic>(Beam->GetMaterial(I));
                float ArchiveRepeat=0;
                check(Material&&Material->Parent->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("TileX")),ArchiveRepeat));
                const float WorldRepeat=ArchiveRepeat*float(FVector::Dist(Effect->A,Effect->B)/950.0);
                check(ArchiveRepeat>0&&FMath::IsNearlyEqual(Material->K2_GetScalarParameterValue(TEXT("TileX")),WorldRepeat));
                check(Material->K2_GetScalarParameterValue(TEXT("TileY"))==1.f);
            }
        }
        const TCHAR* Color=Shot==6?TEXT("FarBlue"):TEXT("FarOrange");
        FScreenshotRequest::RequestScreenshot(Dir/FString::Printf(TEXT("%s-%02d.png"),Color,Frame),true,false);
        if(++Frame==27){++Shot;Frame=INDEX_NONE;Last=Now;}
        return;
    }
    if(Now-Last<1.2)return;
    if(Captured){Captured=false;++Shot;if(Shot==6){Last=Now;return;}}
    else if(Last>0){FScreenshotRequest::RequestScreenshot(Dir/(FString(Names[Shot])+TEXT(".png")),true,false);Captured=true;Last=Now;return;}
    Reset();Gold=100000;DesignPhoto=Shot!=5;Build(4,TeslaTower);Pads[4].Experience=FMath::Min(Shot*5,20);CreateTower(4);SpawnHorde(1);
    const FVector P=Pads[4].Position,Target=P+FVector(430,220,80),Eye=Target+FVector(950,-1300,1150);
    Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    Orcs[0].Position=FVector2f(P.X+850,P.Y+450);Orcs[0].Health=10000;UpdateCrowd();FireVerificationTowers(.11f);UpdateWeaponFX(0);
    for(int32 I:NativeParticlesUsed){auto* C=NativeParticles[I].Get();C->CustomTimeDilation=1;for(int32 Step=0;Step<10;++Step)AdvanceNativeWeapon(*C,.02f);C->CustomTimeDilation=0;}
    Paused=true;Selected=Shot==5?4:-1;NoticeTime=0;Last=Now;
}
