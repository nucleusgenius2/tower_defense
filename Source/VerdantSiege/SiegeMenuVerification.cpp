#include "SiegeWorld.h"
#include "SiegeHUDStyle.h"
#include "Camera/CameraComponent.h"
#include "Components/AudioComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "UnrealClient.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"

void ASiegeGameMode::VerifyMissionSelection() {
    static int32 Stage=IsRockyDesert()?14:0;
    static double Deadline=0;
    static bool Passed=true;
    const double Now=FPlatformTime::Seconds();
    auto Check=[&](const TCHAR* Name,bool Result) {
        Passed&=Result;
        UE_LOG(LogTemp,Display,TEXT("MISSION CHECK %s: %s"),Name,Result?TEXT("PASS"):TEXT("FAIL"));
    };
    auto Advance=[&] { ++Stage;Deadline=Now+120.0; };
    auto Screenshot=[&](const TCHAR* Name) {
        FString Directory;
        FParse::Value(FCommandLine::Get(),TEXT("SiegeVerificationDir="),Directory);
        Directory=FPaths::ConvertRelativePathToFull(Directory);
        FPaths::NormalizeFilename(Directory);
        if(!Directory.StartsWith(TEXT("F:/"),ESearchCase::IgnoreCase))return;
        IFileManager::Get().MakeDirectory(*Directory,true);
        FScreenshotRequest::RequestScreenshot(Directory/Name,true,false);
    };
    auto Click=[&](float X,float FromCenterY) {
        int32 Width=0,Height=0;
        GetWorld()->GetFirstPlayerController()->GetViewportSize(Width,Height);
        const float Scale=Width/1600.f;
        PreviewPointer=FVector2D(X*Scale,Height*.5+FromCenterY*Scale);
        PreviewClick=true;
    };
    if(Deadline>0&&Now>Deadline) {
        Check(TEXT("map travel and save restore complete"),false);
        FPlatformMisc::RequestExitWithStatus(false,1);
        return;
    }
    if(Stage==0) {
        Check(TEXT("startup opens the main menu without loading any mission"),
            ChooseMissionAtStartup&&MenuOpen&&MenuScreen==MainMenu&&Pads.IsEmpty()&&TerrainTiles.IsEmpty()&&Orcs.IsEmpty());
        Screenshot(TEXT("MainMenu.png"));
        Advance();
    } else if(Stage==1) {
        Click(397,-70);
        Advance();
    } else if(Stage==2) {
        Check(TEXT("campaign opens the mission selector before loading a map"),
            ChooseMissionAtStartup&&MenuScreen==MissionMenu&&Pads.IsEmpty());
        Click(397,-32);
        Advance();
    } else if(Stage==3) {
        Check(TEXT("selecting a mission updates its preview without starting it"),
            FrontEndMission==2&&ChooseMissionAtStartup&&!MissionTravelPending&&TerrainTiles.IsEmpty());
        Screenshot(TEXT("MissionSelection.png"));
        Advance();
    } else if(Stage==4) {
        Click(487,172);
        Advance();
    } else if(Stage==5&&IsSummerPass()) {
        VerifyCamera(Check);
        Check(TEXT("second mission walks a continuous corridor 30 percent longer"),[&] {
            for(float X=100.f;X<MissionLength()-50.f;X+=125.f) {
                if(RoadCenter(X)!=0.f||Distance[Cell(FVector2f(X,0.f))]==MAX_int32||
                    Distance[Cell(FVector2f(X,SummerAsphaltHalfWidth-100.f))]==MAX_int32||
                    Distance[Cell(FVector2f(X,100.f-SummerAsphaltHalfWidth))]==MAX_int32)return false;
            }
            return FMath::IsNearlyEqual(MissionLength(),6240.f);
        }());
        float FirstValleyMax=0.f;
        for(float X=0.f;X<=FirstMissionLength;X+=1.f)
            FirstValleyMax=FMath::Max(FirstValleyMax,Edge(X,-1)+Edge(X,1));
        Check(TEXT("the asphalt is twice as wide as the widest first-mission lowland section"),
            SummerAsphaltHalfWidth>=FirstValleyMax&&SummerAsphaltHalfWidth-FirstValleyMax<10.f);
        float MinimumShelfRise=MAX_flt;
        for(const FSiegePad& Pad:Pads) {
            const float X=Pad.Position.X;
            MinimumShelfRise=FMath::Min(MinimumShelfRise,Height(X,Pad.Position.Y)-Height(X,RoadCenter(X)));
        }
        Check(TEXT("all 18 foundations sit on terraces at least two metres above the road"),
            Pads.Num()==MissionPadCount&&MinimumShelfRise>=200.f);
        int32 Foundations=0;
        TInlineComponentArray<UProceduralMeshComponent*> Meshes(this);
        for(const auto* Mesh:Meshes)Foundations+=Mesh->ComponentHasTag(TEXT("ConcreteFoundation"))?1:0;
        Check(TEXT("six groups of concrete pads leave a gap in the middle"),
            Foundations==MissionPadCount&&Pads.Num()==MissionPadCount&&!Pads.ContainsByPredicate(
                [](const FSiegePad& Pad){return Pad.Position.X>2860.0&&Pad.Position.X<4750.0;}));
        StartWave();
        SpawnWaveUnits(.25f);
        const bool Spawned=!Orcs.IsEmpty();
        const float StartX=Spawned?Orcs[0].Position.X:0.f;
        for(int32 Step=0;Step<16;++Step)Simulate(.025f);
        Check(TEXT("wave can enter the second map"),Wave==1&&Spawned&&Orcs[0].Position.X>StartX&&Leaks==0);
        float NearY=MAX_flt,FarY=-MAX_flt;
        for(const FSiegeOrc& Unit:Orcs){NearY=FMath::Min(NearY,Unit.Position.Y);FarY=FMath::Max(FarY,Unit.Position.Y);}
        Check(TEXT("the first infantry rank spreads across twice the original width"),
            FMath::IsNearlyEqual(FarY-NearY,2.f*(InfantryColumns-1)*InfantrySpacing,.1f));
        VerifyRoadExit(Check);
        Screenshot(TEXT("SummerPass.png"));
        Advance();
    } else if(Stage==6) {
        Reset();
        Check(TEXT("tower builds on a second mission pad"),Build(4,TracerTower));
        Gold=437;
        Check(TEXT("second mission saves with a tower"),SaveSlot(3));
        ToggleMenu();
        Click(800,147);
        Advance();
    } else if(Stage==7) {
        Check(TEXT("leaving the battle asks for confirmation"),MenuScreen==LeaveMissionMenu&&!MissionTravelPending);
        Click(714,29);
        Advance();
    } else if(Stage==8&&ChooseMissionAtStartup) {
        Check(TEXT("return to the main menu unloads the battle"),MenuScreen==MainMenu&&Pads.IsEmpty()&&Orcs.IsEmpty());
        SelectMission(1);
        Advance();
    } else if(Stage==9&&!ChooseMissionAtStartup&&Mission==1) {
        VerifyCamera(Check);
        Check(TEXT("first mission starts fresh with its original corridor and 18 pads"),
            Gold==600&&Wave==0&&Pads.Num()==MissionPadCount&&MissionLength()==FirstMissionLength);
        VerifyRoadExit(Check);
        Check(TEXT("loading the second mission slot from the first starts travel"),LoadSlot(3)&&MissionTravelPending);
        Advance();
    } else if(Stage==10&&IsSummerPass()) {
        Check(TEXT("loading restores second mission, resources and tower"),Gold==437&&Pads[4].Kind==TracerTower);
        LeaveToFrontEnd();
        Advance();
    } else if(Stage==11&&ChooseMissionAtStartup) {
        OpenMissionMenu();
        Click(397,12);
        Advance();
    } else if(Stage==12&&ChooseMissionAtStartup) {
        Check(TEXT("third mission preview selects the desert before loading"),
            FrontEndMission==3&&MenuScreen==MissionMenu&&TerrainTiles.IsEmpty());
        Screenshot(TEXT("RockyDesertSelection.png"));
        Advance();
    } else if(Stage==13) {
        Click(487,172);
        Advance();
    } else if(Stage==14&&IsRockyDesert()) {
        VerifyCamera(Check);
        Check(TEXT("desert has two 10.725-metre roads at the same elevation"),[&] {
            if(!FMath::IsNearlyEqual(MissionLength(),FirstMissionLength*1.3f))return false;
            for(float X=100.f;X<MissionLength()-80.f;X+=100.f) {
                const float Near=RoadCenter(X,0),Far=RoadCenter(X,1);
                if(!FMath::IsNearlyEqual(Near-Far,2272.5f,31.f)||Walkable(X,(Near+Far)*.5f)||
                    FMath::Abs(Height(X,Near)-Height(X,Far))>7.f)return false;
                for(float Center:{Near,Far}) {
                    if(!Walkable(X,Center+536.f)||!Walkable(X,Center-536.f)||
                        Walkable(X,Center+537.f)||Walkable(X,Center-537.f))return false;
                    for(float Offset:{-480.f,0.f,480.f}) {
                        if(Distance[Cell(FVector2f(X,Center+Offset))]==MAX_int32)return false;
                    }
                }
            }
            return true;
        }());
        Check(TEXT("one continuous sandy ridge runs between the roads"),[&] {
            for(float X=100.f;X<MissionLength()-80.f;X+=28.f) {
                const float Mid=(RoadCenter(X,0)+RoadCenter(X,1))*.5f;
                const float Road=Height(X,RoadCenter(X,0));
                for(float Offset:{-270.f,0.f,270.f})
                    if(Height(X,Mid+Offset)-Road<90.f)return false;
            }
            return true;
        }());
        int32 PerRoute[2][2]{};
        bool NorthShelvesSupportPads=true;
        float NearestBetweenInnerRows=MAX_flt;
        for(const auto& Pad:Pads) {
            const float X=Pad.Position.X;
            const int32 Route=GroundRouteAt(X,Pad.Position.Y);
            const float Road=RoadCenter(X,Route);
            const bool Outer=(Pad.Position.Y-Road)*(Route==0?1.f:-1.f)>0.f;
            const float Clearance=FMath::Abs(Pad.Position.Y-Road)-DesertRoadHalfWidth-105.f;
            const float PadGround=Height(X,Pad.Position.Y);
            const float Rise=PadGround-Height(X,Road);
            const bool NorthShelf=Route==1&&Outer;
            if(Clearance>=140.f&&(NorthShelf?Rise>=70.f&&Rise<=100.f:Rise>=105.f))++PerRoute[Route][Outer?1:0];
            if(NorthShelf)for(float DX:{-101.f,101.f})for(float DY:{-101.f,101.f}) {
                NorthShelvesSupportPads&=FMath::IsNearlyEqual(PadGround,Height(X+DX,Pad.Position.Y+DY),2.f);
            }
            if(Outer||Route!=0)continue;
            for(const auto& Other:Pads) {
                if(GroundRouteAt(Other.Position.X,Other.Position.Y)!=1||
                    Other.Position.Y<RoadCenter(Other.Position.X,1))continue;
                NearestBetweenInnerRows=FMath::Min(NearestBetweenInnerRows,float(FVector::Dist2D(Pad.Position,Other.Position)));
            }
        }
        Check(TEXT("each road has five inner and four outer raised pads"),Pads.Num()==MissionPadCount&&
            PerRoute[0][0]==5&&PerRoute[0][1]==4&&PerRoute[1][0]==5&&PerRoute[1][1]==4);
        Check(TEXT("all four corners of each northern outer pad rest on its rock shelf"),NorthShelvesSupportPads);
        Check(TEXT("pad rows on the central ridge have room between them"),
            NearestBetweenInnerRows>=665.f&&NearestBetweenInnerRows<820.f);
        Check(TEXT("each route accepts a tower"),Build(0,TracerTower)&&Build(9,TracerTower));
        StartWave();
        SpawnWaveUnits(.25f);
        TMap<int32,FVector2f> Starts;
        for(const auto& Unit:Orcs)Starts.Add(Unit.Id,Unit.Position);
        for(int32 Step=0;Step<16;++Step)Simulate(.025f);
        int32 Infantry[2]{};
        bool StayedOnRoute=true;
        for(auto& Unit:Orcs) {
            const FVector2f Start=Starts[Unit.Id];
            const int32 Route=GroundRouteAt(Start.X,Start.Y);
            ++Infantry[Route];
            StayedOnRoute&=Unit.Position.X>Start.X&&GroundRouteAt(Unit.Position.X,Unit.Position.Y)==Route;
            Unit.Position={2380.f-Infantry[Route]*65.f,RoadCenter(2380.f-Infantry[Route]*65.f,Route)+
                InfantryFileOffset(1+Infantry[Route])};
        }
        Check(TEXT("the first wave advances independently on both roads"),StayedOnRoute&&Infantry[0]>0&&Infantry[0]==Infantry[1]);
        bool CorrectTargets=true;
        for(int32 PadIndex:{0,9}) {
            const auto& Pad=Pads[PadIndex];
            const int32 Target=FindTowerTarget(Pad);
            const int32 Route=GroundRouteAt(Pad.Position.X,Pad.Position.Y);
            CorrectTargets&=Orcs.IsValidIndex(Target)&&GroundRouteAt(Orcs[Target].Position.X,Orcs[Target].Position.Y)==Route;
        }
        Check(TEXT("towers acquire targets on their own roads"),CorrectTargets);
        UpdateCrowd();
        Screenshot(TEXT("RockyDesert.png"));
        const FVector FocusBeforeSave=CameraFocus;
        const double ZoomBeforeSave=CameraZoom;
        CameraFocus.X=MissionLength()*.5+2950.;
        CameraFocus.Y=2900.*DesertWidthScale+DesertOutsideShift;
        CameraZoom=13500.;
        Check(TEXT("third mission saves both routes"),SaveSlot(2));
        CameraFocus=FocusBeforeSave;
        CameraZoom=ZoomBeforeSave;
        Advance();
    } else if(Stage==15&&IsRockyDesert()) {
        LeaveToFrontEnd();
        Advance();
    } else if(Stage==16&&ChooseMissionAtStartup) {
        Check(TEXT("third mission can be loaded from the menu"),LoadSlot(2)&&MissionTravelPending);
        Advance();
    } else if(Stage==17&&IsRockyDesert()) {
        bool Routes[2]{};
        for(const auto& Unit:Orcs)Routes[GroundRouteAt(Unit.Position.X,Unit.Position.Y)]=true;
        Check(TEXT("desert save restores towers and enemies on both routes"),
            Pads[0].Kind==TracerTower&&Pads[9].Kind==TracerTower&&Routes[0]&&Routes[1]);
        Check(TEXT("desert save made beyond the new camera limits loads inside them"),
            FMath::IsNearlyEqual(CameraFocus.X,MissionLength()*.5+2470.,.01)&&
            FMath::IsNearlyEqual(CameraFocus.Y,1871.25,.01)&&CameraZoom==MaxCameraZoom);
        FPlatformMisc::RequestExitWithStatus(false,Passed?0:1);
        Advance();
    }
}

