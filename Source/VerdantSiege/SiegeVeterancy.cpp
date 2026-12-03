#include "SiegeWorld.h"
#include "SiegeSaveGame.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Particles/ParticleSystem.h"
#include "Particles/ParticleSystemComponent.h"
#include "Kismet/GameplayStatics.h"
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
    Reset();Gold=100000;Build(0,6);Build(1,6);SpawnHorde(24);
    auto& P=Pads[0];bool Stages=true;
    Damage(0,1,6,P.TowerId);Check(TEXT("nonlethal damage grants no experience"),P.Experience==0);
    for(int32 I=0;I<24;++I) {
        Damage(I,10000,6,P.TowerId);Damage(I,10000,6,P.TowerId);
        Stages&=P.Experience==FMath::Min(I+1,VeteranKills)&&VeteranBars(P)==(I+1>=20?0:(I+1)/5)&&IsVeteran(P)==(I+1>=20);
    }
    Check(TEXT("three gold bars at 5 10 15 kills then one star at 20 with no duplicate credit"),Stages);
    Check(TEXT("only the turret that killed earns experience"),Pads[1].Experience==0);
    Upgrade(0);Check(TEXT("paid upgrades preserve the veteran rank and multiply upgraded damage by 1.30"),IsVeteran(P)&&FMath::IsNearlyEqual(TowerDamage(P),TowerDamage(6,2)*1.3f));

    bool AllKills=true,AllDamage=true;
    for(int32 Kind=0;Kind<TowerTypes;++Kind) {
        Reset();Gold=100000;Build(0,Kind);SpawnHorde(3);
        const FVector At=Pads[0].Position;
        for(int32 I=0;I<3;++I){Orcs[I].Position=FVector2f(At.X+400+I*18,At.Y);Orcs[I].Kind=I;Orcs[I].Health=1;}
        UpdateTowers(.11f);UpdateWeaponFX(4);
        AllKills&=Pads[0].Experience==(Kind==1||Kind==5?2:1);
        Reset();Gold=100000;Build(0,Kind);for(int32 T=1;T<MaxTowerLevel;++T)Upgrade(0);
        Pads[0].Experience=VeteranKills;SpawnHorde(1);Orcs[0].Kind=Kind==3?2:0;
        Orcs[0].Position=FVector2f(Pads[0].Position.X+400,Pads[0].Position.Y);Orcs[0].Health=10000;
        UpdateTowers(.11f);UpdateWeaponFX(4);
        AllDamage&=FMath::IsNearlyEqual(10000-Orcs[0].Health,TowerDamage(Kind,4)*1.3f,.002f);
    }
    Check(TEXT("all eight turrets credit real hits including delayed bullets missiles and splash kills"),AllKills);
    Check(TEXT("all eight veteran turrets deliver exactly 30 percent extra damage at tier four"),AllDamage);

    Reset();Gold=100000;Build(0,1);SpawnHorde(2);
    for(auto& O:Orcs){O.Position=FVector2f(Pads[0].Position.X+400,Pads[0].Position.Y);O.Health=1;}
    UpdateTowers(.11f);const int32 OldId=Pads[0].TowerId;Sell(0);Build(0,1);UpdateWeaponFX(4);
    Check(TEXT("a sold turret projectile still hits but never credits a replacement turret"),Kills==2&&Pads[0].Experience==0&&Pads[0].TowerId!=OldId);
    Reset();Gold=100000;Build(0,7);Pads[0].Experience=19;SpawnHorde(2);
    for(int32 I=0;I<2;++I){Orcs[I].Position=FVector2f(Pads[0].Position.X+400+I*18,Pads[0].Position.Y);Orcs[I].Health=10000;}
    UpdateTowers(.11f);Damage(0,10000,7,Pads[0].TowerId);UpdateWeaponFX(4);
    Check(TEXT("projectiles retain their launch damage when the turret becomes veteran in flight"),IsVeteran(Pads[0])&&FMath::IsNearlyEqual(Orcs[1].Health,9982.f));
    Pads[0].Cooldown=0;UpdateTowers(.11f);UpdateWeaponFX(4);
    Check(TEXT("the next projectile receives the veteran damage bonus"),FMath::IsNearlyEqual(Orcs[1].Health,9982.f-18*1.3f,.002f));

    Reset();Gold=100000;Build(0,6);Pads[0].Experience=20;SpawnHorde(1);
    Orcs[0].Position=FVector2f(Pads[0].Position.X+500,Pads[0].Position.Y);Orcs[0].Health=10000;
    UpdateTowers(.11f);UpdateWeaponFX(0);
    const TCHAR* Paths[]={TEXT("/Game/M5VFXRPG2/Projectile/Beam_Proj/Proj_00_B_S_Lightning1"),TEXT("/Game/M5VFXRPG2/Projectile/MuzzleFlash/MF_00_B_S_Lightning1"),TEXT("/Game/M5VFXRPG2/Projectile/Impact/IMP_B_S_00_Lightning1"),TEXT("/Game/M5VFXRPG2/Projectile/Impact/IMP_B_S_00_End1")};
    bool Original=true,Visible=true;int32 PresetRole=0;
    for(auto* Template:{M5VeteranLightning.Get(),M5VeteranMuzzle.Get(),M5VeteranImpact.Get(),M5VeteranEnd.Get()}) {
        const FString Package=Paths[PresetRole++],ObjectPath=Package+TEXT(".")+FPaths::GetCleanFilename(Package);
        Original&=Template==LoadObject<UParticleSystem>(nullptr,*ObjectPath);
        bool Found=false;
        for(int32 I:NativeParticlesUsed)if(NativeParticles[I]->Template==Template){auto* C=NativeParticles[I].Get();C->CustomTimeDilation=1;AdvanceNativeWeapon(*C,.05f);Found|=C->IsVisible()&&C->GetNumActiveParticles()>0;}
        Visible&=Found;
    }
    Check(TEXT("veteran electric uses all four original orange Beam_01 systems without a new tower type"),Original&&TowerTypes==8&&Effects.ContainsByPredicate([](const FSiegeEffect& E){return E.Kind==13&&E.VeteranBeam;}));
    Check(TEXT("orange main beam muzzle impact and end actually emit visible particles"),Visible);
    bool OrangeLight=false;for(auto L:CombatLights)if(L->IsVisible()){const auto C=L->GetLightColor();OrangeLight|=C.R>C.G*2&&C.G>C.B;}
    Check(TEXT("orange beam also illuminates the ground orange"),OrangeLight);

    FString SaveDir;
    if(FParse::Value(FCommandLine::Get(),TEXT("SiegeSaveDir="),SaveDir)&&!IFileManager::Get().FileExists(*SaveSlotPath(3))) {
        Build(1,2);Pads[1].Experience=15;const int32 FiringTower=Pads[0].TowerId;
        const bool Saved=SaveSlot(3);Reset();const bool Loaded=LoadSlot(3);
        Check(TEXT("save load preserves star three bars damage bonus orange beam and shot owner"),Saved&&Loaded&&IsVeteran(Pads[0])&&VeteranBars(Pads[1])==3&&Pads[0].TowerId==FiringTower&&NextTowerId>FiringTower&&Effects.ContainsByPredicate([&](const FSiegeEffect& E){return E.Kind==13&&E.VeteranBeam&&E.SourceTowerId==FiringTower;}));
        Pads[0].Cooldown=0;UpdateTowers(.01f);Check(TEXT("veteran remains orange after loading and firing again"),Effects.Last().Kind==13&&Effects.Last().VeteranBeam);
        Sell(0);Build(0,6);Check(TEXT("selling and rebuilding resets rank"),Pads[0].Experience==0&&!IsVeteran(Pads[0])&&Pads[0].TowerId!=FiringTower);
        // Version-2 snapshots migrate without requiring identity/progress.
        auto* Legacy=NewObject<USiegeSaveGame>();Legacy->Version=2;
        Legacy->CameraFocus=CameraFocus;Legacy->CameraOrbit=CameraOrbit;Legacy->CameraZoom=CameraZoom;
        Legacy->Pads.SetNum(Pads.Num());Legacy->Pads[0].Kind=6;
        TArray<uint8> Bytes;bool LegacyWritten=UGameplayStatics::SaveGameToMemory(Legacy,Bytes);
        if(LegacyWritten){uint8 Digest[16];FMD5 Hash;Hash.Update(Bytes.GetData(),Bytes.Num());Hash.Final(Digest);Bytes.Append(Digest,16);LegacyWritten=FFileHelper::SaveArrayToFile(Bytes,*SaveSlotPath(3));}
        Check(TEXT("version two saves migrate to fresh turret identities with zero experience"),LegacyWritten&&LoadSlot(3)&&Pads[0].Kind==6&&Pads[0].Experience==0&&Pads[0].TowerId>0&&NextTowerId>Pads[0].TowerId);
        IFileManager::Get().Delete(*SaveSlotPath(3));
    }
    Reset();Check(TEXT("new match clears all veteran progress"),NextTowerId==1&&!Pads.ContainsByPredicate([](const FSiegePad& Pad){return Pad.Experience!=0||Pad.TowerId!=0;}));
}

