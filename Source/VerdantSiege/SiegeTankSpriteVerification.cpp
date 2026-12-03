#include "SiegeWorld.h"
#include "SiegeTankSpriteLayout.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/PlayerController.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/LocalFogVolumeComponent.h"
#include "Components/SpotLightComponent.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealClient.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif

void ASiegeGameMode::ReviewTankSprites() {
#if WITH_EDITOR
    if(GShaderCompilingManager&&GShaderCompilingManager->IsCompiling())return;
#endif
    static int32 Shot=-1;static double Last=0;static bool Captured=false,Passed=true;
    static FString Dir;
    static TArray<TSharedPtr<FJsonValue>> FrameLayouts;
    const double Now=FPlatformTime::Seconds();
    if(Shot==-1) {
        check(FParse::Value(FCommandLine::Get(),TEXT("SiegeVerificationDir="),Dir)&&FPaths::ConvertRelativePathToFull(Dir).StartsWith(TEXT("F:/")));
        IFileManager::Get().MakeDirectory(*Dir,true);TArray<TSharedPtr<FJsonValue>> Checks;
        auto Check=[&](const TCHAR* Name,bool OK){auto C=MakeShared<FJsonObject>();C->SetStringField(TEXT("name"),Name);C->SetBoolField(TEXT("passed"),OK);Checks.Add(MakeShared<FJsonValueObject>(C));Passed&=OK;UE_LOG(LogTemp,Display,TEXT("TANK VFX CHECK %s: %s"),Name,OK?TEXT("PASS"):TEXT("FAIL"));};
        auto TrafficOK=[&](){
            bool OK=true;
            for(int32 I=0;I<Orcs.Num();++I)if(Orcs[I].Alive&&IsTank(Orcs[I].Kind)) {
                const auto& O=Orcs[I];OK&=!O.Position.ContainsNaN()&&!O.Velocity.ContainsNaN()&&O.Velocity.Y==0&&FMath::Abs(O.Position.Y-(O.TankLane-1)*185)<.01f;
                for(int32 J=I+1;J<Orcs.Num();++J)if(Orcs[J].Alive&&IsTank(Orcs[J].Kind)&&Orcs[J].TankLane==O.TankLane)
                    OK&=FMath::Abs(Orcs[J].Position.X-O.Position.X)>=TankGap-.02f;
            }
            return OK;
        };
        Reset();StartTankSpriteWave();
        Check(TEXT("extra wave adds twelve sprites without consuming a normal wave"),Alive==12&&Wave==0&&TankSpriteWave&&TankSprites->GetInstanceCount()==12&&TankBodies->GetInstanceCount()==0);
        Check(TEXT("spawn queues have real gaps between tanks"),TrafficOK());
        const FTransform SavedCamera=Camera->GetComponentTransform();
        const FVector Target=WorldAt(-480,0,45),Eye=Target+FVector(850,850,2100);
        Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());UpdateCrowd();
        UpdateWeaponFX(0);int32 White=0,Red=0;
        for(auto L:HeadlightLights)White+=L->IsVisible()&&L->GetLightColor().Equals(FLinearColor::White,.01f)&&L->IntensityUnits==ELightUnits::Lumens;
        for(auto L:TankTailLights)Red+=L->IsVisible()&&L->GetLightColor().R>.95f&&L->GetLightColor().G<.02f&&L->IntensityUnits==ELightUnits::Lumens;
        Check(TEXT("all twelve visible sprite tanks have paired white headlights and share eight red tail lights"),White==24&&Red==8);
        Camera->SetWorldTransform(SavedCamera);
        Check(TEXT("tank sprites use only a view index and no running gear phase"),TankSprites->NumCustomDataFloats==1);
        for(int32 Step=0;Step<600;++Step)Simulate(1.f/60);
        Check(TEXT("tanks accelerate and keep straight parallel lanes and gaps for ten seconds"),TrafficOK()&&Orcs[0].Velocity.X>90&&Orcs[0].Velocity.X<=96.01f);
        Orcs[0].Position.X=1000;Orcs[0].Velocity=FVector2f::ZeroVector;Orcs[3].Position.X=640;Orcs[3].Velocity=FVector2f(96,0);
        Simulate(.025f);
        Check(TEXT("following tank brakes without entering the leader hull or bumper gap"),Orcs[3].Velocity.X<1&&Orcs[0].Position.X-Orcs[3].Position.X>=TankGap-.01f);
        const float HP=Orcs[0].Health;Damage(0,20,3);Check(TEXT("sprite tank cannot be damaged by anti air"),Orcs[0].Health==HP);
        Damage(0,20,2);Check(TEXT("sprite tank remains a target for ground weapons"),Orcs[0].Health==HP-20);
        FString SaveDir;
        if(FParse::Value(FCommandLine::Get(),TEXT("SiegeSaveDir="),SaveDir)&&!IFileManager::Get().FileExists(*SaveSlotPath(3))) {
            const bool Saved=SaveSlot(3);Reset();const bool Loaded=LoadSlot(3);
            Check(TEXT("save load preserves the extra wave sprite type and traffic lanes"),Saved&&Loaded&&TankSpriteWave&&Orcs.Num()==12&&Orcs[0].Kind==3&&Orcs[0].TankLane==0&&TankSprites->GetInstanceCount()==12);
            IFileManager::Get().Delete(*SaveSlotPath(3));
        }
        Reset();Gold=10000;Build(4,1);SpawnHorde(1);Orcs[0].Position=FVector2f(Pads[4].Position.X+800,Pads[4].Position.Y+450);Orcs[0].Health=10000;
        UpdateTowers(.11f);float Flight=0;
        for(const auto& E:Effects)if(E.Kind==1)Flight=E.MaxLife;
        Check(TEXT("artillery spawns a separate persistent smoke wake"),Flight>0&&Effects.ContainsByPredicate([](const FSiegeEffect& E){return E.Kind==12;}));
        UpdateWeaponFX(Flight+.02f);
        Check(TEXT("black smoke survives the shell impact with bounded real volumes"),!Effects.ContainsByPredicate([](const FSiegeEffect& E){return E.Kind==1;})&&Effects.ContainsByPredicate([](const FSiegeEffect& E){return E.Kind==12;})&&CombatVolumes.ContainsByPredicate([](auto V){return V->IsVisible();})&&CombatVolumes.Num()<=64);
        UpdateWeaponFX(1.5f);Check(TEXT("artillery smoke expires and releases every volume"),Effects.IsEmpty()&&!CombatVolumes.ContainsByPredicate([](auto V){return V->IsVisible();}));
        auto R=MakeShared<FJsonObject>();R->SetBoolField(TEXT("passed"),Passed);R->SetArrayField(TEXT("checks"),Checks);FString JSON;auto W=TJsonWriterFactory<>::Create(&JSON);FJsonSerializer::Serialize(R,W);FFileHelper::SaveStringToFile(JSON,*(Dir/TEXT("TankSprites-Artillery-Checks.json")));
        Shot=0;
    }
    const TCHAR* Names[]={TEXT("TankSprites"),TEXT("TankSpritesOverview"),TEXT("GuardianRestored"),TEXT("BattleshipShell"),TEXT("SmokeAfterImpact")};
    constexpr int32 TotalShots=17;
    auto ShotName=[&](){if(Shot<5)return FString(Names[Shot]);if(Shot<13)return FString::Printf(TEXT("AtlasView%d"),Shot-5);return FString(Shot<15?(Shot==13?TEXT("WhiteLightsOn"):TEXT("WhiteLightsOff")):(Shot==15?TEXT("RedLightsOn"):TEXT("RedLightsOff")));};
    // Record after the camera manager has settled, immediately before capture.
    auto RecordLayout=[&](){
        if(Shot<5)return;
        FTransform T;TankSprites->GetInstanceTransform(0,T);FVector2D TopLeft,BottomRight;
        auto* PC=GetWorld()->GetFirstPlayerController();
        PC->ProjectWorldLocationToScreen(T.GetLocation()-Camera->GetRightVector()*140+Camera->GetUpVector()*140,TopLeft);
        PC->ProjectWorldLocationToScreen(T.GetLocation()+Camera->GetRightVector()*140-Camera->GetUpVector()*140,BottomRight);
        auto L=MakeShared<FJsonObject>();L->SetStringField(TEXT("name"),ShotName());L->SetNumberField(TEXT("view"),TankSprites->PerInstanceSMCustomData[0]);
        L->SetNumberField(TEXT("left"),TopLeft.X);L->SetNumberField(TEXT("top"),TopLeft.Y);L->SetNumberField(TEXT("right"),BottomRight.X);L->SetNumberField(TEXT("bottom"),BottomRight.Y);
        FrameLayouts.Add(MakeShared<FJsonValueObject>(L));
    };
    if(Now-Last<1.2)return;
    if(Captured){Captured=false;++Shot;if(Shot>=TotalShots){auto R=MakeShared<FJsonObject>();R->SetArrayField(TEXT("frames"),FrameLayouts);FString JSON;auto W=TJsonWriterFactory<>::Create(&JSON);FJsonSerializer::Serialize(R,W);FFileHelper::SaveStringToFile(JSON,*(Dir/TEXT("TankFrameLayout.json")));FPlatformMisc::RequestExitWithStatus(false,Passed?0:1);return;}}
    else if(Last>0){RecordLayout();FScreenshotRequest::RequestScreenshot(Dir/(ShotName()+TEXT(".png")),true,false);Captured=true;Last=Now;return;}
    Reset();Gold=100000;Paused=true;
    if(Shot<2) {
        StartTankSpriteWave();Paused=true;
        for(auto& O:Orcs)O.Position.X+=2300;
        const FVector Target=WorldAt(2100,0,20),Eye=Shot==0?Target+FVector(1000,1500,1300):FVector(3150,4000,5700);
        Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    } else if(Shot<5) {
        const int32 Kind=Shot==2?0:1;Build(4,Kind);Selected=4;SpawnHorde(1);
        const FVector P=Pads[4].Position;Orcs[0].Position=FVector2f(P.X+1000,P.Y+650);Orcs[0].Health=10000;
        UpdateTowers(.11f);float Flight=0;
        for(auto& E:Effects)if(E.Kind==Kind){Flight=E.MaxLife;E.Life=E.MaxLife*.35f;}
        for(auto& E:Effects)if(E.Kind==12)E.Life=E.MaxLife-Flight*.65f;
        if(Shot==4)UpdateWeaponFX(Flight*.35f+.05f);
        const FVector Target=P+FVector(500,320,140),Eye=Target+FVector(1000,-1400,1400);Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    } else {
        StartTankSpriteWave();Paused=true;DesignPhoto=true;Orcs.SetNum(1);Alive=1;Orcs[0].Position=FVector2f(2450,0);Orcs[0].Velocity=FVector2f::ZeroVector;
        const int32 View=Shot<13?Shot-5:Shot<15?2:6;
        const double Angle=View*PI/4;
        const FVector Target=WorldAt(2450,0,65);
        const FVector Eye=Target+FVector(FMath::Sin(Angle)*490,FMath::Cos(Angle)*490,570);
        Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    }
    NoticeTime=0;UpdateCrowd();UpdateWeaponFX(0);
    if(Shot>=5) {
        if(Shot<13)TankSprites->SetCustomDataValue(0,0,Shot-5,true);
        if(Shot==14||Shot==16){for(auto L:HeadlightLights)L->SetVisibility(false);for(auto L:TankTailLights)L->SetVisibility(false);}
    }
    Last=Now;
}
