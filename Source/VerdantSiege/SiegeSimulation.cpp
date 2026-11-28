#include "SiegeWorld.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Async/ParallelFor.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/PlatformTime.h"
#include "HAL/IConsoleManager.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "Engine/TextureCube.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif

ASiegeGameMode::ASiegeGameMode() {
    PrimaryActorTick.bCanEverTick=true;HUDClass=ASiegeHUD::StaticClass();DefaultPawnClass=nullptr;
    Crowd=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Horde"));
    Crowd->SetCollisionEnabled(ECollisionEnabled::NoCollision);Crowd->SetCastShadow(false);Crowd->NumCustomDataFloats=1;
    Crowd->SetRemoveSwap();
    Corpses=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Corpses"));
    Corpses->SetCollisionEnabled(ECollisionEnabled::NoCollision);Corpses->SetCastShadow(false);Corpses->NumCustomDataFloats=1;
    WeaponFX=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("SourceWeaponEffects"));WeaponFX->SetCollisionEnabled(ECollisionEnabled::NoCollision);WeaponFX->SetCastShadow(false);WeaponFX->NumCustomDataFloats=2;
}

void ASiegeGameMode::BeginPlay() {
    Super::BeginPlay();
    SetActorHiddenInGame(false);
    auto* Plane=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Plane.Plane"));Crowd->SetStaticMesh(Plane);Corpses->SetStaticMesh(Plane);WeaponFX->SetStaticMesh(Plane);
    CreateMaterials();CreateTerrain();CreateScenery();CreateVegetation();RebuildNavigation();
    auto* Sun=GetWorld()->SpawnActor<ADirectionalLight>();Sun->GetLightComponent()->SetMobility(EComponentMobility::Movable);Sun->SetActorRotation(FRotator(-41,-37,0));
    auto* SunC=CastChecked<UDirectionalLightComponent>(Sun->GetLightComponent());SunC->SetMobility(EComponentMobility::Movable);SunC->SetIntensity(3.5f);SunC->SetLightColor(FLinearColor(1,.96f,.87f));SunC->DynamicShadowDistanceMovableLight=11000;SunC->DynamicShadowCascades=4;SunC->ShadowBias=.22f;
    auto* Sky=GetWorld()->SpawnActor<ASkyLight>();auto* SC=Sky->GetLightComponent();SC->SetMobility(EComponentMobility::Movable);SC->SourceType=SLS_SpecifiedCubemap;SC->Cubemap=LoadObject<UTextureCube>(nullptr,TEXT("/Engine/EngineResources/GrayLightTextureCube.GrayLightTextureCube"));SC->SetIntensity(.42f);SC->SetLightColor(FLinearColor(.77f,.85f,1));SC->RecaptureSky();
    auto* View=GetWorld()->SpawnActor<AActor>();Camera=NewObject<UCameraComponent>(View);View->SetRootComponent(Camera);Camera->RegisterComponent();
    Camera->ProjectionMode=ECameraProjectionMode::Perspective;Camera->FieldOfView=47;Camera->bConstrainAspectRatio=false;
    Camera->bOverrideAspectRatioAxisConstraint=true;Camera->SetAspectRatioAxisConstraint(AspectRatio_MaintainXFOV);
    FVector Eye(3150,4000,5700),Target(2400,0,0);Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Target-Eye).Rotation());
    Camera->PostProcessSettings.bOverride_AutoExposureMethod=true;Camera->PostProcessSettings.AutoExposureMethod=EAutoExposureMethod::AEM_Manual;
    Camera->PostProcessSettings.bOverride_AutoExposureBias=true;Camera->PostProcessSettings.AutoExposureBias=0;
    Camera->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure=true;Camera->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure=false;
    Camera->PostProcessSettings.bOverride_VignetteIntensity=true;Camera->PostProcessSettings.VignetteIntensity=.18f;
    Camera->PostProcessSettings.bOverride_BloomIntensity=true;Camera->PostProcessSettings.BloomIntensity=.38f;
    Camera->PostProcessSettings.bOverride_AmbientOcclusionIntensity=true;Camera->PostProcessSettings.AmbientOcclusionIntensity=.8f;
    Camera->PostProcessSettings.bOverride_AmbientOcclusionRadius=true;Camera->PostProcessSettings.AmbientOcclusionRadius=95;
    auto* PC=GetWorld()->GetFirstPlayerController();PC->bShowMouseCursor=true;PC->SetViewTarget(View);
    FInputModeGameAndUI Input;Input.SetHideCursorDuringCapture(false);PC->SetInputMode(Input);
    Notice=TEXT("Выберите площадку на террасе и постройте оборону.");NoticeTime=9;
    VerifyMode=FParse::Param(FCommandLine::Get(),TEXT("SiegeVerify"))||FParse::Param(FCommandLine::Get(),TEXT("SiegeReview"));
    if(FParse::Param(FCommandLine::Get(),TEXT("SiegeVerify"))) {
        if(auto* Limit=IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS")))Limit->Set(0.f,ECVF_SetByCode);
    }
    if(FParse::Param(FCommandLine::Get(),TEXT("SiegeStress"))) {Stress=true;Lives=1000000;Gold=99999;SpawnHorde(8000,true);}
    UE_LOG(LogTemp,Display,TEXT("Verdant Siege ready: 18 concrete platforms, %d navigation cells, continuous eroded terrain."),NX*NY);
}

