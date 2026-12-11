#include "SiegeWorld.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "InputKeyEventArgs.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "HAL/IConsoleManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

// Compare the same subpixel pan at each inspection point.
// Wind is frozen only here so image differences measure camera aliasing.
void ASiegeGameMode::VerifyVegetationMotion() {
    constexpr int32 Warmup=32,CaptureFrames=24;
    const bool Summer=IsPassMission();
    const int32 Views=Summer?4:IsDesertMission()?4:2;
    constexpr EAntiAliasingMethod Profiles[]={AAM_FXAA,AAM_TemporalAA,AAM_TSR};
    constexpr int32 ProfileCount=UE_ARRAY_COUNT(Profiles);
    const int32 DayPasses=Views*ProfileCount;
    const int32 ExtraViews=Summer?13:IsDesertMission()?0:2;
    const int32 PassCount=DayPasses+ExtraViews;
    static int32 Pass=0,Frame=0;
    static FVector Origin,Right,SweepFocus;
    static double Step=0;
    FString Dir=FPaths::ProjectDir()/TEXT(".task/vegetation-motion");
    FParse::Value(FCommandLine::Get(),TEXT("SiegeVerificationDir="),Dir);
    Dir=FPaths::ConvertRelativePathToFull(Dir);FPaths::NormalizeFilename(Dir);
    if(!Dir.StartsWith(TEXT("F:/"),ESearchCase::IgnoreCase)) {
        UE_LOG(LogTemp,Error,TEXT("Vegetation motion review output must stay on F:"));
        FPlatformMisc::RequestExitWithStatus(false,1);return;
    }
    const bool ExtraPass=Pass>=DayPasses;
    const int32 View=ExtraPass?Views+Pass-DayPasses:Pass/ProfileCount;
    const bool Rain=ExtraPass&&View==7;
    const bool MaxGrassZoom=!IsDesertMission()&&Pass==PassCount-2;
    const bool FoliageSweep=!IsDesertMission()&&Pass==PassCount-1;
    const int32 ViewFrameCount=FoliageSweep?48:CaptureFrames;
    const EAntiAliasingMethod Method=ExtraPass?AAM_TSR:Profiles[Pass%ProfileCount];
    if(Frame==0) {
        if(Pass==0) {
            Paused=true;DesignPhoto=true;NoticeTime=0;
            IFileManager::Get().MakeDirectory(*Dir,true);
            for(const auto& Resource:Resources) if(auto* Material=Cast<UMaterialInstanceDynamic>(Resource.Get()))
                Material->SetScalarParameterValue(TEXT("WindScale"),0);
        }
        IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod"))->Set(Method,ECVF_SetByCode);
        const bool SummerCliffs=Summer&&View==0;
        const FVector SummerFocus=View==0?
            (SummerCliffs?WorldAt(3450,-2740,575):WorldAt(3780,-1500,35)):
            WorldAt(3130,310,18);
        FVector Focus=Summer?SummerFocus:View==0?WorldAt(-220,1510,12):ShrubCanopyReviewFocus;
        FVector Offset=SummerCliffs?FVector(-770,4200,1770):
            View==0?FVector(300,1550,2000):FVector(0,0,9200);
        if(View==2) {
            Focus=WorldAt(1550,2770,112);
            Offset=FVector(580,2770,6190);
        } else if(View==3) {
            Focus=WorldAt(3300,-3100,380);
            Offset=FVector(-525,4140,8590);
        } else if(View==4) {
            Focus=WorldAt(5540,2780,58);
            Offset=FVector(-340,1440,2890);
        } else if(View==5) {
            Focus=WorldAt(-840,2960,120);
            Offset=FVector(800,3590,5360);
        } else if(View==6) {
            Focus=WorldAt(3790,3290,80);
            Offset=FVector(620,2560,5790);
        } else if(Rain) {
            SetRainyWeather(true);
            UpdateWeather(SurfaceSoakSeconds);
            Focus=WorldAt(3170,2870,178);
            Offset=FVector(615,3790,8940);
        } else if(View==8) {
            SetRainyWeather(false);
            ApplyWeather(0.,0.);
            Focus=WorldAt(-2450,-2610,126);
            Offset=FVector(860,4630,7450);
        } else if(View==9) {
            Focus=WorldAt(8660,-3140,160);
            Offset=FVector(900,4800,7600);
        } else if(View==10) {
            Focus=WorldAt(8200,2860,105);
            Offset=FVector(1250,4860,7520);
        } else if(View==11) {
            Focus=WorldAt(-2550,-2340,82);
            Offset=FVector(730,3840,6480);
        } else if(View==12) {
            Focus=WorldAt(3100,-4630,100);
            Offset=FVector(1310,4790,10600);
        } else if(View==13) {
            Focus=WorldAt(3100,4730,100);
            Offset=FVector(-940,-4550,10200);
        } else if(View==14) {
            Focus=WorldAt(8740,-2500,70);
            Offset=FVector(605,2940,4740);
        }
        if(IsRockyDesert()) {
            if(View==0) {
                Focus=CameraFocus;
                Offset=CameraOrbit.Vector()*CameraZoom;
            } else if(View==1) {
                Focus=WorldAt(3350.f,3520.f,80.f);
                Offset=FVector(1160.f,4140.f,6580.f);
            } else if(View==2) {
                Focus=WorldAt(4370.f,-2230.f,180.f);
                Offset=FVector(-1680.f,3920.f,3750.f);
            } else {
                Focus=WorldAt(70.f,-2160.f,42.f);
                Offset=FVector(450.f,2480.f,4250.f);
            }
        }
        if(MaxGrassZoom) {
            Focus=FVector(MissionLength()*.5f,0.,Summer?110.:0.);
            Offset=FRotator(55.,75.,0.).Vector()*9200.;
        } else if(FoliageSweep) {
            SweepFocus=FVector(Summer?4720.:2360.,Summer?1120.:440.,Summer?110.:0.);
            Focus=SweepFocus;
            Offset=FRotator(58.,76.,0.).Vector()*3600.;
        }
        const FRotator Rotation=(-Offset).Rotation();
        Origin=Focus+Offset;Right=FRotationMatrix(Rotation).GetUnitAxis(EAxis::Y);
        int32 Width=0,Height=0;GetWorld()->GetFirstPlayerController()->GetViewportSize(Width,Height);
        // A quarter pixel at the focus plane for every captured frame.
        Step=2*Offset.Size()*FMath::Tan(FMath::DegreesToRadians(Camera->FieldOfView*.5))/FMath::Max(1,Width)*.25;
        Camera->SetWorldLocationAndRotation(Origin,Rotation);
        GetWorld()->GetFirstPlayerController()->PlayerCameraManager->bGameCameraCutThisFrame=true;
        UE_LOG(LogTemp,Display,TEXT("Vegetation motion review: view %d, AA %d, %.6f cm per frame."),View,Method,Step);
    }
    const int32 Sample=Frame-Warmup;
    if(Sample>=0&&Sample<ViewFrameCount) {
        if(FoliageSweep) {
            const double Progress=Sample/double(ViewFrameCount-1);
            const double Zoom=FMath::Lerp(3600.,9200.,FMath::Sin(PI*Progress));
            const FVector Focus=SweepFocus+FVector(FMath::Lerp(0.,820.,Progress),0.,0.);
            const FVector Offset=FRotator(58.,FMath::Lerp(76.,98.,Progress),0.).Vector()*Zoom;
            Camera->SetWorldLocationAndRotation(Focus+Offset,(-Offset).Rotation());
        } else Camera->SetWorldLocation(Origin+Right*(Step*Sample));
        FScreenshotRequest::RequestScreenshot(Dir/FString::Printf(TEXT("View%d_AA%d_%02d.png"),View,Method,Sample),false,false);
    }
    // Leave a frame for the final screenshot before changing method or exiting.
    if(++Frame>=Warmup+ViewFrameCount+1) {
        Frame=0;
        if(++Pass>=PassCount) {
            UE_LOG(LogTemp,Display,TEXT("Vegetation motion review complete: %d frames across %d views."),
                (PassCount-1)*CaptureFrames+ViewFrameCount,Views+ExtraViews);
            FPlatformMisc::RequestExitWithStatus(false,0);
        }
    }
}

