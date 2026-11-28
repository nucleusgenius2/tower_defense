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
#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture2D.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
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
    FString OutputDir=FPaths::ProjectDir()/TEXT(".task/verification");
    bool CustomOutput=FParse::Value(FCommandLine::Get(),TEXT("SiegeVerificationDir="),OutputDir);
    if(Stage==0) {
        int32 SandPlants=0,BlockedPlants=0,LowlandPlants=0,Trees=0,RockVariants=0;
        CheckVegetation(SandPlants,BlockedPlants,LowlandPlants,Trees,RockVariants);
        Check(TEXT("all plant mesh vertices stay off sand"),SandPlants==0);
        Check(TEXT("foliage leaves the road and foundations clear"),BlockedPlants==0);
        Check(TEXT("no vegetation below the mountain foot in the mob valley"),LowlandPlants==0);
        Check(TEXT("dense cover occupies 60 percent of eligible green cells"),EligibleCoverCells>0&&FMath::Abs(DenseCoverCells/float(EligibleCoverCells)-.60f)<.005f);
        Check(TEXT("spaced meadow trees are present"),Trees>=3);
        Check(TEXT("six distinct meadow rock meshes are present"),RockVariants==6);
        UE_LOG(LogTemp,Display,TEXT("Vegetation audit: %d sand overlaps, %d blocked overlaps, %d lowland overlaps, %d trees, %d rock variants, %d/%d dense cells."),
            SandPlants,BlockedPlants,LowlandPlants,Trees,RockVariants,DenseCoverCells,EligibleCoverCells);
        bool FullResolution=true;
        for(const TCHAR* Surface:{TEXT("Grass"),TEXT("Leafy"),TEXT("Dry"),TEXT("Dirt"),TEXT("Rock")}) {
            for(const TCHAR* Channel:{TEXT(""),TEXT("Normal"),TEXT("ARM")}) {
                auto* Texture=Cast<UTexture2D>(GroundMaterial->K2_GetTextureParameterValue(FName(*(FString(Surface)+Channel))));
                FullResolution&=Texture&&Texture->GetSizeX()==2048&&Texture->GetSizeY()==2048&&Texture->NeverStream;
            }
        }
        Check(TEXT("all five terrain surfaces use full resident 2048px PBR maps"),FullResolution);
        bool CanopyMaps=true;
        for(const TCHAR* Name:{TEXT("CanopyLeaves"),TEXT("CanopyHeights")}) {
            const auto* Map=Cast<UTexture2D>(GroundMaterial->K2_GetTextureParameterValue(Name));
            CanopyMaps&=Map&&Map->GetSizeX()==2048&&Map->GetSizeY()==2048&&Map->NeverStream&&!Map->SRGB;
        }
        Check(TEXT("low grass shader uses resident linear 2048px blade and relief maps"),CanopyMaps);
        bool RaisedGrass=false;
        TInlineComponentArray<UInstancedStaticMeshComponent*> Volumes(this);
        for(const auto* Batch:Volumes) {
            if(!Batch->ComponentHasTag(TEXT("LowGrassVolume"))||!Batch->GetStaticMesh()) continue;
            RaisedGrass|=Batch->GetInstanceCount()>100&&Batch->GetStaticMesh()->GetBounds().BoxExtent.Z>=3.4f
                &&Batch->GetCollisionEnabled()==ECollisionEnabled::NoCollision&&GrassVolumeMaterial->GetBlendMode()==BLEND_Masked;
        }
        Check(TEXT("low grass has a real raised masked layer with collision disabled"),RaisedGrass);
        Check(TEXT("low grass shader area reduced by 20 percent"),ShaderCoverBefore>0&&FMath::Abs(ShaderCoverAfter/float(ShaderCoverBefore)-.8f)<.001f);
        Check(TEXT("native resolution and temporal AA with motion blur and depth of field disabled"),
            IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage"))->GetInt()==100&&
            IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod"))->GetInt()==2&&
            IConsoleManager::Get().FindConsoleVariable(TEXT("r.MotionBlurQuality"))->GetInt()==0&&
            IConsoleManager::Get().FindConsoleVariable(TEXT("r.DepthOfFieldQuality"))->GetInt()==0);
        if(FParse::Param(FCommandLine::Get(),TEXT("SiegeReview"))) {
            Reset();Paused=true;NoticeTime=0;Stage=4;Start=Now;return;
        }
        Reset();Gold=5000;
        int32 Disconnected=0;
        for(int32 I=0;I<Blocked.Num();++I)if(!Blocked[I]&&Distance[I]==MAX_int32)++Disconnected;
        Check(TEXT("all walkable cells reach exit"),Disconnected==0);
        Check(TEXT("exactly 18 terrace foundations"),Pads.Num()==18);
        Check(TEXT("placement starts inactive"),BuildKind==-1&&!PlacementVisible&&PlacementGhost.Parts.IsEmpty());
        auto* PC=GetWorld()->GetFirstPlayerController();
        auto PadScreen=[&](int32 Pad){FVector2D S;PC->ProjectWorldLocationToScreen(Pads[Pad].Position+FVector(0,0,18),S);return S;};
        Selected=2;int32 PlacementGold=Gold;BeginPlacement(0);
        Check(TEXT("menu selection starts preview without building or charging"),BuildKind==0&&Selected==-1&&Gold==PlacementGold&&Pads[2].Kind<0);
        FVector2D RoadScreen;PC->ProjectWorldLocationToScreen(WorldAt(2400,0,8),RoadScreen);UpdatePlacement(RoadScreen,true);
        Check(TEXT("road shows invalid ghost and rejects construction"),PlacementVisible&&!PlacementValid&&PlacementPad==-1&&!ConfirmPlacement()&&Gold==PlacementGold);
        // Unreal deprojection truncates fractional screen coordinates to a
        // pixel. Verify the cursor in screen space at that same precision.
        FVector2D GhostScreen;PC->ProjectWorldLocationToScreen(PlacementPosition,GhostScreen);
        Check(TEXT("invalid ghost tracks terrain under cursor within one pixel"),FVector2D::Distance(GhostScreen,FVector2D(FMath::TruncToDouble(RoadScreen.X),FMath::TruncToDouble(RoadScreen.Y)))<1);
        Check(TEXT("preview uses translucent tower geometry without shadows"),!PlacementGhost.Parts.IsEmpty()&&PlacementMaterial->GetBlendMode()==BLEND_Translucent&&PlacementGhost.Parts[0]->GetMaterial(0)==PlacementMaterial&&!PlacementGhost.Parts[0]->CastShadow);
        int32 ViewWidth=0,ViewHeight=0;PC->GetViewportSize(ViewWidth,ViewHeight);
        FVector2D Center=PadScreen(2);double Right=Center.X;
        for(FVector Corner:{FVector(-102,-102,18),FVector(102,-102,18),FVector(102,102,18),FVector(-102,102,18)}){FVector2D S;PC->ProjectWorldLocationToScreen(Pads[2].Position+Corner,S);Right=FMath::Max(Right,S.X);}
        FVector2D Assisted(Right+18*ViewWidth/1600.f,Center.Y);UpdatePlacement(Assisted,true);
        Check(TEXT("cursor outside platform snaps ghost to its exact center"),PlacementVisible&&PlacementValid&&PlacementPad==2&&PlacementPosition.Equals(Pads[2].Position,.01));
        Check(TEXT("preview tint is green on valid platform"),PlacementMaterial->K2_GetVectorParameterValue(TEXT("Tint")).G>.9f);
        UpdatePlacement(Center,false);
        Check(TEXT("UI hides preview and cannot place a tower"),!PlacementVisible&&!ConfirmPlacement()&&Gold==PlacementGold&&PlacementGhost.Parts[0]->bHiddenInGame);
        UpdatePlacement(Assisted,true);bool Placed=ConfirmPlacement();UpdatePlacement(Center,true);
        Check(TEXT("one click constructs snapped tower and charges once"),Placed&&Pads[2].Kind==0&&Gold==PlacementGold-120&&BuildKind==0);
        PlacementGold=Gold;
        Check(TEXT("occupied platform is red and cannot charge twice"),PlacementVisible&&!PlacementValid&&PlacementPad==2&&PlacementMaterial->K2_GetVectorParameterValue(TEXT("Tint")).R>.9f&&!ConfirmPlacement()&&Gold==PlacementGold);
        bool AllTypes=true;
        for(int32 Kind=1;Kind<3;++Kind){BeginPlacement(Kind);UpdatePlacement(PadScreen(6+Kind),true);AllTypes&=PlacementValid&&PlacementGhost.Kind==Kind&&ConfirmPlacement()&&Pads[6+Kind].Kind==Kind;}
        Check(TEXT("all tower types can be placed from their previews"),AllTypes);
        BeginPlacement(2);Gold=0;UpdatePlacement(PadScreen(3),true);
        Check(TEXT("insufficient gold makes preview invalid without constructing"),PlacementVisible&&!PlacementValid&&!ConfirmPlacement()&&Gold==0&&Pads[3].Kind<0);
        Gold=5000;FVector OldEye=Camera->GetComponentLocation();FRotator OldRotation=Camera->GetComponentRotation();bool CameraSnap=true;
        for(float Yaw:{-65.f,55.f}) {
            FVector Focus(2400,0,0),Eye=Focus+(OldEye-Focus).RotateAngleAxis(Yaw,FVector::UpVector)*.72;
            Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());PC->PlayerCameraManager->UpdateCamera(0);
            UpdatePlacement(PadScreen(3),true);CameraSnap&=PlacementValid&&PlacementPad==3&&PlacementPosition.Equals(Pads[3].Position,.01);
        }
        Camera->SetWorldLocation(OldEye);Camera->SetWorldRotation(OldRotation);PC->PlayerCameraManager->UpdateCamera(0);
        Check(TEXT("platform snapping follows camera orbit and zoom"),CameraSnap);
        CancelPlacement();
        Check(TEXT("cancel removes ghost and disarms construction"),BuildKind==-1&&PlacementPad==-1&&!PlacementVisible&&PlacementGhost.Parts.IsEmpty()&&!ConfirmPlacement());
        BeginPlacement(1);Finished=true;UpdatePlacement(PadScreen(3),true);
        Check(TEXT("finished game blocks preview and construction"),!PlacementVisible&&!ConfirmPlacement());
        Reset();Gold=5000;
        Check(TEXT("restart clears placement state"),BuildKind==-1&&!PlacementVisible&&PlacementGhost.Parts.IsEmpty());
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
            FString Dir=OutputDir;IFileManager::Get().MakeDirectory(*Dir,true);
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
        FString Dir=CustomOutput?OutputDir:FPaths::ProjectDir()/TEXT("Verification");IFileManager::Get().MakeDirectory(*Dir,true);FFileHelper::SaveStringToFile(Json,*(Dir/TEXT("Latest.json")));
        UE_LOG(LogTemp,Display,TEXT("SIEGE VERIFY %s: 8000 orcs, %.1f FPS, sim %.3f ms"),All?TEXT("PASS"):TEXT("FAIL"),1000/FMath::Max(.1f,Mean),SimMilliseconds);
        Reset();Gold=1500;Wave=3;
        const int32 DemoPads[]={1,3,5,10,12,14};
        for(int32 I=0;I<6;++I)Build(DemoPads[I],I%3);
        SpawnHorde(140,true);NoticeTime=0;Stage=4;Start=Now;return;
    }
    if(Stage==4&&Now-Start>1.5) {
        FString Dir=OutputDir;
        FScreenshotRequest::RequestScreenshot(Dir/TEXT("Map.png"),true,false);Stage=5;Start=Now;return;
    }
    if(Stage==5&&Now-Start>1) {
        PreviewTooltip=1;FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("BuildMenu.png"),true,false);Stage=6;Start=Now;return;
    }
    if(Stage==6&&Now-Start>1) {
        if(FParse::Param(FCommandLine::Get(),TEXT("SiegeReview"))){
            DesignPhoto=true;Paused=true;PreviewTooltip=-1;
            Orcs.Reset();Crowd->ClearInstances();Corpses->ClearInstances();Effects.Reset();WeaponFX->ClearInstances();Numbers.Reset();Alive=0;
            FVector Eye(2900,2230,2600),Target(2400,0,60);Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Target-Eye).Rotation());Stage=7;Start=Now;return;
        }
        PreviewTooltip=-1;NoticeTime=0;Paused=true;BeginPlacement(0);
        GetWorld()->GetFirstPlayerController()->ProjectWorldLocationToScreen(WorldAt(2400,0,8),PreviewPointer);
        Stage=11;Start=Now;return;
    }
    if(Stage==7&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("TerrainDetail.png"),true,false);Stage=8;Start=Now;return;}
    if(Stage==8&&Now-Start>.8){FVector Eye(1950,-2400,2600),Target(2400,0,60);Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Target-Eye).Rotation());Stage=9;Start=Now;return;}
    if(Stage==9&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("TerrainReverse.png"),true,false);Stage=10;Start=Now;return;}
    if(Stage==10&&Now-Start>.8) {
        FVector Focus(2400,0,0),Offset(750,4000,5700);
        FVector Eye=Focus+Offset.GetSafeNormal()*3600;
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=15;Start=Now;return;
    }
    if(Stage==15&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("ZoomNear.png"),true,false);Stage=16;Start=Now;return;}
    if(Stage==16&&Now-Start>.8) {
        FVector Focus(2400,0,0),Offset(750,4000,5700);FVector Eye=Focus+Offset.GetSafeNormal()*9200;
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=17;Start=Now;return;
    }
    if(Stage==17&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("ZoomFar.png"),true,false);Stage=18;Start=Now;return;}
    if(Stage==18&&Now-Start>.8) {
        FVector Focus(2400,0,0),Eye=Focus+FRotator(30,105,0).Vector()*3600;
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=19;Start=Now;return;
    }
    if(Stage==19&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("SlopeLowAngle.png"),true,false);Stage=20;Start=Now;return;}
    if(Stage==20&&Now-Start>.8) {
        const FVector Focus(2450,1550,Height(2450,1550)),Eye=Focus+FVector(430,1080,1440);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=21;Start=Now;return;
    }
    if(Stage==21&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("MeadowDetail.png"),true,false);Stage=22;Start=Now;return;}
    if(Stage==22&&Now-Start>.8) {
        const FVector Focus(3600,-1340,Height(3600,-1340)),Eye=Focus+FVector(-350,-1080,1440);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=23;Start=Now;return;
    }
    if(Stage==23&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("SandBoundary.png"),true,false);Stage=24;Start=Now;return;}
    if(Stage==24&&Now-Start>.8) {
        const FVector Focus=DenseStandReviewFocus,Eye=Focus+FVector(380,820,760);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=25;Start=Now;return;
    }
    if(Stage==25&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("RealVegetation.png"),true,false);Stage=26;Start=Now;return;}
    if(Stage==26&&Now-Start>.8) {
        const FVector Focus=ShrubCanopyReviewFocus,Eye=Focus+FVector(210,610,580);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=27;Start=Now;return;
    }
    if(Stage==27&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("LowGrassCanopy.png"),true,false);Stage=28;Start=Now;return;}
    if(Stage==28&&Now-Start>.8) {
        const FVector Focus=ShrubCanopyReviewFocus,Eye=Focus+FVector(0,0,900);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=29;Start=Now;return;
    }
    if(Stage==29&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("GrassVolumeTop.png"),true,false);Stage=30;Start=Now;return;}
    if(Stage==30&&Now-Start>.8)FPlatformMisc::RequestExitWithStatus(false,All?0:1);
    if(Stage==11&&Now-Start>.5){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("PlacementInvalid.png"),true,false);Stage=12;Start=Now;return;}
    if(Stage==12&&Now-Start>.5) {
        BeginPlacement(2);auto* PC=GetWorld()->GetFirstPlayerController();FVector2D Center;
        PC->ProjectWorldLocationToScreen(Pads[11].Position+FVector(0,0,18),Center);double Right=Center.X;
        for(FVector Corner:{FVector(-102,-102,18),FVector(102,-102,18),FVector(102,102,18),FVector(-102,102,18)}){FVector2D S;PC->ProjectWorldLocationToScreen(Pads[11].Position+Corner,S);Right=FMath::Max(Right,S.X);}
        int32 Width=0,H=0;PC->GetViewportSize(Width,H);PreviewPointer=FVector2D(Right+18*Width/1600.f,Center.Y);
        Stage=13;Start=Now;return;
    }
    if(Stage==13&&Now-Start>.5){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("PlacementValid.png"),true,false);Stage=14;Start=Now;return;}
    if(Stage==14&&Now-Start>.5){CancelPlacement();PreviewPointer=FVector2D(-1,-1);FPlatformMisc::RequestExitWithStatus(false,All?0:1);}
}
