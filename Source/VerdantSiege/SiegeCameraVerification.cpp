#include "SiegeWorld.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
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
    const bool Summer=IsSummerPass();
    const int32 Views=Summer?4:2;
    constexpr EAntiAliasingMethod Profiles[]={AAM_FXAA,AAM_TemporalAA,AAM_TSR};
    constexpr int32 ProfileCount=UE_ARRAY_COUNT(Profiles);
    const int32 DayPasses=Views*ProfileCount;
    const int32 ExtraViews=Summer?4:0;
    const int32 PassCount=DayPasses+ExtraViews;
    static int32 Pass=0,Frame=0;
    static FVector Origin,Right;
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
    const bool Rain=ExtraPass&&Pass==PassCount-1;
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
            Focus=WorldAt(-385,3230,125);
            Offset=FVector(940,2910,5510);
        } else if(View==6) {
            Focus=WorldAt(3790,3290,80);
            Offset=FVector(620,2560,5790);
        } else if(Rain) {
            SetRainyWeather(true);
            UpdateWeather(SurfaceSoakSeconds);
            Focus=WorldAt(3170,2870,178);
            Offset=FVector(615,3790,8940);
        }
        if(IsRockyDesert()) {
            if(View==0) {
                Focus=FVector(3120.,-145.,100.);
                Offset=FVector(1490,5050,6660);
            } else {
                const FVector Eye=WorldAt(2310.f,RoadCenter(2310.f,0)+760.f,249.f);
                Focus=FVector(5680.f,RoadCenter(5680.f,0)+1535.f,Eye.Z-70.f);
                Offset=Eye-Focus;
            }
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
    if(Sample>=0&&Sample<CaptureFrames) {
        Camera->SetWorldLocation(Origin+Right*(Step*Sample));
        FScreenshotRequest::RequestScreenshot(Dir/FString::Printf(TEXT("View%d_AA%d_%02d.png"),View,Method,Sample),false,false);
    }
    // Leave a frame for the final screenshot before changing method or exiting.
    if(++Frame>=Warmup+CaptureFrames+1) {
        Frame=0;
        if(++Pass>=PassCount) {
            UE_LOG(LogTemp,Display,TEXT("Vegetation motion review complete: %d frames across %d views."),
                PassCount*CaptureFrames,Views+ExtraViews);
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
    const auto ResetView=[&](double Zoom,double Pitch,double Yaw) {
        CameraFocus=FVector(TerrainCenterX,0,0);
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

    bool DragWorks=true,StopsImmediately=true;
    double WorstPixelError=0;
    int32 DragCases=0;
    for(double Zoom:{3600.,7000.,9200.})for(double Pitch:{30.,55.,76.})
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
    for(FVector2D Edge:{FVector2D(1,Idle.Size.Y*.5),FVector2D(Idle.Size.X-1,Idle.Size.Y*.5),
        FVector2D(Idle.Size.X*.5,1),FVector2D(Idle.Size.X*.5,Idle.Size.Y-1)}) {
        ResetView(7000,55,105);
        auto Input=Idle;Input.Cursor=Edge;
        ApplyCameraInput(Input,1.f/60);
        EdgeWorks&=FVector::Distance(CameraFocus,FVector(TerrainCenterX,0,0))>1;
        const FTransform Stopped=Camera->GetComponentTransform();
        for(int32 I=0;I<20;++I) ApplyCameraInput(Idle,1.f/60);
        EdgeStops&=Stopped.Equals(Camera->GetComponentTransform(),.000001);
    }
    Check(TEXT("all four mouse edges move the camera on the first frame without capture"),EdgeWorks);
    Check(TEXT("leaving the mouse edge stops the camera on the first frame"),EdgeStops);

    ResetView(7000,55,105);
    auto Input=Idle;Input.Keys=FVector2D(1,1);Input.Wheel=1;
    ApplyCameraInput(Input,1.f/60);
    const bool KeysAndZoom=!CameraFocus.Equals(FVector(TerrainCenterX,0,0),.01)&&CameraZoom==6580;
    const FTransform Stopped=Camera->GetComponentTransform();
    for(int32 I=0;I<20;++I) ApplyCameraInput(Idle,1.f/60);
    Check(TEXT("keyboard pan and wheel zoom respond immediately and stop without easing"),KeysAndZoom&&Stopped.Equals(Camera->GetComponentTransform(),.000001));

    for(int32 I=0;I<300;++I) ApplyCameraInput(Input,1.f/30);
    Check(TEXT("camera pan and zoom retain map bounds"),FMath::Abs(CameraFocus.X-TerrainCenterX)<=900&&FMath::Abs(CameraFocus.Y)<=650&&CameraZoom>=3600&&CameraZoom<=9200);

    bool StopsAtLeftBound=true;
    for(double Zoom:{3600.,7000.,9200.}) {
        ResetView(Zoom,55,90);
        Input=Idle;Input.Keys=FVector2D(-1,0);
        for(int32 I=0;I<300;++I) ApplyCameraInput(Input,.05f);
        StopsAtLeftBound&=CameraFocus.X==TerrainCenterX-900;
    }
    Check(TEXT("camera stops at the original left pan limit at every zoom"),StopsAtLeftBound);

    CameraFocus=SavedFocus;CameraOrbit=SavedOrbit;CameraZoom=SavedZoom;
    CameraDragging=false;CameraDragSize=FIntPoint::ZeroValue;
    Camera->SetWorldTransform(SavedTransform);
    PC->PlayerCameraManager->UpdateCamera(0);
}