int32 ASiegeGameMode::Cell(FVector2f P) const {
    int32 X=FMath::Clamp(FMath::FloorToInt(P.X/Grid),0,NX-1),Y=FMath::Clamp(FMath::FloorToInt((P.Y+800)/Grid),0,NY-1);return Y*NX+X;
}

void ASiegeGameMode::RebuildNavigation() {
    Distance.Init(MAX_int32,NX*NY);Blocked.SetNum(NX*NY);Directions.Init(FVector2f(0,0),NX*NY);Heads.Init(-1,NX*NY);
    TArray<int32> Queue;Queue.Reserve(NX*NY);
    for(int32 Y=0;Y<NY;++Y)for(int32 X=0;X<NX;++X) {
        int32 I=Y*NX+X;float WX=(X+.5f)*Grid,WY=(Y+.5f)*Grid-800;
        Blocked[I]=!Walkable(WX,WY,21);
        if(!Blocked[I] && X==NX-3) {Distance[I]=0;Queue.Add(I);}
    }
    // One goal field for the whole horde. No per-unit A* searches.
    const int32 DX[]={1,-1,0,0},DY[]={0,0,1,-1};
    for(int32 Q=0;Q<Queue.Num();++Q) {
        int32 I=Queue[Q],X=I%NX,Y=I/NX;
        for(int32 D=0;D<4;++D) {
            int32 XX=X+DX[D],YY=Y+DY[D];if(XX<0||XX>=NX||YY<0||YY>=NY)continue;
            int32 J=YY*NX+XX;if(Blocked[J]||Distance[J]!=MAX_int32)continue;
            Distance[J]=Distance[I]+1;Queue.Add(J);
        }
    }
    for(int32 Y=1;Y<NY-1;++Y)for(int32 X=1;X<NX-1;++X) {
        int32 I=Y*NX+X;if(Blocked[I]||Distance[I]==MAX_int32)continue;
        FVector2f V(0,0);int32 Best=Distance[I];
        for(int32 DY2=-1;DY2<=1;++DY2)for(int32 DX2=-1;DX2<=1;++DX2) {
            if(!DX2&&!DY2)continue;int32 J=(Y+DY2)*NX+X+DX2;
            if(Blocked[J] || (DX2&&DY2&&(Blocked[Y*NX+X+DX2]||Blocked[(Y+DY2)*NX+X])))continue;
            if(Distance[J]<Best){Best=Distance[J];V=FVector2f(DX2,DY2);}else if(Distance[J]==Best)V+=FVector2f(DX2,DY2);
        }
        Directions[I]=V.GetSafeNormal();
    }
}