void ASiegeGameMode::VerifyCamera(TFunctionRef<void(const TCHAR*,bool)> Check) {
    auto* PC=GetWorld()->GetFirstPlayerController();
    const FVector SavedFocus=CameraFocus;
    const FRotator SavedOrbit=CameraOrbit;
    const double SavedZoom=CameraZoom;
    const FTransform SavedTransform=Camera->GetComponentTransform();
    const FVector MapCenter(MissionLength()*.5,0,0);
    const double PanY=IsRockyDesert()?1871.25:IsSnowMission()?1263.5:IsSummerPass()?1330.:650.;
    const FVector2D PanLimit(Mission==1?900.:2470.,PanY);
    const auto ResetView=[&](double Zoom,double Pitch,double Yaw) {
        CameraFocus=MapCenter;
        CameraOrbit=FRotator(Pitch,Yaw,0);
        CameraZoom=Zoom;
        CameraDragging=false;
        const FVector Offset=CameraOrbit.Vector()*Zoom;
        Camera->SetWorldLocationAndRotation(CameraFocus+Offset,(-Offset).Rotation());
        PC->PlayerCameraManager->UpdateCamera(0);
    };
    FSiegeCameraInput Idle;
    PC->GetViewportSize(Idle.Size.X,Idle.Size.Y);
    Idle.HasCursor=true;
    Idle.Cursor=FVector2D(Idle.Size.X*.5,Idle.Size.Y*.5);

    const auto ViewWithKey=[&](const FKey& Key) {
        ResetView(7000,55,105);
        auto Input=Idle;
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key,IE_Pressed,1.f));
        PC->PlayerInput->ProcessInputStack({},1.f/60,false);
        ReadCameraKeyboard(*PC,Input);
        ApplyCameraInput(Input,1.f/60);
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key,IE_Released,0.f));
        PC->PlayerInput->ProcessInputStack({},1.f/60,false);
        return Camera->GetComponentTransform();
    };
    const FKey MovementKeys[]={CameraLetterKey(EKeys::W,0x11),CameraLetterKey(EKeys::A,0x1E),
        CameraLetterKey(EKeys::S,0x1F),CameraLetterKey(EKeys::D,0x20)};
    const FKey ArrowKeys[]={EKeys::Up,EKeys::Left,EKeys::Down,EKeys::Right};
    bool WasdMatchesArrows=true;
    for(int32 I=0;I<UE_ARRAY_COUNT(MovementKeys);++I) {
        ResetView(7000,55,105);
        const FTransform Start=Camera->GetComponentTransform();
        const FTransform Arrow=ViewWithKey(ArrowKeys[I]);
        const FTransform Letter=ViewWithKey(MovementKeys[I]);
        WasdMatchesArrows&=!Letter.GetLocation().Equals(Start.GetLocation(),.01)&&
            Letter.GetRotation().Equals(Start.GetRotation(),.000001)&&Letter.Equals(Arrow,.000001);
    }
    Check(TEXT("WASD moves in the same directions and at the same speed as the arrow keys with fixed rotation"),WasdMatchesArrows);

    ResetView(7000,55,105);
    const FTransform FixedView=Camera->GetComponentTransform();
    const FTransform ViewWithQ=ViewWithKey(CameraLetterKey(EKeys::Q,0x10));
    const FTransform ViewWithE=ViewWithKey(CameraLetterKey(EKeys::E,0x12));
    Check(TEXT("Q and E leave the camera view fixed"),ViewWithQ.Equals(FixedView,.000001)&&ViewWithE.Equals(FixedView,.000001));

    bool DragWorks=true,StopsImmediately=true;
    double WorstPixelError=0;
    int32 DragCases=0;
    for(double Zoom:{MinCameraZoom,7000.,MaxCameraZoom})for(double Pitch:{30.,55.,76.})
    for(double Yaw:{0.,105.,180.,270.})for(float Dt:{1.f/30,1.f/60,1.f/144}) {
        ResetView(Zoom,Pitch,Yaw);
        auto Drag=Idle;Drag.Dragging=true;
        Drag.Cursor+=FVector2D(-Idle.Size.X*.08,Idle.Size.Y*.06);
        ApplyCameraInput(Drag,Dt);
        const FVector Grabbed=CameraDragAnchor;
        const FVector StartFocus=CameraFocus;
        for(FVector2D Delta:{FVector2D(12,0),FVector2D(0,9),FVector2D(-7,-3),FVector2D(4,-8)}) {
            Drag.Cursor+=Delta;
            ApplyCameraInput(Drag,Dt);
            PC->PlayerCameraManager->UpdateCamera(0);
            FVector2D Screen;
            const bool Projected=PC->ProjectWorldLocationToScreen(Grabbed,Screen);
            const double Error=FVector2D::Distance(Screen,Drag.Cursor);
            WorstPixelError=FMath::Max(WorstPixelError,Error);
            DragWorks&=Projected&&Error<.05;
        }
        DragWorks&=!CameraFocus.Equals(StartFocus,.01);
        const FTransform Released=Camera->GetComponentTransform();
        for(int32 I=0;I<20;++I) ApplyCameraInput(Idle,Dt);
        StopsImmediately&=Released.Equals(Camera->GetComponentTransform(),.000001);
        ++DragCases;
    }
    Check(TEXT("mouse drag keeps the grabbed terrain point under the cursor at every zoom orbit tilt and frame rate"),DragWorks);
    Check(TEXT("camera stops on mouse release with no residual movement"),StopsImmediately);
    UE_LOG(LogTemp,Display,TEXT("Camera drag audit: %d cases, max screen error %.6f px."),DragCases,WorstPixelError);

    bool EdgeWorks=true,EdgeStops=true;
    // Sample the free parts of the edges above the command dock and beside the build bar.
    for(FVector2D Edge:{FVector2D(1,Idle.Size.Y*.22),FVector2D(Idle.Size.X-1,Idle.Size.Y*.5),
        FVector2D(Idle.Size.X*.5,1),FVector2D(Idle.Size.X*.90,Idle.Size.Y-1)}) {
        ResetView(7000,55,105);
        auto Input=Idle;Input.Cursor=Edge;
        ApplyCameraInput(Input,1.f/60);
        EdgeWorks&=FVector::Distance(CameraFocus,MapCenter)>1;
        const FTransform Stopped=Camera->GetComponentTransform();
        for(int32 I=0;I<20;++I) ApplyCameraInput(Idle,1.f/60);
        EdgeStops&=Stopped.Equals(Camera->GetComponentTransform(),.000001);
    }
    Check(TEXT("all four mouse edges move the camera on the first frame without capture"),EdgeWorks);
    Check(TEXT("leaving the mouse edge stops the camera on the first frame"),EdgeStops);

    ResetView(7000,55,105);
    auto Input=Idle;Input.Keys=FVector2D(1,1);Input.Wheel=1;
    ApplyCameraInput(Input,1.f/60);
    const bool KeysAndZoom=!CameraFocus.Equals(MapCenter,.01)&&CameraZoom==6580;
    const FTransform Stopped=Camera->GetComponentTransform();
    for(int32 I=0;I<20;++I) ApplyCameraInput(Idle,1.f/60);
    Check(TEXT("keyboard pan and wheel zoom respond immediately and stop without easing"),KeysAndZoom&&Stopped.Equals(Camera->GetComponentTransform(),.000001));

    for(int32 I=0;I<300;++I) ApplyCameraInput(Input,1.f/30);
    Check(TEXT("camera pan and zoom retain map bounds"),FMath::Abs(CameraFocus.X-MapCenter.X)<=PanLimit.X&&
        FMath::Abs(CameraFocus.Y)<=PanLimit.Y&&CameraZoom==MinCameraZoom);

    const FVector2D PanDirections[]={FVector2D(-1,0),FVector2D(1,0),FVector2D(0,-1),FVector2D(0,1)};
    bool KeysStopAtBounds=true,DragStopsAtBounds=true;
    for(double Zoom:{MinCameraZoom,7000.,MaxCameraZoom})for(const FVector2D& Direction:PanDirections) {
        ResetView(Zoom,55,90);
        Input=Idle;Input.Keys=Direction;
        for(int32 I=0;I<300;++I) ApplyCameraInput(Input,.05f);
        const FVector Boundary=MapCenter+FVector(Direction.X*PanLimit.X,-Direction.Y*PanLimit.Y,0);
        KeysStopAtBounds&=CameraFocus.Equals(Boundary,.01);

        auto Drag=Idle;Drag.Dragging=true;
        ApplyCameraInput(Drag,.05f);
        Drag.Cursor+=FVector2D(-Direction.X*Idle.Size.X,Direction.Y*Idle.Size.Y)*.30;
        ApplyCameraInput(Drag,.05f);
        DragStopsAtBounds&=CameraFocus.Equals(Boundary,.01);
    }
    Check(TEXT("keyboard pan reaches and stops at all four mission limits at every zoom"),KeysStopAtBounds);
    Check(TEXT("mouse drag cannot pull the focus beyond any mission limit"),DragStopsAtBounds);

    if(IsDesertMission()) {
        const FVector PassOffset(875.,4650.,7550.);
        Check(TEXT("desert camera starts with the second mission's field of view, tilt, yaw and distance"),
            Camera->FieldOfView==47.f&&SavedOrbit.Equals(PassOffset.Rotation(),.01)&&
            FMath::IsNearlyEqual(SavedZoom,PassOffset.Size(),.01));
        ResetView(7000.,SavedOrbit.Pitch,SavedOrbit.Yaw);
        Input=Idle;Input.Wheel=-24.;
        ApplyCameraInput(Input,1.f/60);
        Check(TEXT("desert camera stops at the second mission's far zoom limit"),CameraZoom==9200.);

        ResetView(MinCameraZoom,SavedOrbit.Pitch,SavedOrbit.Yaw);
        const FVector Offset=CameraOrbit.Vector()*CameraZoom;
        const auto CanInspect=[&](const FVector& Point) {
            CameraFocus=FVector(Point.X,Point.Y,SavedFocus.Z);
            ClampCameraFocus();
            Camera->SetWorldLocation(CameraFocus+Offset);
            PC->PlayerCameraManager->UpdateCamera(0);
            FVector2D Pixel;
            return PC->ProjectWorldLocationToScreen(Point,Pixel)&&
                Pixel.X>=0.&&Pixel.X<Idle.Size.X&&Pixel.Y>=0.&&Pixel.Y<Idle.Size.Y;
        };
        bool PlayableAreaVisible=true;
        for(const auto& Pad:Pads)PlayableAreaVisible&=CanInspect(Pad.Position);
        for(float X:{MapEntranceX,MissionLength()})for(int32 Route:{0,1})
            PlayableAreaVisible&=CanInspect(WorldAt(X,RoadCenter(X,Route)));
        Check(TEXT("all desert foundations and both ends of each road remain visible at minimum zoom"),PlayableAreaVisible);
    }

    CameraFocus=SavedFocus;CameraOrbit=SavedOrbit;CameraZoom=SavedZoom;
    CameraDragging=false;CameraDragSize=FIntPoint::ZeroValue;
    Camera->SetWorldTransform(SavedTransform);
    PC->PlayerCameraManager->UpdateCamera(0);
}
