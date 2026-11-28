#include "SiegeWorld.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformMisc.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealClient.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Camera/CameraComponent.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif

void ASiegeGameMode::Verify() {
#if WITH_EDITOR
    if(GShaderCompilingManager&&GShaderCompilingManager->IsCompiling())return;
#endif
    if(!IconsReady)return;
    static int32 Stage=0;static double Start=0,Last=0;static bool All=true;static int32 CollisionFailures=0;
    static TArray<TSharedPtr<FJsonValue>> Checks;
    auto Check=[&](const TCHAR* Name,bool OK){
        auto O=MakeShared<FJsonObject>();O->SetStringField(TEXT("name"),Name);O->SetBoolField(TEXT("passed"),OK);Checks.Add(MakeShared<FJsonValueObject>(O));All&=OK;
        UE_LOG(LogTemp,Display,TEXT("SIEGE CHECK %s: %s"),Name,OK?TEXT("PASS"):TEXT("FAIL"));
    };
    double Now=FPlatformTime::Seconds();
    if(Stage==0) {
        if(FParse::Param(FCommandLine::Get(),TEXT("SiegeReview"))) {
            Reset();Gold=1500;Wave=3;const int32 DemoPads[]={1,3,5,10,12,14};for(int32 I=0;I<6;++I)Build(DemoPads[I],I%3);
            SpawnHorde(140,true);NoticeTime=0;Stage=4;Start=Now;return;
        }
        Reset();Gold=5000;
        int32 Disconnected=0;
        for(int32 I=0;I<Blocked.Num();++I)if(!Blocked[I]&&Distance[I]==MAX_int32)++Disconnected;
        Check(TEXT("all walkable cells reach exit"),Disconnected==0);
        Check(TEXT("exactly 18 terrace foundations"),Pads.Num()==18);
        Check(TEXT("build all three tower types"),Build(1,0)&&Build(4,1)&&Build(13,2));
        Check(TEXT("reject occupied and invalid foundations"),!Build(1,0)&&!Build(-1,0)&&!Build(0,7));
        Gold=0;Check(TEXT("reject unaffordable build"),!Build(2,0));Gold=5000;
        Upgrade(1);Upgrade(1);int32 Before=Gold;Upgrade(1);Check(TEXT("upgrade capped at level 3"),Pads[1].Level==3&&Gold==Before);
        Sell(1);Check(TEXT("sell clears foundation and returns investment fraction"),Pads[1].Kind==-1&&Gold==Before+294);
        Build(1,0);StartWave();Check(TEXT("first wave starts once"),Wave==1&&WaveRemaining==188);
        int32 Remaining=WaveRemaining;StartWave();Check(TEXT("reject simultaneous wave"),Wave==1&&WaveRemaining==Remaining);
        WaveRemaining=0;Stress=true;SpawnHorde(1200,true);
        float HP=Orcs[0].Health;int32 K=Kills;Damage(0,HP+1,0);Check(TEXT("kill applies reward and creates corpse"),Kills==K+1&&Corpses->GetInstanceCount()==1);
        UpdateCrowd();Check(TEXT("CPU GPU index counts agree after swap removal"),Orcs.Num()==Crowd->GetInstanceCount());
        Stage=1;Start=Now;return;
    }
    if(Stage==1&&Now-Start>7) {
        Check(TEXT("towers damage moving horde"),Kills>1);
        Reset();Stress=true;Lives=1000000;Gold=99999;SpawnHorde(8000,true);
        for(auto& O:Orcs)O.Health=1000000;
        for(int32 I=0;I<Pads.Num();++I)Build(I,I%3);
        Check(TEXT("8000 simultaneous visible orcs"),Alive==8000&&Crowd->GetInstanceCount()==8000);
        Start=Now;Last=Now;Samples.Reset();Stage=2;return;
    }
    if(Stage==2) {
        if(Now-Start>2)Samples.Add((Now-Last)*1000);Last=Now;
        if(Now-Start>4 && Now-Start<4.1f) {
            for(auto& O:Orcs)if(O.Alive&&!Walkable(O.Position.X,O.Position.Y,17))++CollisionFailures;
        }
        if(Now-Start>11) {
            Check(TEXT("orcs stay outside rocks and cliffs"),CollisionFailures==0);
            Check(TEXT("horde stays alive and indices synchronized"),Alive==8000&&Orcs.Num()==Crowd->GetInstanceCount());
            int32 Moving=0;for(auto& O:Orcs)if(O.Velocity.Size()>5)++Moving;
            Check(TEXT("horde continues moving around obstacles"),Moving>7200);
            FString Dir=FPaths::ProjectDir()/TEXT(".task/verification");IFileManager::Get().MakeDirectory(*Dir,true);
            FScreenshotRequest::RequestScreenshot(Dir/TEXT("Horde.png"),true,false);Stage=3;Start=Now;return;
        }
    }
    if(Stage==3&&Now-Start>1) {
        Samples.Sort();double Mean=0;for(float T:Samples)Mean+=T;Mean/=FMath::Max(1,Samples.Num());
        auto Report=MakeShared<FJsonObject>();Report->SetBoolField(TEXT("passed"),All);Report->SetArrayField(TEXT("checks"),Checks);
        Report->SetNumberField(TEXT("simultaneous_orcs"),8000);Report->SetNumberField(TEXT("sample_frames"),Samples.Num());
        Report->SetNumberField(TEXT("active_towers"),Pads.Num());
        TArray<int32> Histogram;Histogram.Init(0,10);float MinX=10000,MaxX=-10000;
        for(const auto& O:Orcs){MinX=FMath::Min(MinX,O.Position.X);MaxX=FMath::Max(MaxX,O.Position.X);++Histogram[FMath::Clamp(int32(O.Position.X/480),0,9)];}
        TArray<TSharedPtr<FJsonValue>> Bins;for(int32 N:Histogram)Bins.Add(MakeShared<FJsonValueNumber>(N));
        Report->SetArrayField(TEXT("orc_x_histogram"),Bins);Report->SetNumberField(TEXT("min_orc_x"),MinX);Report->SetNumberField(TEXT("max_orc_x"),MaxX);Report->SetNumberField(TEXT("simulation_time"),GameTime);
        Report->SetNumberField(TEXT("mean_frame_ms"),Mean);Report->SetNumberField(TEXT("mean_fps"),1000/FMath::Max(.1f,Mean));
        Report->SetNumberField(TEXT("p95_frame_ms"),Samples.IsEmpty()?0:Samples[FMath::Min(Samples.Num()-1,FMath::FloorToInt(Samples.Num()*.95f))]);
        Report->SetNumberField(TEXT("last_simulation_step_ms"),SimMilliseconds);Report->SetNumberField(TEXT("collision_failures"),CollisionFailures);
        Report->SetStringField(TEXT("cpu"),FPlatformMisc::GetCPUBrand());Report->SetStringField(TEXT("gpu"),FPlatformMisc::GetPrimaryGPUBrand());
        FString Json;auto Writer=TJsonWriterFactory<>::Create(&Json);FJsonSerializer::Serialize(Report,Writer);
        FString Dir=FPaths::ProjectDir()/TEXT("Verification");IFileManager::Get().MakeDirectory(*Dir,true);FFileHelper::SaveStringToFile(Json,*(Dir/TEXT("Latest.json")));
        UE_LOG(LogTemp,Display,TEXT("SIEGE VERIFY %s: 8000 orcs, %.1f FPS, sim %.3f ms"),All?TEXT("PASS"):TEXT("FAIL"),1000/FMath::Max(.1f,Mean),SimMilliseconds);
        Reset();Gold=1500;Wave=3;
        const int32 DemoPads[]={1,3,5,10,12,14};
        for(int32 I=0;I<6;++I)Build(DemoPads[I],I%3);
        SpawnHorde(140,true);NoticeTime=0;Stage=4;Start=Now;return;
    }
    if(Stage==4&&Now-Start>1.5) {
        FString Dir=FPaths::ProjectDir()/TEXT(".task/verification");
        FScreenshotRequest::RequestScreenshot(Dir/TEXT("Map.png"),true,false);Stage=5;Start=Now;return;
    }
    if(Stage==5&&Now-Start>1) {
        PreviewTooltip=1;FScreenshotRequest::RequestScreenshot(FPaths::ProjectDir()/TEXT(".task/verification/BuildMenu.png"),true,false);Stage=6;Start=Now;return;
    }
    if(Stage==6&&Now-Start>1) {
        if(FParse::Param(FCommandLine::Get(),TEXT("SiegeReview"))){
            DesignPhoto=true;Paused=true;PreviewTooltip=-1;FVector Eye(2900,2230,2600),Target(2400,0,60);Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Target-Eye).Rotation());Stage=7;Start=Now;return;
        }
        FPlatformMisc::RequestExitWithStatus(false,All?0:1);
    }
    if(Stage==7&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(FPaths::ProjectDir()/TEXT(".task/verification/TerrainDetail.png"),true,false);Stage=8;Start=Now;return;}
    if(Stage==8&&Now-Start>.8){FVector Eye(1950,-2400,2600),Target(2400,0,60);Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Target-Eye).Rotation());Stage=9;Start=Now;return;}
    if(Stage==9&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(FPaths::ProjectDir()/TEXT(".task/verification/TerrainReverse.png"),true,false);Stage=10;Start=Now;return;}
    if(Stage==10&&Now-Start>.8)FPlatformMisc::RequestExitWithStatus(false,0);
}