void ASiegeGameMode::SpawnHorde(int32 Count,bool AcrossMap) {
    FRandomStream Rng(519+TotalSpawned);TArray<FTransform> Added;Added.Reserve(Count);
    for(int32 I=0;I<Count;++I) {
        if(Orcs.Num()>=16000)break;
        FSiegeOrc O;O.Phase=Rng.FRandRange(0,80);O.Health=60+Wave*7;
        for(int32 Try=0;Try<200;++Try) {
            O.Position=FVector2f(AcrossMap?Rng.FRandRange(55,4500):Rng.FRandRange(45,110),Rng.FRandRange(-400,400));
            int32 C=Cell(O.Position);if(!Blocked[C] && Distance[C]!=MAX_int32 && Walkable(O.Position.X,O.Position.Y,21))break;
        }
        if(!Walkable(O.Position.X,O.Position.Y,21))continue;
        Orcs.Add(O);Added.Add(FTransform(FRotator::ZeroRotator,WorldAt(O.Position.X,O.Position.Y,17),FVector(.60f,.60f,.60f)));++Alive;++TotalSpawned;
    }
    int32 First=Crowd->GetInstanceCount();Crowd->AddInstances(Added,false,false);
    for(int32 I=0;I<Added.Num();++I)Crowd->SetCustomDataValue(First+I,0,Orcs[First+I].Phase,false);
    Crowd->MarkRenderStateDirty();
}

void ASiegeGameMode::StartWave() {
    if(Finished||Stress||WaveRemaining>0||Alive>0)return;
    if(Wave>=10)return;
    ++Wave;WaveRemaining=150+Wave*Wave*38;SpawnClock=0;
    Notice=FString::Printf(TEXT("ВОЛНА %02d  /  приближается %d орков"),Wave,WaveRemaining);NoticeTime=4;
}

bool ASiegeGameMode::Build(int32 Pad,int32 Kind) {
    const int32 Costs[]={120,220,180};
    if(!Pads.IsValidIndex(Pad)||Kind<0||Kind>2||Pads[Pad].Kind>=0||Finished)return false;
    if(Gold<Costs[Kind]){Notice=TEXT("Недостаточно золота для этой башни.");NoticeTime=2;return false;}
    Gold-=Costs[Kind];Pads[Pad].Kind=Kind;Pads[Pad].Level=1;Pads[Pad].Cooldown=.1f;CreateTower(Pad);return true;
}
void ASiegeGameMode::Upgrade(int32 Pad) {
    if(!Pads.IsValidIndex(Pad)||Finished)return;auto& P=Pads[Pad];
    if(P.Kind<0||P.Level>=3)return;int32 Cost=100*P.Level;
    if(Gold<Cost){Notice=TEXT("Недостаточно золота для улучшения.");NoticeTime=2;return;}
    Gold-=Cost;++P.Level;CreateTower(Pad);
}
void ASiegeGameMode::Sell(int32 Pad) {
    if(!Pads.IsValidIndex(Pad)||Finished)return;auto& P=Pads[Pad];if(P.Kind<0)return;
    const int32 Costs[]={120,220,180};Gold+=FMath::FloorToInt((Costs[P.Kind]+(P.Level==2?100:P.Level==3?300:0))*.7f);
    P.Kind=-1;P.Level=1;CreateTower(Pad);
}
void ASiegeGameMode::Reset() {
    Orcs.Reset();Crowd->ClearInstances();Corpses->ClearInstances();CorpseCursor=0;Effects.Reset();Numbers.Reset();
    for(int32 I=0;I<Pads.Num();++I){Pads[I].Kind=-1;Pads[I].Level=1;CreateTower(I);}
    Gold=600;Lives=100;Wave=Kills=Alive=WaveRemaining=TotalSpawned=Leaks=0;Finished=Stress=Paused=false;Speed=1;Selected=-1;Intermission=0;
}
void ASiegeGameMode::SetSpeed(){Speed=Speed==1?2:Speed==2?3:1;}

