#include "SiegeWorld.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"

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

    CameraFocus=SavedFocus;CameraOrbit=SavedOrbit;CameraZoom=SavedZoom;
    CameraDragging=false;CameraDragSize=FIntPoint::ZeroValue;
    Camera->SetWorldTransform(SavedTransform);
    PC->PlayerCameraManager->UpdateCamera(0);
}