void ASiegeGameMode::VerifyMenu(TFunctionRef<void(const TCHAR*,bool)> Check) {
    Reset();
    Check(TEXT("gameplay starts after textures, scene and icons reach the renderer"),
        ReadyToPlay&&BuildPortraits.Num()==TowerTypes&&StartupRenderFence.IsFenceComplete());
    BeginPlacement(1);ToggleMenu();
    const float Before=GameTime;const FVector Eye=Camera->GetComponentLocation();
    Tick(.25f);
    Check(TEXT("escape menu disarms placement and freezes match and camera"),
        MenuOpen&&BuildKind==-1&&!PlacementVisible&&GameTime==Before&&Camera->GetComponentLocation().Equals(Eye));
    ToggleMenu();Check(TEXT("closing escape menu resumes an unpaused match"),!MenuOpen&&!Paused);
    Paused=true;ToggleMenu();ToggleMenu();
    Check(TEXT("escape menu preserves an existing manual pause"),!MenuOpen&&Paused);

    // Never overwrite a player's slot when verification is launched manually.
    FString IsolatedRoot;
    if(!FParse::Value(FCommandLine::Get(),TEXT("SiegeSaveDir="),IsolatedRoot)){Reset();return;}
    const FString Path=SaveSlotPath(4);
    const bool Isolated=!Path.IsEmpty()&&!IFileManager::Get().FileExists(*Path);
    Check(TEXT("save-load test has an unused slot on F:"),Isolated);
    if(!Isolated){Reset();return;}
    Gold=5000;Build(0,0);Build(4,1);Build(13,2);Upgrade(0);
    GameTime=17.5f;
    SpawnHorde(13,true);Damage(0,10000,0);UpdateCrowd();
    GameTime=29.5f;
    Orcs.Last().Kind=1;Orcs.Last().Position={2250,0};
    Damage(Orcs.Num()-1,10000,1);
    const FTransform WreckPose=TankWrecks.IsEmpty()?FTransform::Identity:TankWrecks[0].Transform;
    SpawnKronex(TerrainCenterX);
    const int32 Boss=Orcs.Num()-1;
    Damage(Boss,Orcs[Boss].BossMaxHealth*.51f/.8f,1);
    Damage(Boss,Orcs[Boss].Health,SiegeLaserTower);
    const FTransform BossWreckPose=TankWrecks.Last().Transform;
    Orcs[0].Health=23;Orcs[0].Slow=1.75f;Orcs[0].Velocity=FVector2f(15,-4);
    const FVector2f Position=Orcs[0].Position;const float Phase=Orcs[0].Phase;
    Effects.Add({FVector(100,0,100),FVector(200,0,0),.3f,.65f,1,128});
    Gold=4242;Lives=87;Wave=3;PreviousWavePlan=true;WaveRemaining=48;Speed=2;GameTime=31.5f;SpawnClock=.0125f;Paused=true;
    SetRainyWeather(true);UpdateWeather(7.5f);
    Pads[4].Cooldown=.42f;Pads[4].Head->SetWorldRotation(FRotator(0,72,0));ToggleMenu();
    Pads[4].Health=625.f;Pads[4].Repairing=true;
    Check(TEXT("save records an active wave with towers and projectiles"),SaveSlot(4));
    Reset();UpdateWeather(4.f);Gold=1;CameraFocus.X+=100;
    const bool Loaded=LoadSlot(4);
    Check(TEXT("load restores resources, wave, towers, enemies, camera and pause"),
        Loaded&&Gold==4242&&Lives==87&&Wave==3&&PreviousWavePlan&&WaveRemaining==48&&Speed==2&&
        GameTime==31.5f&&SpawnClock==.0125f&&Paused&&!MenuOpen&&Kills==3&&TotalSpawned==14&&
        Pads[0].Kind==0&&Pads[0].Level==2&&Pads[4].Kind==1&&Pads[13].Kind==2&&
        Pads[4].Cooldown==.42f&&FMath::IsNearlyEqual(Pads[4].Head->GetComponentRotation().Yaw,72.,.001)&&
        Orcs.Num()==11&&Alive==11&&Crowd->GetInstanceCount()==11&&
        Corpses->GetInstanceCount()==1&&Effects.Num()==1&&Effects[0].Damage==128&&
        Orcs[0].Position.Equals(Position)&&Orcs[0].Phase==Phase&&Orcs[0].Health==23&&Orcs[0].Slow==1.75f&&
        Camera->GetComponentLocation().Equals(Eye,.01));
    Check(TEXT("loading preserves tower HP and an already paid repair"),
        Loaded&&Pads[4].Health==625.f&&Pads[4].Repairing);
    Check(TEXT("loading restores an infantry corpse partway through its fade"),
        Loaded&&CorpseExpirations.Num()==1&&CorpseExpirations[0]==32.5f&&
        Corpses->PerInstanceSMCustomData.Num()==2&&Corpses->PerInstanceSMCustomData[0]==.5f&&
        Corpses->PerInstanceSMCustomData[1]==0.f);
    FTransform LoadedWreckPose;
    Check(TEXT("loading preserves the Hunter wreck pose and its remaining lifetime"),
        Loaded&&TankWrecks.Num()==2&&TankWrecks[0].ExpiresAt==44.5f&&HunterWrecks->GetInstanceCount()==1&&
        HunterWrecks->GetInstanceTransform(0,LoadedWreckPose)&&LoadedWreckPose.Equals(WreckPose));
    Check(TEXT("loading preserves the Kronex wreck pose, remaining lifetime and detached leg"),
        Loaded&&TankWrecks.Num()==2&&TankWrecks[1].ExpiresAt==44.5f&&TankWrecks[1].KronexDamageStage==3&&
        KronexWreckMeshes[0]->GetInstanceTransform(0,LoadedWreckPose)&&LoadedWreckPose.Equals(BossWreckPose)&&
        KronexWreckMeshes[1]->GetInstanceCount()==0&&KronexWreckMeshes[2]->GetInstanceCount()==1&&
        KronexWreckMeshes[3]->GetInstanceCount()==1);
    Check(TEXT("loading resumes the saved rain and puddle transitions"),
        Loaded&&IsRainyWeather()&&FMath::IsNearlyEqual(RainAmount,.25)&&FMath::IsNearlyEqual(SurfaceWetness,.1875));
    Lives=0;Finished=true;
    TestMode=true;
    Check(TEXT("test mode resumes a save with an old defeat"),
        SaveSlot(4)&&LoadSlot(4)&&!Finished&&Lives==MaxLives&&Wave==3&&Orcs.Num()==11);
    TestMode=false;
    CameraFocus.X=-2400;
    WaveEntryX=RoadSpawnX-400.f;
    const float Entry=WaveEntryX;
    const FVector2f RoadPosition(Entry,RoadCenter(Entry));
    Orcs[0].Position=RoadPosition;
    const bool LoadedExtendedRoad=SaveSlot(4)&&LoadSlot(4);
    Check(TEXT("loading preserves the wave entry and infantry outside the playable camera area"),
        LoadedExtendedRoad&&CameraFocus.X==TerrainCenterX-900&&WaveEntryX==Entry&&Orcs[0].Position==RoadPosition);
    const TArray<uint8> Bad={0,1,2,3};
    const bool Wrote=FFileHelper::SaveArrayToFile(Bad,*Path);
    Check(TEXT("corrupt save is rejected without changing the current match"),
        Wrote&&!LoadSlot(4)&&Gold==4242&&Wave==3&&Orcs.Num()==11);
    Check(TEXT("invalid save slot indexes cannot create paths"),SaveSlotPath(-1).IsEmpty()&&SaveSlotPath(5).IsEmpty());
    IFileManager::Get().Delete(*Path);
    Reset();GameTime=Before;
}