void ASiegeGameMode::Damage(int32 I,float Amount,int32 Kind) {
    auto& O=Orcs[I];if(!O.Alive)return;
    int32 Actual=FMath::Min(FMath::CeilToInt(O.Health),FMath::RoundToInt(Amount));O.Health-=Amount;
    if(Numbers.Num()<130)Numbers.Add({WorldAt(O.Position.X,O.Position.Y,45),.65f,Actual});
    if(Kind==2)O.Slow=2.2f;
    if(O.Health<=0) {
        O.Alive=false;--Alive;++Kills;Gold+=2;
        FTransform T(FRotator(0,O.Phase*71,0),WorldAt(O.Position.X,O.Position.Y,15),FVector(.57f,.57f,.57f));
        if(Corpses->GetInstanceCount()<600)Corpses->AddInstance(T);else{Corpses->UpdateInstanceTransform(CorpseCursor,T,false,true,true);CorpseCursor=(CorpseCursor+1)%600;}
    }
}

void ASiegeGameMode::Simulate(float Dt) {
    const double Start=FPlatformTime::Seconds();
    Heads.Init(-1,NX*NY);
    for(int32 I=0;I<Orcs.Num();++I)if(Orcs[I].Alive){int32 C=Cell(Orcs[I].Position);Orcs[I].Next=Heads[C];Heads[C]=I;}
    NextPositions.SetNumUninitialized(Orcs.Num());
    ParallelFor(Orcs.Num(),[&](int32 I){
        auto& O=Orcs[I];if(!O.Alive)return;
        int32 C=Cell(O.Position),X=C%NX,Y=C/NX;
        FVector2f Nav=Directions[C],Dir=Nav;
        Dir.Y+=(FMath::Sin(O.Phase*1.77f)*250-O.Position.Y)*.0008f;Dir.Normalize();
        FVector2f Separation(0,0);int32 Seen=0;
        for(int32 DY=-1;DY<=1;++DY)for(int32 DX=-1;DX<=1;++DX) {
            if(X+DX<0||X+DX>=NX||Y+DY<0||Y+DY>=NY)continue;
            int32 J=Heads[(Y+DY)*NX+X+DX];
            for(int32 N=0;J>=0 && N<18 && Seen<45;++N,J=Orcs[J].Next) {
                if(I==J)continue;FVector2f D=O.Position-Orcs[J].Position;float D2=D.SizeSquared();
                if(D2<32*32 && D2>.1f){Separation+=D*(1/FMath::Sqrt(D2)-1/32.f);++Seen;}
            }
        }
        O.Slow=FMath::Max(0.f,O.Slow-Dt);float Velocity=(O.Slow>0?49:106)*(1+.10f*FMath::Sin(O.Phase));
        FVector2f Desired=Dir*Velocity+Separation*39;
        O.Velocity=FMath::Lerp(O.Velocity,Desired,FMath::Min(1.f,Dt*8));
        FVector2f P=O.Position+O.Velocity*Dt;
        if(!Walkable(P.X,P.Y,18)) {
            FVector2f Forward=O.Position+Nav*Velocity*Dt;
            if(Walkable(Forward.X,Forward.Y,18))P=Forward;
            else {P=O.Position;O.Velocity=FVector2f(0,0);}
        }
        NextPositions[I]=P;
    });
    for(int32 I=Orcs.Num()-1;I>=0;--I) {
        auto& O=Orcs[I];if(!O.Alive)continue;O.Position=NextPositions[I];
        if(O.Position.X>4670) {
            if(Stress){O.Position.X=65;O.Position.Y=FMath::Clamp(O.Position.Y,-330.f,330.f);}
            else {O.Alive=false;--Alive;++Leaks;Lives=FMath::Max(0,Lives-1);}
        }
    }
    SimMilliseconds=(FPlatformTime::Seconds()-Start)*1000;
}