void ASiegeGameMode::ReviewVeterancy() {
#if WITH_EDITOR
    if(GShaderCompilingManager&&GShaderCompilingManager->IsCompiling()){for(auto C:NativeParticles)C->CustomTimeDilation=0;return;}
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
    if(Shot==6){if(Now-Last>1)FPlatformMisc::RequestExitWithStatus(false,Passed?0:1);return;}
    if(Now-Last<1.2)return;
    if(Captured){Captured=false;++Shot;if(Shot==6){Last=Now;return;}}
    else if(Last>0){FScreenshotRequest::RequestScreenshot(Dir/(FString(Names[Shot])+TEXT(".png")),true,false);Captured=true;Last=Now;return;}
    Reset();Gold=100000;DesignPhoto=Shot!=5;Build(4,6);Pads[4].Experience=FMath::Min(Shot*5,20);SpawnHorde(1);
    const FVector P=Pads[4].Position,Target=P+FVector(430,220,80),Eye=Target+FVector(950,-1300,1150);
    Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    Orcs[0].Position=FVector2f(P.X+850,P.Y+450);Orcs[0].Health=10000;UpdateCrowd();UpdateTowers(.11f);UpdateWeaponFX(0);
    for(int32 I:NativeParticlesUsed){auto* C=NativeParticles[I].Get();C->CustomTimeDilation=1;for(int32 Step=0;Step<10;++Step)AdvanceNativeWeapon(*C,.02f);C->CustomTimeDilation=0;}
    Paused=true;Selected=Shot==5?4:-1;NoticeTime=0;Last=Now;
}