// Exercise the actual HUD hit regions and callbacks in an isolated launch.
void SiegeVerifyMenuUI(ASiegeGameMode& Game) {
    static int32 Stage=-32;static double Last=0,WeatherClickTime=0;static bool Passed=true;
    static int32 CursorFrame=0;
    static FTransform WeatherOverview;
    static FTransform CommandOverview;
    static FVector TankShotPreviousFocus;
    static double TankShotPreviousZoom=0;
    static FVector2D TowerPointer;
    static int32 BalanceBeforeRepair=0;
    static bool PreviousTestMode=false;
    static TArray<TSharedPtr<FJsonValue>> Checks;
    const double Now=FPlatformTime::Seconds();
    const double WorldTime=Game.GetWorld()->GetTimeSeconds();
    const bool CaptureCursor=Stage==-18||Stage==-13;
    if(Now-Last<(CaptureCursor?.10:.4))return;
    if((Stage==-7&&WorldTime-WeatherClickTime<2.2)||(Stage==-1&&WorldTime-WeatherClickTime<3.4))return;
    Last=Now;
    FString Dir,SaveDir;
    if(!FParse::Value(FCommandLine::Get(),TEXT("SiegeVerificationDir="),Dir)||
        !FParse::Value(FCommandLine::Get(),TEXT("SiegeSaveDir="),SaveDir)||
        !FPaths::ConvertRelativePathToFull(Dir).StartsWith(TEXT("F:/"),ESearchCase::IgnoreCase)) {
        FPlatformMisc::RequestExitWithStatus(false,1);return;
    }
    IFileManager::Get().MakeDirectory(*Dir,true);
    auto Check=[&](const TCHAR* Name,bool OK) {
        auto Entry=MakeShared<FJsonObject>();Entry->SetStringField(TEXT("name"),Name);Entry->SetBoolField(TEXT("passed"),OK);
        Checks.Add(MakeShared<FJsonValueObject>(Entry));Passed&=OK;
        UE_LOG(LogTemp,Display,TEXT("MENU UI CHECK %s: %s"),Name,OK?TEXT("PASS"):TEXT("FAIL"));
    };
    auto* PC=Game.GetWorld()->GetFirstPlayerController();int32 Width=0,Height=0;PC->GetViewportSize(Width,Height);
    const double Scale=Width/1600.,H=Height/Scale;
    const SiegeHUDStyle::FEdgeDocks Docks(float(H),Game.BuildTowerCount);
    const FVector2D Repair=Docks.CommandTile(1).GetCenter(),Sell=Docks.CommandTile(0).GetCenter();
    const FVector2D Boss=Docks.Kronex.GetCenter();
    auto Click=[&](double X,double Y){Game.PreviewPointer=FVector2D(X,Y)*Scale;Game.PreviewClick=true;};
    auto Shot=[&](const TCHAR* Name){FScreenshotRequest::RequestScreenshot(Dir/Name,true,false);};
    if(CaptureCursor&&CursorFrame<24) {
        const TCHAR* Name=Stage==-18?TEXT("RepairMotion"):TEXT("SellMotion");
        Shot(*FString::Printf(TEXT("%s_%02d.png"),Name,CursorFrame++));
        return;
    }
    CursorFrame=0;
    UProceduralMeshComponent* Puddles=nullptr;
    for (auto* Mesh : TInlineComponentArray<UProceduralMeshComponent*>(&Game))
    {
        if (Mesh->ComponentHasTag(TEXT("PuddleWater")))
        {
            Puddles=Mesh;
            break;
        }
    }
    const FProcMeshSection* WaterSection=Puddles?Puddles->GetProcMeshSection(0):nullptr;
    auto FocusWeather=[&](const FVector& Focus,float Distance)
    {
        const FVector Offset=-WeatherOverview.GetRotation().GetForwardVector()*Distance;
        Game.Camera->SetWorldLocationAndRotation(Focus+Offset,(-Offset).Rotation());
    };
    switch(Stage++) {
    case -32: {
        TankShotPreviousFocus=Game.CameraFocus;
        TankShotPreviousZoom=Game.CameraZoom;
        Game.BeginPlacement(Game.TracerTower);
        const FVector2D Button=SiegeHUDStyle::TankShotButton.GetCenter();
        Click(Button.X,Button.Y);
        break;
    }
    case -31: {
        Check(TEXT("tank shot button spawns a preview and consumes the click during placement"),
            Game.TankShotPreviewMeshes.Num()==3&&Game.TankShotPreviewAge==0.f&&Game.Orcs.IsEmpty()&&
            Game.BuildKind==Game.TracerTower&&!Game.PlacementVisible&&Game.Gold==600);
        Game.CancelPlacement();
        FSiegeCameraInput Input;
        Input.Size=FIntPoint(Width,Height);
        Game.ApplyCameraInput(Input,0.f);
        Game.UpdateWeaponFX(.27f);
        Check(TEXT("tank shot flash is visible at the muzzle"),Game.MuzzleFX->GetInstanceCount()==2);
        Shot(TEXT("TankShotMuzzle.png"));
        break;
    }
    case -30:
        Game.UpdateWeaponFX(.12f);
        Check(TEXT("tank shot draws the moving tracer and its wake"),
            Game.WeaponFX->GetInstanceCount()>2&&Game.CombatSmoke->GetInstanceCount()>2);
        Shot(TEXT("TankShotFlight.png"));
        break;
    case -29: {
        Game.UpdateWeaponFX(.49f);
        Check(TEXT("the tank shot smoke persists after the luminous trace fades"),
            Game.WeaponFX->GetInstanceCount()==0&&Game.CombatSmoke->GetInstanceCount()>0);
        Shot(TEXT("TankShotSmoke.png"));
        const FVector2D Button=SiegeHUDStyle::TankShotButton.GetCenter();
        Click(Button.X,Button.Y);
        break;
    }
    case -28:
        Check(TEXT("clicking an active tank shot preview does not restart it"),Game.TankShotPreviewAge>.8f);
        Game.UpdateWeaponFX(2.f);
        Check(TEXT("tank shot preview clears its visuals and can be repeated"),Game.CanPreviewTankShot()&&
            Game.TankShotPreviewMeshes.IsEmpty()&&Game.WeaponFX->GetInstanceCount()==0&&Game.CombatSmoke->GetInstanceCount()==0);
        Game.SetPaused(true);
        Click(SiegeHUDStyle::TankShotButton.GetCenter().X,SiegeHUDStyle::TankShotButton.GetCenter().Y);
        break;
    case -27: {
        Check(TEXT("the tank shot button preserves manual pause"),Game.Paused&&Game.TankShotPreviewMeshes.IsEmpty());
        Game.SetPaused(false);
        Game.PreviewPointer=FVector2D(-1,-1);
        Game.CameraFocus=TankShotPreviousFocus;
        Game.CameraZoom=TankShotPreviousZoom;
        FSiegeCameraInput Input;
        Input.Size=FIntPoint(Width,Height);
        Game.ApplyCameraInput(Input,0.f);
        break;
    }
    case -26:
        Check(TEXT("command dock meets the left edge and construction meets both edges"),
            Docks.Commands.Min.X==0&&Docks.Build.Min.X==0&&FMath::IsNearlyEqual(Docks.Build.Max.Y,H,.001));
        {
            const FVector Focus=Game.CameraFocus;
            FSiegeCameraInput Input;
            Input.Size=FIntPoint(Width,Height);
            Input.HasCursor=true;
            Input.Cursor=FVector2D(1,Repair.Y*Scale);
            Game.ApplyCameraInput(Input,.04f);
            const bool CommandStopped=Focus.Equals(Game.CameraFocus);
            Input.Cursor=FVector2D(Docks.TowerTile(0).GetCenter().X*Scale,Height-1);
            Game.ApplyCameraInput(Input,.04f);
            Check(TEXT("hovering either edge dock suppresses edge scrolling"),CommandStopped&&Focus.Equals(Game.CameraFocus));
        }
        PreviousTestMode=Game.TestMode;
        Game.TestMode=true;
        Game.Build(4,0);
        Game.SetPaused(true);
        Game.BeginPlacement(Game.TracerTower);
        Click(Boss.X,Boss.Y);
        break;
    case -25:
        Check(TEXT("Kronex attack button starts the boss immediately from a paused match"),
            !Game.Paused&&Game.Wave==0&&Game.Alive==1&&Game.Orcs.Num()==1&&
            Game.Orcs[0].Kind==FSiegeOrc::KronexKind&&Game.BuildKind==Game.TracerTower&&!Game.PlacementVisible);
        Game.Simulate(.025f);
        Game.UpdateCrowd();
        Game.UpdateWeaponFX(.025f);
        Check(TEXT("Kronex spawned by the HUD advances before scanning and firing"),
            Game.Orcs.Num()==1&&Game.Orcs[0].TravelDistance>0.&&Game.Orcs[0].KronexTargetTowerId==0&&
            Game.Pads[4].Health==FSiegePad::MaxHealth);
        Click(Boss.X,Boss.Y);
        break;
    case -24:
        Check(TEXT("Kronex attack button prevents a second spawn while the boss is alive"),
            Game.Orcs.Num()==1&&Game.TotalSpawned==1);
        Game.CancelPlacement();
        Game.PreviewPointer=FVector2D(-1,-1);
        Shot(TEXT("KronexAttackButton.png"));
        break;
    case -23:
        Game.Reset();
        Game.TestMode=PreviousTestMode;
        Click(Docks.TowerTile(0).Min.X+1,Docks.TowerTile(0).Max.Y-1);
        break;
    case -22: {
        Check(TEXT("the first construction tile selects Tracer"),Game.BuildKind==Game.TracerTower);
        CommandOverview=Game.Camera->GetComponentTransform();
        WeatherOverview=CommandOverview;
        PreviousTestMode=Game.TestMode;
        Game.TestMode=false;
        Game.Gold=5000;
        Game.Build(4,0);
        Game.Pads[4].Health=500.f;
        BalanceBeforeRepair=Game.Gold;
        FocusWeather(Game.Pads[4].Position+FVector(0,0,80),3600.f);
        Game.BeginPlacement(Game.TracerTower);
        Click(Repair.X,Repair.Y);
        break;
    }
    case -21:
        Check(TEXT("repair icon replaces construction and switches the cursor"),
            Game.GetTowerCommand()==ESiegeTowerCommand::Repair&&Game.BuildKind==INDEX_NONE&&PC->CurrentMouseCursor==EMouseCursor::None);
        Click(Repair.X,Repair.Y);
        break;
    case -20:
        Check(TEXT("second click on a command cancels it and restores the cursor"),
            Game.GetTowerCommand()==ESiegeTowerCommand::None&&PC->CurrentMouseCursor==PC->DefaultMouseCursor);
        Click(Repair.X,Repair.Y);
        break;
    case -19:
        PC->ProjectWorldLocationToScreen(Game.Pads[4].Position+FVector(0,0,45),TowerPointer);
        Game.PreviewPointer=TowerPointer;
        break;
    case -18:
        Shot(TEXT("TowerRepairCursor.png"));
        break;
    case -17:
        Game.PreviewClick=true;
        break;
    case -16:
        Check(TEXT("repair order uses the clicked tower and restores the default cursor"),
            Game.Pads[4].Repairing&&Game.Pads[4].Health==500.f&&Game.Gold==BalanceBeforeRepair-30&&
            Game.GetTowerCommand()==ESiegeTowerCommand::None&&PC->CurrentMouseCursor==PC->DefaultMouseCursor);
        Game.PreviewPointer=FVector2D(-1,-1);
        Shot(TEXT("TowerRepairing.png"));
        break;
    case -15:
        Click(Sell.X,Sell.Y);
        break;
    case -14:
        Game.PreviewPointer=TowerPointer;
        break;
    case -13:
        Shot(TEXT("TowerSellCursor.png"));
        break;
    case -12:
        Game.PreviewClick=true;
        break;
    case -11:
        Check(TEXT("sale order through the HUD removes the tower and shows +$72"),
            Game.Pads[4].Kind==INDEX_NONE&&Game.Gold==BalanceBeforeRepair-30+72&&
            Game.GetTowerCommand()==ESiegeTowerCommand::None&&Game.Numbers.Num()==1&&Game.Numbers[0].Reward==72);
        Shot(TEXT("TowerSold.png"));
        Game.PreviewPointer=FVector2D(-1,-1);
        break;
    case -10:
    {
        Game.Reset();Game.TestMode=PreviousTestMode;
        Game.Camera->SetWorldTransform(CommandOverview);
        Check(TEXT("weather starts in daylight"),!Game.IsRainyWeather());
        Game.WeatherCycleElapsed=0.0;
        Game.UpdateWeather(659.75f);
        Check(TEXT("day lasts until eleven minutes"),!Game.IsRainyWeather());
        Game.SetRainyWeather(false);
        Game.Paused=true;
        Game.UpdateWeather(60.f);
        Check(TEXT("pausing freezes the weather clock"),Game.WeatherCycleElapsed==659.75);
        Game.Paused=false;Game.MenuOpen=true;
        Game.UpdateWeather(60.f);
        Check(TEXT("opening the menu freezes the weather clock"),Game.WeatherCycleElapsed==659.75);
        Game.MenuOpen=false;Game.Speed=3;
        Game.UpdateWeather(.25f);
        Check(TEXT("rain starts at eleven minutes even at triple combat speed"),
            Game.IsRainyWeather()&&Game.WeatherCycleElapsed==660.0&&Game.RainAmount==0.0);
        const float Daylight=Game.WeatherSun->Intensity;
        Game.UpdateWeather(5.f);
        const float EarlyLight=Game.WeatherSun->Intensity;
        const float EarlyRain=Game.RainMaterial->K2_GetScalarParameterValue(TEXT("RainAmount"));
        Check(TEXT("the first five seconds bring light rain with dry puddle hollows"),
            EarlyRain>0.f&&EarlyRain<.1f&&Puddles&&!Puddles->IsVisible());
        Game.UpdateWeather(10.f);
        const float MidLight=Game.WeatherSun->Intensity;
        const float MidFill=Game.PuddleMaterial->K2_GetScalarParameterValue(TEXT("Fill"));
        Check(TEXT("rain dims the sun and partially fills puddles at fifteen seconds"),
            Daylight>EarlyLight&&EarlyLight>MidLight&&MidLight>.48f
            &&Puddles&&Puddles->IsVisible()&&MidFill>0.f&&MidFill<1.f
            &&FMath::IsNearlyEqual(Game.RainMaterial->K2_GetScalarParameterValue(TEXT("RainAmount")),.5f));
        Game.UpdateWeather(14.f);
        Check(TEXT("rain and dimming are still in progress at twenty-nine seconds"),
            Game.RainMaterial->K2_GetScalarParameterValue(TEXT("RainAmount"))<1.f
            &&Game.WeatherSun->Intensity>.48f&&Game.WeatherSun->Intensity<MidLight);
        Game.UpdateWeather(1.f);
        const float RainFill=Game.PuddleMaterial->K2_GetScalarParameterValue(TEXT("Fill"));
        Check(TEXT("rain and lighting reach full strength at thirty seconds while puddles keep filling"),
            Game.RainMaterial->K2_GetScalarParameterValue(TEXT("RainAmount"))==1.f
            &&FMath::IsNearlyEqual(Game.WeatherSun->Intensity,.48f,UE_KINDA_SMALL_NUMBER)
            &&RainFill>MidFill&&RainFill<1.f);
        Game.UpdateWeather(209.75f);
        Check(TEXT("rain lasts for four minutes"),Game.IsRainyWeather());
        Game.UpdateWeather(.5f);
        Check(TEXT("fifteen minutes wraps to daylight with the remaining time"),
            !Game.IsRainyWeather()&&Game.WeatherCycleElapsed==.25);
        Game.Speed=1;Game.WeatherCycleElapsed=0.0;Game.Paused=true;
        Game.UpdateWeather(4.f);
        Shot(TEXT("WeatherDay.png"));break;
    }
    case -9:
        Game.BeginPlacement(Game.TracerTower);Click(1529,45);WeatherClickTime=WorldTime;break;
    case -8:
        Check(TEXT("clicking Rain while paused switches weather without placing a tower"),
            Game.IsRainyWeather()&&Game.Paused&&Game.BuildKind==Game.TracerTower
            &&!Game.PlacementVisible&&Game.Gold==600&&Game.Selected==-1&&Game.WeatherCycleElapsed==660.0);
        Game.CancelPlacement();Game.PreviewPointer=FVector2D(-1,-1);break;
    case -7:
    {
        Game.UpdateWeather(Game.SurfaceSoakSeconds);
        Check(TEXT("rain wets terrain, rocks and concrete"),
            Game.GroundMaterial->K2_GetScalarParameterValue(TEXT("Wetness"))==1.f
            &&Game.RockMaterial->K2_GetScalarParameterValue(TEXT("Wetness"))==1.f
            &&Game.ConcreteMaterial->K2_GetScalarParameterValue(TEXT("Wetness"))==1.f);
        Check(TEXT("rain reveals separate Single Layer Water surfaces"),
            Puddles&&Puddles->IsVisible()&&Game.PuddleMaterial->K2_GetScalarParameterValue(TEXT("Fill"))==1.f
            &&WaterSection&&!WaterSection->ProcIndexBuffer.IsEmpty()
            &&Puddles->GetMaterial(0)->GetShadingModels().HasShadingModel(MSM_SingleLayerWater));
        bool bRainAudioPlaying=Game.RainAudioLayers.Num()==3;
        float RainVolume=0.f;
        for (const auto& Audio : Game.RainAudioLayers)
        {
            bRainAudioPlaying&=Audio&&Audio->Sound&&Audio->IsPlaying()&&Audio->VolumeMultiplier>0.f;
            if (Audio)
                RainVolume+=Audio->VolumeMultiplier;
        }
        Check(TEXT("all three rain audio layers play with twenty percent higher maximum gain"),
            bRainAudioPlaying&&FMath::IsNearlyEqual(RainVolume,.558f));
        Shot(TEXT("WeatherRain.png"));break;
    }
    case -6:
        WeatherOverview=Game.Camera->GetComponentTransform();
        FocusWeather(Game.WorldAt(3450.f,Game.RoadCenter(3450.f)),3600.f);
        break;
    case -5:Shot(TEXT("WeatherRainNear.png"));break;
    case -4:
    {
        TOptional<FVector> MountainPool;
        if (WaterSection)
        {
            for (const FProcMeshVertex& Vertex : WaterSection->ProcVertexBuffer)
            {
                const FVector Position=Vertex.Position;
                if (FMath::Abs(Position.Y)>1600.f&&Position.Z>210.f&&(!MountainPool||Position.Z>MountainPool->Z))
                    MountainPool=Position;
            }
        }
        Check(TEXT("rain also fills natural hollows among the mountain shelves"),MountainPool.IsSet());
        if (MountainPool)
            FocusWeather(MountainPool.GetValue(),3600.f);
        break;
    }
    case -3:Shot(TEXT("WeatherMountainPool.png"));break;
    case -2:
        Game.Camera->SetWorldTransform(WeatherOverview);
        Click(1435,45);WeatherClickTime=WorldTime;break;
    case -1:
        Check(TEXT("clicking Day dries the map and preserves pause"),
            !Game.IsRainyWeather()&&Game.Paused&&Game.WeatherCycleElapsed==0.0
            &&Game.GroundMaterial->K2_GetScalarParameterValue(TEXT("Wetness"))==0.f
            &&Game.RockMaterial->K2_GetScalarParameterValue(TEXT("Wetness"))==0.f
            &&Game.ConcreteMaterial->K2_GetScalarParameterValue(TEXT("Wetness"))==0.f);
        Check(TEXT("dry weather hides the water mesh"),Puddles&&!Puddles->IsVisible());
        Check(TEXT("all rain audio is stopped in daylight"),
            !Game.RainAudioLayers.ContainsByPredicate([](const UAudioComponent* Audio) { return Audio&&Audio->IsPlaying(); }));
        Game.PreviewPointer=FVector2D(-1,-1);Shot(TEXT("WeatherDayRestored.png"));break;
    case 0:
        if(IFileManager::Get().FileExists(*Game.SaveSlotPath(4))){Check(TEXT("isolated slot is empty"),false);Stage=99;return;}
        Game.Reset();Game.Gold=777;Game.ToggleMenu();break;
    case 1:Check(TEXT("Esc opens main menu"),Game.MenuOpen&&Game.MenuScreen==0);Shot(TEXT("EscMenu.png"));break;
    case 2:Click(800,H*.5-83);break;
    case 3:
        Check(TEXT("pause button pauses and stays in the menu"),Game.Paused&&Game.MenuOpen&&Game.MenuScreen==0);
        Shot(TEXT("PausedMenu.png"));break;
    case 4:Click(800,H*.5+101);break;
    case 5:Check(TEXT("closing menu preserves the selected pause"),!Game.MenuOpen&&Game.Paused);Game.ToggleMenu();break;
    case 6:Click(800,H*.5-83);break;
    case 7:Check(TEXT("same continue button clears manual pause"),!Game.Paused&&Game.MenuOpen);Click(800,H*.5-37);break;
    case 8:Check(TEXT("save button opens slots"),Game.MenuScreen==1);Shot(TEXT("SaveMenu.png"));Click(800,H*.5+72);break;
    case 9:
        Check(TEXT("slot row selects slot 5"),Game.MenuSlot==4);
        Game.WeatherCycleElapsed=667.5;Game.SetPaused(true);
        Game.UpdateWeather(7.5f);
        Click(660,H*.5+177);break;
    case 10:
        Check(TEXT("save button writes a readable snapshot"),Game.SaveSlotExists.IsValidIndex(4)&&Game.SaveSlotExists[4]&&Game.MenuMessage==TEXT("Игра сохранена."));
        Shot(TEXT("SavedSlots.png"));Game.Gold=11;Game.SetRainyWeather(false);Click(940,H*.5+177);break;
    case 11:Check(TEXT("back returns to main menu"),Game.MenuScreen==0);Click(800,H*.5+9);break;
    case 12:Check(TEXT("load button opens slots"),Game.MenuScreen==2);Click(800,H*.5+72);break;
    case 13:Click(660,H*.5+177);break;
    case 14:Check(TEXT("load asks before replacing the match"),Game.MenuConfirm&&Game.Gold==11);Click(660,H*.5+177);break;
    case 15:
        Check(TEXT("confirmed load restores saved resources and closes menu"),!Game.MenuOpen&&Game.Gold==777);
        Check(TEXT("saving and loading preserves the weather and exact position in the cycle"),
            Game.IsRainyWeather()&&Game.Paused&&Game.WeatherCycleElapsed==667.5
            &&Game.RainAmount>=.25&&Game.RainAmount<.35&&Game.SurfaceWetness>=.1875&&Game.SurfaceWetness<.263);
        Game.SetPaused(false);Game.ToggleMenu();Click(800,H*.5+55);break;
    case 16:Check(TEXT("exit button opens confirmation"),Game.MenuScreen==3);Shot(TEXT("ExitMenu.png"));break;
    case 17:Click(876,H*.5+29);break;
    case 18:Check(TEXT("exit cancellation keeps the match"),Game.MenuOpen&&Game.MenuScreen==0);Click(800,H*.5+101);break;
    case 19:Check(TEXT("close button resumes gameplay"),!Game.MenuOpen);Game.ToggleMenu();Click(800,H*.5+55);break;
    case 20:Click(724,H*.5+29);break;
    case 21:Check(TEXT("confirmed exit must close the game"),false);Stage=99;break;
    default:break;
    }
    // The final exit confirmation uses the same game action as the player.
    // Save the report one frame before the HUD dispatches that last click.
    if(Stage==21||Stage>=99) {
        auto Report=MakeShared<FJsonObject>();Report->SetBoolField(TEXT("passed"),Passed);Report->SetArrayField(TEXT("checks"),Checks);
        FString Json;FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));
        FFileHelper::SaveStringToFile(Json,*(Dir/TEXT("MenuUI.json")));
        if(Stage>=99)FPlatformMisc::RequestExitWithStatus(false,1);
    }
}