void ASiegeGameMode::UpdateCrowd() {
    // Compact dead slots between frames; GPU instances retain one index per body.
    for(int32 I=Orcs.Num()-1;I>=0;--I)if(!Orcs[I].Alive) {
        int32 Last=Orcs.Num()-1;Crowd->RemoveInstance(I);Orcs.RemoveAtSwap(I,1,EAllowShrinking::No);
        // Both CPU records and GPU instances use swap removal.
        if(I<Last)Crowd->SetCustomDataValue(I,0,Orcs[I].Phase,false);
    }
    Transforms.SetNumUninitialized(Orcs.Num());
    for(int32 I=0;I<Orcs.Num();++I) {
        const auto& O=Orcs[I];float Angle=FMath::RadiansToDegrees(FMath::Atan2(O.Velocity.Y,O.Velocity.X));
        float Bob=FMath::Sin(GameTime*18+O.Phase)*1.5f;
        Transforms[I]=FTransform(FRotator(0,Angle-90,0),WorldAt(O.Position.X,O.Position.Y,7+Bob),FVector(.84f,.84f,.84f));
    }
    if(Transforms.Num())Crowd->BatchUpdateInstancesTransforms(0,Transforms,false,true,true);
}

void ASiegeGameMode::UpdateTowers(float Dt) {
    for(auto& P:Pads) {
        if(P.Kind<0)continue;P.Cooldown-=Dt;if(P.Cooldown>0)continue;
        float Range=TowerRange(P.Kind,P.Level);int32 Target=-1;float Best=-1;
        for(int32 I=0;I<Orcs.Num();++I) {
            const auto& O=Orcs[I];if(!O.Alive)continue;
            if(FVector2f::DistSquared(FVector2f(P.Position.X,P.Position.Y),O.Position)>Range*Range)continue;
            if(O.Position.X>Best){Best=O.Position.X;Target=I;}
        }
        if(Target<0)continue;
        FVector Destination=WorldAt(Orcs[Target].Position.X,Orcs[Target].Position.Y,40),Muzzle=P.Position+FVector(0,0,145);
        float Angle=FMath::RadiansToDegrees(FMath::Atan2(Destination.Y-P.Position.Y,Destination.X-P.Position.X));
        if(P.Head)P.Head->SetWorldRotation(FRotator(0,Angle,0));
        const float Rate[]={.19f,1.65f,.72f};P.Cooldown=Rate[P.Kind]/(1+(P.Level-1)*.27f);
        float Life=P.Kind==1?.65f:P.Kind==2?.5f:.085f;
        Effects.Add({Muzzle,Destination,Life,Life,P.Kind,P.Kind==1?64.f*P.Level:0.f});
        if(P.Kind==0){FVector Dir=(Destination-Muzzle).GetSafeNormal();Effects.Add({Muzzle+Dir*135,Destination,.067f,.067f,3});}
        if(P.Kind==0)Damage(Target,30*P.Level,0);
        else if(P.Kind==2) {
            FVector2f Center=Orcs[Target].Position;int32 Chained=0;
            for(int32 I=0;I<Orcs.Num()&&Chained<12+P.Level*6;++I)if(Orcs[I].Alive&&FVector2f::DistSquared(Orcs[I].Position,Center)<FMath::Square(210.f)) {
                Effects.Add({Destination,WorldAt(Orcs[I].Position.X,Orcs[I].Position.Y,40),.5f,.5f,2});Damage(I,17*P.Level,2);++Chained;
            }
        }
    }
}

bool ASiegeGameMode::ScreenToWorld(FVector2D Screen,FVector2D& Out) const {
    auto* PC=GetWorld()->GetFirstPlayerController();FVector Origin,Direction;
    if(!PC->DeprojectScreenPositionToWorld(Screen.X,Screen.Y,Origin,Direction)||FMath::Abs(Direction.Z)<.01f)return false;
    FVector P=Origin+Direction*(-Origin.Z/Direction.Z);Out=FVector2D(P.X,P.Y);return true;
}

