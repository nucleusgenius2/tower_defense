#include "SiegeWorld.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"

void ASiegeGameMode::RenderBuildIcons() {
 if(IconsReady||Pads.IsEmpty())return;
 // Let each preview exist for a full frame before capture so its material's
 // deferred uniform updates have reached the renderer.
 static int32 Pass=0,OldKind=0,OldLevel=1,CaptureRetries=0;static FVector OldPosition;
 static AActor* View=nullptr;static USceneCaptureComponent2D* Capture=nullptr;
 static UTextureRenderTarget2D* RT=nullptr;
 auto Prepare=[&](int32 Kind){
  Pads[0].Position=FVector(100000,100000,0);Pads[0].Kind=Kind;Pads[0].Level=1;CreateTower(0);Pads[0].Position=OldPosition;
  Capture->ClearShowOnlyComponents();for(auto* C:Pads[0].Parts)Capture->ShowOnlyComponent(C);
 };
 if(Pass==0){
  OldKind=Pads[0].Kind;OldLevel=Pads[0].Level;OldPosition=Pads[0].Position;
  View=GetWorld()->SpawnActor<AActor>();Capture=NewObject<USceneCaptureComponent2D>(View);View->SetRootComponent(Capture);Capture->RegisterComponent();
  Capture->bCaptureEveryFrame=false;Capture->bCaptureOnMovement=false;Capture->ProjectionType=ECameraProjectionMode::Orthographic;Capture->OrthoWidth=275;
  Capture->CaptureSource=ESceneCaptureSource::SCS_FinalColorLDR;Capture->PrimitiveRenderMode=ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
  FVector Target(100000,100000,114),Eye=Target+FVector(360,440,590);Capture->SetWorldLocation(Eye);Capture->SetWorldRotation((Target-Eye).Rotation());
  Capture->PostProcessBlendWeight=1;
  Capture->PostProcessSettings.bOverride_AutoExposureMethod=true;Capture->PostProcessSettings.AutoExposureMethod=AEM_Manual;
  Capture->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure=true;Capture->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure=false;
  Capture->PostProcessSettings.bOverride_AutoExposureBias=true;Capture->PostProcessSettings.AutoExposureBias=0;
  RT=NewObject<UTextureRenderTarget2D>(this);RT->ClearColor=FLinearColor(.025f,.032f,.035f);RT->InitAutoFormat(256,256);RT->UpdateResourceImmediate();Capture->TextureTarget=RT;
  Prepare(0);Pass=1;return;
 }
 Capture->CaptureScene();TArray<FColor> Pixels;RT->GameThread_GetRenderTargetResource()->ReadPixels(Pixels);
 int32 DetailPixels=0;
 if(Pixels.Num()==256*256){
  const FColor Background=Pixels[0];
  for(const auto& Pixel:Pixels)if(FMath::Max3(FMath::Abs(int32(Pixel.R)-Background.R),FMath::Abs(int32(Pixel.G)-Background.G),FMath::Abs(int32(Pixel.B)-Background.B))>20)++DetailPixels;
 }
 if(DetailPixels<64&&++CaptureRetries<4)return;
 if(DetailPixels>=64){
  for(auto& Pixel:Pixels)Pixel.A=255;
  auto* T=UTexture2D::CreateTransient(256,256,PF_B8G8R8A8);auto& Bulk=T->GetPlatformData()->Mips[0].BulkData;FMemory::Memcpy(Bulk.Lock(LOCK_READ_WRITE),Pixels.GetData(),Pixels.Num()*4);Bulk.Unlock();T->SRGB=true;T->NeverStream=true;T->Filter=TF_Bilinear;T->UpdateResource();Resources.Add(T);UIAssets[Pass-1]=T;
 }
 // A delayed scene capture must never replace a ready icon with a blank image.
 CaptureRetries=0;
 if(Pass<TowerTypes){Prepare(Pass);++Pass;return;}
 Pads[0].Kind=OldKind;Pads[0].Level=OldLevel;Pads[0].Position=OldPosition;CreateTower(0);View->Destroy();IconsReady=true;
}