void ASiegeGameMode::Tick(float Dt) {
    Super::Tick(Dt);FrameMilliseconds=FMath::Lerp(FrameMilliseconds,Dt*1000,.04f);NoticeTime=FMath::Max(0.f,NoticeTime-Dt);
#if WITH_EDITOR
    if(!IconsReady&&(!GShaderCompilingManager||!GShaderCompilingManager->IsCompiling()))RenderBuildIcons();
#else
    if(!IconsReady)RenderBuildIcons();
#endif
    auto* PC=GetWorld()->GetFirstPlayerController();
    if(PC->WasInputKeyJustPressed(EKeys::SpaceBar))StartWave();
    if(PC->WasInputKeyJustPressed(EKeys::P))Paused=!Paused;
    if(PC->WasInputKeyJustPressed(EKeys::F))SetSpeed();
    if(PC->WasInputKeyJustPressed(EKeys::One))BuildKind=0;
    if(PC->WasInputKeyJustPressed(EKeys::Two))BuildKind=1;
    if(PC->WasInputKeyJustPressed(EKeys::Three))BuildKind=2;
    if(PC->WasInputKeyJustPressed(EKeys::U))Upgrade(Selected);
    if(PC->WasInputKeyJustPressed(EKeys::R))Reset();
    if(PC->WasInputKeyJustPressed(EKeys::Escape))Selected=-1;
    if(PC->WasInputKeyJustPressed(EKeys::F9)){Reset();Stress=true;Lives=1000000;Gold=99999;SpawnHorde(8000,true);}
    float Wheel=PC->GetInputAnalogKeyState(EKeys::MouseWheelAxis);
    FVector Focus(2400,0,0),ViewOffset=Camera->GetComponentLocation()-Focus;
    if(Wheel!=0){float Radius=FMath::Clamp(ViewOffset.Size()-Wheel*420,3600.f,9200.f);ViewOffset=ViewOffset.GetSafeNormal()*Radius;}
    float Orbit=(PC->IsInputKeyDown(EKeys::E)?1.f:0.f)-(PC->IsInputKeyDown(EKeys::Q)?1.f:0.f);
    if(Orbit!=0)ViewOffset=ViewOffset.RotateAngleAxis(Orbit*Dt*32,FVector::UpVector);
    float Tilt=(PC->IsInputKeyDown(EKeys::PageUp)?1.f:0.f)-(PC->IsInputKeyDown(EKeys::PageDown)?1.f:0.f);
    if(Tilt!=0){float Radius=ViewOffset.Size();FRotator R=ViewOffset.Rotation();R.Pitch=FMath::Clamp(R.Pitch+Tilt*Dt*22,30.f,76.f);ViewOffset=R.Vector()*Radius;}
    if(Wheel!=0||Orbit!=0||Tilt!=0){Camera->SetWorldLocation(Focus+ViewOffset);Camera->SetWorldRotation((-ViewOffset).Rotation());}
    if(!Paused&&!Finished) {
        float SimDt=FMath::Min(Dt,.05f)*Speed;GameTime+=SimDt;
        if(WaveRemaining>0) {
            SpawnClock+=SimDt;float Rate=55+Wave*18;
            int32 Batch=FMath::Min(WaveRemaining,FMath::FloorToInt(SpawnClock*Rate));
            if(Batch>0){SpawnHorde(Batch);WaveRemaining-=Batch;SpawnClock-=Batch/Rate;}
        }
        // Bounded substeps preserve collision constraints at 2x / 3x speed.
        int32 Steps=FMath::Max(1,FMath::CeilToInt(SimDt/.025f));
        for(int32 S=0;S<Steps;++S)Simulate(SimDt/Steps);
        UpdateTowers(SimDt);UpdateCrowd();
        UpdateWeaponFX(SimDt);
        for(int32 I=Numbers.Num()-1;I>=0;--I){Numbers[I].Life-=SimDt;Numbers[I].Position.Z+=SimDt*42;if(Numbers[I].Life<=0)Numbers.RemoveAtSwap(I);}
        if(!Stress&&Wave>0&&WaveRemaining==0&&Alive==0) {
            if(Intermission==0){Gold+=85+Wave*15;Notice=TEXT("Волна отражена. Укрепите террасы и начните следующую.");NoticeTime=6;Intermission=1;}
            if(Wave>=10)Finished=true;
        } else Intermission=0;
        if(Lives<=0)Finished=true;
    }
    if(VerifyMode)Verify();
}
