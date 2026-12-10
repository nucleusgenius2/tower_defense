#include "SiegeWorld.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/LocalFogVolumeComponent.h"
#include "Camera/CameraComponent.h"
#include "Engine/GameViewportClient.h"
#include "ProceduralMeshComponent.h"

namespace {
constexpr int32 HellcoreHaloStyle=35;
constexpr int32 KronexLaserStyle=36,KronexLaserHitStyle=39;
constexpr float KronexScanStyle=18.f,KronexScanSpotStyle=19.f;
constexpr int32 BossSparkStyle=40,BossSparksPerBurst=6,BossSparkBurstBudget=8;
constexpr int32 CannonTracerStyle=45,CannonWakeStyle=46;
constexpr float TankShotFirstFire=.24f,TankShotRepeat=1.27f,TankShotFlight=.28f;
constexpr float CannonWakeLife=.92f;
constexpr float TankShotWakeGlowLife=.31f,D04WakeGlowLife=.26f;
constexpr float TankShotPreviewLength=TankShotFirstFire+TankShotRepeat+TankShotFlight+CannonWakeLife;
constexpr float BossSparkLifetime=.24f;
constexpr int32 KronexImpactPalette=4;
const FLinearColor EnergyColors[]={FLinearColor(.75f,.25f,1),FLinearColor(.3f,.7f,1),
    FLinearColor(1,.2f,.2f),FLinearColor(1,.23f,.02f),FLinearColor(.025f,.69f,1.f)};
constexpr float MissileScale=3.2f;
constexpr double WakeInterval=1.0/120;
constexpr double WakeLifetime=1.16;
constexpr int32 MaxMissileWakes=48;
constexpr double WakeNoiseLength=600*MissileScale;
constexpr int32 ArtilleryWaveSides=48;
constexpr int32 ArtilleryWaveBands=9;
constexpr float ArtilleryWakeDelay=2.f/30.f;
const FLinearColor HellcoreLight(.34f,.68f,1.f);
// Flare1 is the authored exhaust anchor in Cruiser_Missile_small.s3o,
// after the S3O importer rotates and centers the model.
const FVector MissileFlare(-7.382991,0,1.209602);

void DrawMuzzleSmoke(const FSiegeEffect& Effect,const FVector& Direction,const FQuat& Billboard,
                     TArray<FTransform>& Instances,TArray<float>& CustomData) {
    struct FSmokeLayer {
        float Drag,Life,LifeSpread,Size,SizeSpread,Speed,SpeedSpread,Growth,Spread,Rise;
    };
    static constexpr FSmokeLayer Layers[]={
        {.94f,15.f,17.6f,14.19f,13.18f,3.6f,1.85f,2.11f,8.f,.05f},
        {.91f,13.f,7.92f,13.52f,23.65f,4.2f,1.32f,3.11f,9.f,.02f},
        {.90f,16.f,8.f,13.5f,6.f,1.2f,.75f,1.8f,18.f,.04f},
        {.94f,22.f,8.f,12.f,9.f,3.6f,1.2f,2.4f,14.f,.06f},
    };
    const float Age=FMath::Max(0.f,Effect.MaxLife-Effect.Life);
    const float Frames=Age*30.f;
    const bool bArtillery=Effect.Kind==FSiegeEffect::ArtilleryMuzzle;
    const float Scale=bArtillery?2.05f:.27f;
    constexpr float ArtillerySmokeDelayFrames=.25f*30.f;
    const float SmokeFrames=bArtillery?(Frames-ArtillerySmokeDelayFrames)*.68f:Frames*2.75f;
    const int32 PuffCount=bArtillery?16:1;
    FRandomStream Random(int32(GetTypeHash(Effect.A)));
    for(int32 Puff=0;Puff<PuffCount;++Puff) {
        const int32 LayerIndex=(Puff/2)%UE_ARRAY_COUNT(Layers);
        const FSmokeLayer& Layer=Layers[LayerIndex];
        const float Life=Layer.Life+Random.FRand()*Layer.LifeSpread;
        const float Size=Layer.Size+Random.FRand()*Layer.SizeSpread;
        const float Speed=Layer.Speed+Random.FRand()*Layer.SpeedSpread;
        const float Spread=Layer.Spread*(bArtillery?1.65f:1.f);
        const FVector Axis=Random.VRandCone(Direction,FMath::DegreesToRadians(Spread));
        const float Rotation=Random.FRandRange(-1.f,1.f)*(bArtillery?.47f:.12f);
        const float FrameOffset=bArtillery?Random.FRandRange(5.f,11.f):Random.FRandRange(0.f,5.f);
        const float PuffAge=SmokeFrames-(Puff>=8?1.25f:0.f);
        if(PuffAge<0.f||PuffAge>=Life)continue;

        const float Travel=(1.f-FMath::Pow(Layer.Drag,PuffAge))/(1.f-Layer.Drag);
        const float Rise=Layer.Rise*(PuffAge-Travel)/(1.f-Layer.Drag);
        const FVector At=Effect.A+Scale*(Axis*(3.f+Speed*Travel)+FVector::UpVector*Rise);
        const float Diameter=2.f*(Size+Layer.Growth*PuffAge)*Scale;
        const float Progress=PuffAge/Life;
        const float Frame=FMath::Lerp(FrameOffset,62.f,Progress);
        const FQuat Pose=Billboard*FQuat(FVector::UpVector,Rotation*(1.f+Progress));
        Instances.Emplace(Pose,At,FVector(Diameter/100.f,Diameter*.85f/100.f,1));
        CustomData.Append({bArtillery?4.f+LayerIndex:8.f,Progress,Frame});
    }
}

void DrawMachineGunFlash(const FSiegeEffect& Effect,const FVector& Direction,const FVector& Eye,
                         TArray<FTransform>& Instances,TArray<float>& CustomData) {
    const float Frames=FMath::Max(0.f,Effect.MaxLife-Effect.Life)*30.f;
    constexpr float Scale=.27f;
    const FQuat ViewPlane=FRotationMatrix::MakeFromXZ(Direction,(Eye-Effect.A).GetSafeNormal()).ToQuat();
    const FQuat SideA=FQuat(Direction, PI*.25f)*ViewPlane;
    const FQuat SideB=FQuat(Direction,-PI*.25f)*ViewPlane;
    auto FlashLayer=[&](float Length,float Radius,float Shrink,float Offset,float TTL,float Style) {
        const float Progress=Frames/(TTL*.42f);
        if(Progress>=1.f)return;
        const float Width=2.f*(Radius-Shrink*TTL*Progress)*Scale;
        const FVector Size(Length*Scale/100.f,Width/100.f,1);
        const FVector Center=Effect.A+Direction*((Length*.5f+Offset)*Scale);
        Instances.Emplace(SideA,Center,Size);
        Instances.Emplace(SideB,Center,Size);
        CustomData.Append({Style,Progress,0.f,Style,Progress,0.f});
    };
    FlashLayer(117.f,25.2f,1.575f,3.6f,9.f,0.f);
    FlashLayer(81.f,15.3f,.7875f,2.7f,7.f,1.f);
}

struct FMissilePathSample {
    FVector Position,Tangent;
};

FMissilePathSample SampleMissilePath(const FVector& A,const FVector& B,float T) {
    const FVector Delta=B-A;
    const double Height=FMath::Clamp(Delta.Size2D()*.17,42.,270.);
    // Tilt the arch toward the launcher so it climbs quickly and rounds out before impact.
    const double Lift=Height*FMath::Lerp(1.48,.52,double(T));
    const double Arch=4.*T*(1.-T);
    const FVector Position=A+Delta*T+FVector(0,0,Arch*Lift);
    const FVector Tangent=Delta+FVector(0,0,4.*(1.-2.*T)*Lift-Arch*Height*.96);
    return {Position,Tangent};
}

FTransform MissilePose(const FVector& A,const FVector& B,float T) {
    const auto [Position,Tangent]=SampleMissilePath(A,B,T);
    const FQuat Rotation=FRotationMatrix::MakeFromX(Tangent.GetSafeNormal(SMALL_NUMBER,FVector::ForwardVector)).ToQuat();
    return FTransform(Rotation,Position-Rotation.GetUpVector()*(MissileFlare.Z*MissileScale),FVector(MissileScale));
}

void RecordMissileWake(FSiegeEffect& E,const FVector& PreviousTarget,float Dt,double Now,
                       TMap<int32,TArray<FSiegeMissileWakePoint>>& Wakes,int32& NextId) {
    const double Start=FMath::Max(0.,double(E.MaxLife)-E.Life);
    const double End=Start+FMath::Min(Dt,E.Life);
    const double VisibleStart=FMath::Max(Start,Start+Dt-WakeLifetime);
    if(End<=VisibleStart)return;
    auto* Wake=Wakes.Find(E.VisualId);
    if(!Wake) {
        if(Wakes.Num()>=MaxMissileWakes)return;
        E.VisualId=++NextId;
        Wake=&Wakes.Add(E.VisualId);
    }
    auto AddPoint=[&](double Time) {
        const FVector Target=FMath::Lerp(PreviousTarget,E.B,FMath::Clamp((Time-Start)/Dt,0.,1.));
        const FTransform Pose=MissilePose(E.A,Target,float(FMath::Clamp(Time/E.MaxLife,0.,1.)));
        const FVector Position=Pose.TransformPosition(MissileFlare);
        const double Distance=Wake->IsEmpty()?0.:Wake->Last().Distance+FVector::Dist(Wake->Last().Position,Position);
        Wake->Add({Position,Now-Dt+Time-Start,Distance});
    };
    if(Wake->IsEmpty())AddPoint(VisibleStart);
    const double LastTime=Start+Wake->Last().Time-(Now-Dt);
    for(double Time=LastTime+WakeInterval;Time<End;Time+=WakeInterval) {
        if(Time>=VisibleStart)AddPoint(Time);
    }
    if(E.Life<=Dt&&End>LastTime)AddPoint(End);
}

void DrawMissileWakes(TMap<int32,TArray<FSiegeMissileWakePoint>>& Wakes,double Now,
                     UProceduralMeshComponent& Mesh) {
    constexpr int32 RingSides=FSiegeMissileWakePoint::RingSides;
    TArray<FVector> Vertices,Normals;
    TArray<int32> Indices;
    TArray<FVector2D> UV,AgeAndTaper,AxisXY,AxisZAndRadius;
    for(auto It=Wakes.CreateIterator();It;++It) {
        auto& Wake=It.Value();
        const double Cutoff=Now-WakeLifetime;
        if(Wake.IsEmpty()||Wake.Last().Time<=Cutoff) {It.RemoveCurrent();continue;}
        int32 Expired=0;
        while(Expired+1<Wake.Num()&&Wake[Expired+1].Time<=Cutoff)++Expired;
        if(Expired)Wake.RemoveAt(0,Expired,EAllowShrinking::No);
        if(Wake.Num()<2)continue;
        const double Seed=FMath::Frac(It.Key()*.61803398875);
        auto Age=[&](int32 Index){return FMath::Clamp((Now-Wake[Index].Time)/WakeLifetime,0.,1.);};
        auto Position=[&](int32 Index){return Wake[Index].Position+FVector(0,0,4*MissileScale*FMath::Square(Age(Index)));};
        FVector PreviousAxis=FVector::ForwardVector;
        FVector Side=FVector::RightVector;
        for(int32 I=0;I<Wake.Num();++I) {
            const FVector Center=Position(I);
            const FVector Path=Position(FMath::Min(I+1,Wake.Num()-1))-Position(FMath::Max(0,I-1));
            const FVector Axis=Path.GetSafeNormal(SMALL_NUMBER,PreviousAxis);
            Side=I==0?FRotationMatrix::MakeFromXZ(Axis,FVector::UpVector).GetUnitAxis(EAxis::Y):
                FQuat::FindBetweenNormals(PreviousAxis,Axis).RotateVector(Side);
            const FVector Up=FVector::CrossProduct(Axis,Side);
            PreviousAxis=Axis;
            const double Fraction=Age(I);
            const double Distance=Wake[I].Distance;
            const double Taper=FMath::SmoothStep(0.,38.,Distance-Wake[0].Distance)
                *FMath::SmoothStep(0.,18.,Wake.Last().Distance-Distance);
            const double Expansion=FMath::SmoothStep(.045,.66,Fraction);
            const double Radius=MissileScale*FMath::Lerp(3.35,13.8,Expansion)*FMath::Lerp(.65,1.,Taper);
            const double Along=Distance/WakeNoiseLength+Seed*13;
            const int32 Ring=Vertices.Num();
            for(int32 J=0;J<RingSides;++J) {
                const double Angle=2*PI*J/RingSides;
                const FVector Out=FMath::Cos(Angle)*Side+FMath::Sin(Angle)*Up;
                Vertices.Add(Center+Out*Radius);Normals.Add(Out);
                UV.Emplace(Along,Seed);AgeAndTaper.Emplace(Fraction,Taper);
                AxisXY.Emplace(Axis.X,Axis.Y);AxisZAndRadius.Emplace(Axis.Z,Radius/WakeNoiseLength);
                if(I>0) {
                    const int32 A=Ring+J;
                    const int32 B=Ring+(J+1)%RingSides;
                    Indices.Append({A-RingSides,A,B-RingSides,B-RingSides,A,B});
                }
            }
        }
    }
    auto* Section=Mesh.GetProcMeshSection(0);
    if(Vertices.IsEmpty()) {
        if(Section&&!Section->ProcVertexBuffer.IsEmpty())Mesh.ClearMeshSection(0);
    } else if(Section&&Section->ProcVertexBuffer.Num()==Vertices.Num()&&Section->ProcIndexBuffer.Num()==Indices.Num()
              &&FMemory::Memcmp(Section->ProcIndexBuffer.GetData(),Indices.GetData(),Indices.Num()*sizeof(int32))==0) {
        Mesh.UpdateMeshSection_LinearColor(0,Vertices,Normals,UV,AgeAndTaper,AxisXY,AxisZAndRadius,{},{});
    } else {
        Mesh.CreateMeshSection_LinearColor(0,Vertices,Indices,Normals,UV,AgeAndTaper,AxisXY,AxisZAndRadius,{},{},false);
    }
}

float ShellArcHeight(const FVector& A,const FVector& B) {
    return FMath::Min(430.f,float(FVector::Dist(A,B))*.20f);
}

FVector ShellPosition(const FSiegeEffect& E,float T) {
    return FMath::Lerp(E.A,E.B,T)+FVector(0,0,4*T*(1-T)*ShellArcHeight(E.A,E.B));
}

constexpr double SupportArc=11100.;

FVector SupportShellPosition(FVector Origin,FVector Impact,double Progress) {
    const double Remaining=1.-Progress;
    FVector At=FMath::Lerp(Impact,Origin,Remaining*Remaining*Remaining);
    At.Z=FMath::Lerp(Origin.Z,Impact.Z,Progress)+SupportArc*Progress*Remaining;
    return At;
}

float HellcoreWaveFront(float Age) {
    return FMath::Lerp(.18f, 1.f, 1.f - FMath::Pow(1.f - Age, 1.35f));
}

void DrawHellcoreWaves(const ASiegeGameMode& Game, const TArray<FSiegeEffect>& Effects,
                       UProceduralMeshComponent& Mesh) {
    constexpr int32 SectionIndex = 0;
    TArray<FVector> Vertices;
    TArray<FVector2D> UVs, Settings, FrontAndSeed;
    for (const FSiegeEffect& E : Effects) {
        if (E.Kind != FSiegeEffect::ArtilleryWave || !E.VeteranArtillery) continue;
        const float Age = FMath::Clamp(1.f - E.Life / E.MaxLife, 0.f, 1.f);
        const float Front = HellcoreWaveFront(Age);
        const float Outer = FMath::Min(1.f, Front * (.84f / .83f));
        const float Height = 5.f + E.Radius * Front * .02f;
        const float Seed = FMath::Frac(float(FMath::Abs(E.A.X * .013 + E.A.Y * .017))) * 2.f * PI;
        for (int32 Band = 0; Band <= ArtilleryWaveBands; ++Band) {
            const float BandFraction = float(Band) / ArtilleryWaveBands;
            const float Radius = BandFraction * Outer;
            for (int32 Side = 0; Side < ArtilleryWaveSides; ++Side) {
                const float Angle = 2.f * PI * Side / ArtilleryWaveSides;
                const FVector2D Offset(FMath::Cos(Angle) * Radius, FMath::Sin(Angle) * Radius);
                const FVector2D XY = FVector2D(E.A) + Offset * E.Radius;
                Vertices.Add(Game.WorldAt(XY.X, XY.Y, Height));
                UVs.Add(Offset);
                Settings.Emplace(Age, 0.f);
                FrontAndSeed.Emplace(Front, Seed);
            }
        }
    }
    const auto* Section = Mesh.GetProcMeshSection(SectionIndex);
    if (Vertices.IsEmpty()) {
        if (Section && !Section->ProcVertexBuffer.IsEmpty()) Mesh.ClearMeshSection(SectionIndex);
        return;
    }
    if (Section && Section->ProcVertexBuffer.Num() == Vertices.Num()) {
        Mesh.UpdateMeshSection_LinearColor(SectionIndex, Vertices, {}, UVs, Settings, FrontAndSeed, {}, {}, {});
        return;
    }
    TArray<int32> Indices;
    for (int32 Base = 0; Base < Vertices.Num(); Base += (ArtilleryWaveBands + 1) * ArtilleryWaveSides) {
        for (int32 Band = 0; Band < ArtilleryWaveBands; ++Band) {
            for (int32 Side = 0; Side < ArtilleryWaveSides; ++Side) {
                const int32 A = Base + Band * ArtilleryWaveSides + Side;
                const int32 B = Base + Band * ArtilleryWaveSides + (Side + 1) % ArtilleryWaveSides;
                Indices.Append({A, B, A + ArtilleryWaveSides, B, B + ArtilleryWaveSides, A + ArtilleryWaveSides});
            }
        }
    }
    Mesh.CreateMeshSection_LinearColor(SectionIndex, Vertices, Indices, {}, UVs, Settings, FrontAndSeed, {}, {}, {}, false);
}
}

FVector ASiegeGameMode::TowerShotDirection(int32 Kind,const FVector& Origin,const FVector& Target,float Progress) {
    if(Kind==3)return SampleMissilePath(Origin,Target,Progress).Tangent;
    FVector Direction=Target-Origin;
    if(Kind==1)Direction.Z+=4.f*(1.f-2.f*Progress)*ShellArcHeight(Origin,Target);
    return Direction;
}

void ASiegeGameMode::UpdateTankHeadlights() {
    const float Intensity = IsRainyWeather()&&!IsSnowMission() ? 2.f * FMath::SmoothStep(.5f, 1.f, static_cast<float>(RainAmount)) : 0.f;
    if (Intensity == 0.f) {
        for (auto& Light : HeadlightLights) Light->SetVisibility(false);
        return;
    }
    constexpr float HeadlightRange=135.f;
    constexpr double LightBounds=HeadlightRange+140.;
    const FVector Eye=Camera->GetComponentLocation();
    const FQuat View=Camera->GetComponentQuat();
    FVector2D ViewSize(16,9);
    if(const auto* Viewport=GetWorld()->GetGameViewport())Viewport->GetViewportSize(ViewSize);
    const double HalfWidth=FMath::Tan(FMath::DegreesToRadians(Camera->FieldOfView*.5));
    const double HalfHeight=HalfWidth*(ViewSize.X>0&&ViewSize.Y>0?ViewSize.Y/ViewSize.X:9./16.);
    const double MarginX=LightBounds*FMath::Sqrt(1+HalfWidth*HalfWidth);
    const double MarginY=LightBounds*FMath::Sqrt(1+HalfHeight*HalfHeight);
    struct FTankLightSource {FVector At;FQuat Rotation;double Distance;};
    TArray<FTankLightSource,TInlineAllocator<32>> VisibleTanks;
    for(const auto& O:Orcs)if(O.Alive&&IsTank(O.Kind)) {
        const FVector At=WorldAt(O.Position.X,O.Position.Y,5);
        const FVector InView=View.UnrotateVector(At-Eye);
        if(InView.X<-LightBounds||FMath::Abs(InView.Y)>InView.X*HalfWidth+MarginX||
            FMath::Abs(InView.Z)>InView.X*HalfHeight+MarginY)continue;
        const FVector Forward=O.Velocity.IsNearlyZero()?FVector::ForwardVector:FVector(O.Velocity.X,O.Velocity.Y,0).GetSafeNormal();
        const FVector Up=FVector(Height(O.Position.X-20,O.Position.Y)-Height(O.Position.X+20,O.Position.Y),Height(O.Position.X,O.Position.Y-20)-Height(O.Position.X,O.Position.Y+20),40).GetSafeNormal();
        const FQuat Rotation=FRotationMatrix::MakeFromZX(Up,Forward).ToQuat();
        VisibleTanks.Add({At,Rotation,InView.SizeSquared()});
    }
    if(Stress)
        VisibleTanks.Sort([](const FTankLightSource& A,const FTankLightSource& B){return A.Distance<B.Distance;});
    // The synthetic 8,000-unit benchmark can pile hundreds of tanks on top of each other.
    if(Stress&&VisibleTanks.Num()>4)VisibleTanks.SetNum(4);
    const int32 HeadlightsUsed=VisibleTanks.Num()*2;
    while(HeadlightLights.Num()<HeadlightsUsed) {
        auto* L=NewObject<USpotLightComponent>(this);L->SetMobility(EComponentMobility::Movable);L->SetCastShadows(false);
        L->SetIntensityUnits(ELightUnits::Lumens);L->bUseInverseSquaredFalloff=true;
        L->SetLightColor(FLinearColor::White);L->SetIntensity(Intensity);L->SetAttenuationRadius(HeadlightRange);
        L->SetInnerConeAngle(4.f);L->SetOuterConeAngle(24.f);L->SetSourceRadius(3.f);
        L->SetSpecularScale(0.f);L->bAffectTranslucentLighting=false;
        L->SetVolumetricScatteringIntensity(0);L->RegisterComponent();HeadlightLights.Add(L);
    }
    const FQuat HeadlightPitch=FRotator(-38,0,0).Quaternion();
    int32 HeadlightIndex=0;
    for(const auto& Tank:VisibleTanks) {
        const FVector Forward=Tank.Rotation.GetForwardVector();
        for(int32 Side=0;Side<2;++Side) {
            const FVector HeadAt=Tank.At+Tank.Rotation.RotateVector(HeadlampOffsets[Side]*TankScale)+Forward*.8f;
            auto* Headlight=HeadlightLights[HeadlightIndex++].Get();
            Headlight->SetWorldLocationAndRotation(HeadAt,Tank.Rotation*HeadlightPitch);
            Headlight->SetIntensity(Intensity);
            Headlight->SetVisibility(true);
        }
    }
    for(int32 I=HeadlightIndex;I<HeadlightLights.Num();++I)HeadlightLights[I]->SetVisibility(false);
}

void ASiegeGameMode::SpawnBossSparks(const FTransform& Part,const FSiegeBoss::FDamageSite& Site) {
    if(BossSparkBursts.Num()==BossSparkBurstBudget)BossSparkBursts.RemoveAt(0);
    const FVector Normal=Part.TransformVectorNoScale(Site.Normal).GetSafeNormal();
    BossSparkBursts.Add({Part.TransformPosition(Site.Offset)+Normal*3.,Normal,GameTime});
}

bool ASiegeGameMode::CanPreviewTankShot() const {
    return ReadyToPlay&&Camera&&TankShotPreviewAge<0.f&&!Paused&&!MenuOpen&&!Finished;
}

void ASiegeGameMode::PreviewTankShot() {
    if(!CanPreviewTankShot())return;

    const FVector Center=WorldAt(TerrainCenterX,0.f,22.f);
    const FVector Direction=Camera->GetRightVector().GetSafeNormal2D();
    const FVector TankAt=Center-Direction*600.;
    const FVector TargetAt=Center+Direction*600.;
    FSiegeOrc Tank;
    Tank.Position=FVector2f(TankAt.X,TankAt.Y);
    Tank.Velocity=FVector2f(Direction.X,Direction.Y);
    const FTransform Hull=TankTransform(Tank);

    const auto MakePart=[this](UInstancedStaticMeshComponent& Source) {
        auto* Part=NewObject<UInstancedStaticMeshComponent>(this);
        Part->SetMobility(EComponentMobility::Movable);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCanEverAffectNavigation(false);
        Part->SetLightingChannels(true,false,true);
        Part->SetStaticMesh(Source.GetStaticMesh());
        Part->SetMaterial(0,Source.GetMaterial(0));
        Part->NumCustomDataFloats=Source.NumCustomDataFloats;
        Part->RegisterComponent();
        TankShotPreviewMeshes.Add(Part);
        return Part;
    };
    MakePart(*TankBodies)->AddInstance(Hull);
    auto* Wheels=MakePart(*HunterRoadWheels);
    auto* Sprockets=MakePart(*HunterSprockets);
    for(int32 Axle=0;Axle<UE_ARRAY_COUNT(HunterAxles);++Axle) {
        auto* Part=Axle==0||Axle==UE_ARRAY_COUNT(HunterAxles)-1?Sprockets:Wheels;
        Part->AddInstance(FTransform(Hull.GetRotation(),Hull.TransformPosition(HunterAxles[Axle]),Hull.GetScale3D()));
    }

    // The front ring of Hunter.mesh is centred at (35.532, 0, 18.144).
    TankShotMuzzle=Hull.TransformPosition(FVector(35.9,0,18.144));
    TankShotTarget=WorldAt(TargetAt.X,TargetAt.Y,16.f);
    TankShotPreviewAge=0.f;
    CameraFocus=Center;
    CameraZoom=FMath::Min(CameraZoom,4850.);
}

void ASiegeGameMode::ClearTankShotPreview() {
    for(const auto& Part : TankShotPreviewMeshes)Part->DestroyComponent();
    TankShotPreviewMeshes.Reset();
    TankShotPreviewAge=-1.f;
}

void ASiegeGameMode::UpdateWeaponFX(float Dt) {
    MissileWakeTime+=Dt;
    TMap<int32,int32> Targets;
    if(Effects.ContainsByPredicate([](const FSiegeEffect& Effect){return Effect.TargetId>0;})) {
        Targets.Reserve(Orcs.Num());
        for(int32 I=0;I<Orcs.Num();++I)if(Orcs[I].Alive)Targets.Add(Orcs[I].Id,I);
    }
    for(int32 I=Effects.Num()-1;I>=0;--I) {
        // Stable IDs prevent a missile from switching victims after swap removal.
        if(Effects[I].IsSustainedLaser()) {
            // Damage pulses can append impact effects and reallocate the array.
            FSiegeEffect Laser=Effects[I];
            const float PreviousLife=Laser.Life;
            const int32* Target=Targets.Find(Laser.TargetId);
            UpdateSustainedLaser(Laser,Target?*Target:INDEX_NONE,Dt);
            if(Laser.Life<=0) {
                FadeEnergyImpact(Laser,Laser.MaxLife-PreviousLife,FMath::Max(0.f,Dt-PreviousLife));
                Effects.RemoveAtSwap(I);
            } else Effects[I]=Laser;
            continue;
        }
        auto& E=Effects[I];
        const FVector PreviousTarget=E.B;
        if(E.TargetId>0)if(const int32* Index=Targets.Find(E.TargetId);Index&&Orcs[*Index].Alive) {
            const auto& Enemy=Orcs[*Index];
            if(E.IsEnergyImpact())E.A=LaserContact(Enemy,E.B);
            else if(E.Kind==4||E.Kind==13)E.B=LaserContact(Enemy,E.A);
            else if(E.Kind==2||E.Kind==3||E.Kind==5)E.B=EnemyLocation(Enemy);
        }
        if(E.Kind==5&&Dt>0)RecordMissileWake(E,PreviousTarget,Dt,MissileWakeTime,MissileWakes,NextMissileWakeId);
        E.Life-=Dt;if(E.Life>0)continue;
        const FSiegeEffect Hit=E;Effects.RemoveAtSwap(I);
        if(Hit.Kind==13) {
            FadeEnergyImpact(Hit,Hit.MaxLife,-Hit.Life);
        } else if(Hit.Kind==1||Hit.IsPulseShell()) {
            const bool Artillery=Hit.Kind==1;
            const int32 TowerKind=Artillery?1:PulseTower;
            // In-flight shells from older saves also use the current balance.
            const float RadiusSquared=FMath::Square(TowerSpec(TowerKind).Splash);
            const FVector2f Center(Hit.B.X, Hit.B.Y);
            if(Artillery)SpawnArtilleryExplosion(WorldAt(Center.X,Center.Y,15.f),Hit.VeteranArtillery,-Hit.Life);
            else {
                SpawnPulseImpact(Hit.B,-Hit.Life);
                const float WakeRemaining=CannonWakeLife+Hit.Life;
                if(WakeRemaining>0.f)
                    Effects.Add({Hit.A,Hit.B,WakeRemaining,CannonWakeLife,FSiegeEffect::PulseShellWake,0.f,0,Hit.MaxLife});
            }
            for (int32 J = 0; J < Orcs.Num(); ++J) {
                const FSiegeOrc& Orc = Orcs[J];
                if (Orc.Alive && CanTarget(TowerKind, Orc.Kind) && FVector2f::DistSquared(Orc.Position, Center) <= RadiusSquared) {
                    Damage(J, Hit.Damage, TowerKind, Hit.SourceTowerId);
                }
            }
        } else if(Hit.Kind==5) {
            PlayCombatSound(AirDefenseImpactSound,Hit.B,.85f);
            if(const int32* Index=Targets.Find(Hit.TargetId);Index&&Orcs[*Index].Alive&&Orcs[*Index].Kind==2) {
                Damage(*Index,Hit.Damage,3,Hit.SourceTowerId);
                if(Orcs[*Index].Alive) {
                    const FVector Contact=Hit.B+(Hit.A-Hit.B).GetSafeNormal()*(44.f*VehicleScaleMultiplier);
                    SpawnCopterMissileImpact(Contact);
                }
            }
        } else if(Hit.Kind==0||Hit.Kind==14) {
            if(const int32* Index=Targets.Find(Hit.TargetId))if(Orcs[*Index].Alive) {
                const int32 J=*Index;
                if(FVector::DistSquared(EnemyLocation(Orcs[J]),Hit.B)<FMath::Square(90.f))Damage(J,Hit.Damage,Hit.Kind==14?TracerTower:0,Hit.SourceTowerId);
            }
            if(Hit.Kind==0)Effects.Add({Hit.B,Hit.B,.18f,.18f,FSiegeEffect::GuardianImpact});
        }
    }
    if(!Camera)return;
    DrawFlamethrowers();
    NativeParticlesUsed.Reset();
    TArray<FTransform> FX,Smoke,Rockets,Cores,Tracers,Hellcores;TArray<FVector2f> Data,SmokeData,CoreData;
    TArray<FTransform> Muzzles;
    TArray<float> MuzzleData;
    TArray<FTransform> LaserMuzzles;
    TArray<float> LaserMuzzleData;
    TArray<FTransform> LaserImpacts;
    TArray<float> LaserImpactData;
    struct FLight {FVector At;FLinearColor Color;float Lumens,Radius,Source,Length,Scatter,Priority;FQuat Rotation;bool bImpactOnly=false;};
    TArray<FLight> Lights;
    struct FVolume {FVector At;float Radius,Density;FLinearColor Albedo,Emission;};TArray<FVolume> Volumes;
    const FVector Facing=-Camera->GetForwardVector();
    const FQuat Billboard=FRotationMatrix::MakeFromXZ(Camera->GetRightVector(),Facing).ToQuat();
    const auto BeamTransform=[&](FVector A,FVector B,float Width) {
        FVector D=B-A;const float Length=D.Size();
        return FTransform(FRotationMatrix::MakeFromXZ(D.GetSafeNormal(),Facing).ToQuat(),(A+B)*.5,
            FVector(FMath::Max(.5f,Length)/100,Width/100,1));
    };
    auto Quad=[&](FVector A,FVector B,float Width,int32 Kind,float Age) {
        FX.Add(BeamTransform(A,B,Width));
        Data.Emplace(Kind,Age);
    };
    auto Sprite=[&](FVector At,float Size,int32 Kind,float Age) {FX.Emplace(Billboard,At,FVector(Size/100,Size/100,1));Data.Emplace(Kind,Age);};
    auto EnergyImpact=[&](const FVector& At,int32 Palette,float Frame,float Brightness,bool Electric=false,bool Branch=false) {
        const double OriginalScale=Branch?1.52:2.20;
        const double Scale=Electric?OriginalScale:OriginalScale*.5;
        const FVector Eye=Camera->GetComponentLocation();
        const FVector Ray=At-Eye;
        // Draw the near side of the plasma ball in front of the contact surface.
        // Moving along the view ray preserves the center and perspective size.
        const double NearScale=1.-FMath::Min(.15,OriginalScale*36./FMath::Max(1.,Ray.Size()));
        const FVector Center=Eye+Ray*NearScale;
        const float Intensity=Brightness*(Branch?.80f:1.f);
        LaserImpacts.Emplace(Billboard,Center,FVector(Scale*NearScale,Scale*NearScale,1));
        LaserImpactData.Append({13.f+Palette,Intensity,Frame});
        if(Intensity>0.f)
            Lights.Add({Center,EnergyColors[Palette],Intensity*1400.f,Electric?185.f:145.f,6.f,0.f,0.f,3.f,FQuat::Identity,true});
    };
    auto Wisp=[&](FVector At,float Size,float Age,float Spin,int32 Style=0) {
        const float Aspect = Style==2 ? 1.f : .7f;
        Smoke.Emplace(Billboard*FQuat(FVector::UpVector,Spin),At,FVector(Size/100,Size*Aspect/100,1));SmokeData.Emplace(Style,FMath::Clamp(Age,0.f,1.f));
    };
    auto Light=[&](FVector At,FLinearColor Color,float Strength,float Radius=480.f,float Source=8.f,float Length=0.f,FQuat Rotation=FQuat::Identity,float Scatter=0.f,float Priority=1.f) {
        Lights.Add({At,Color,Strength*1000,Radius,Source,Length,Scatter,Priority,Rotation});
    };
    auto Core=[&](FVector At,FVector Direction,float Length,float Diameter,float Energy) {
        Cores.Emplace(FRotationMatrix::MakeFromZ(Direction).ToQuat(),At,FVector(Diameter/100,Diameter/100,Length/100));CoreData.Emplace(Energy,0);
    };
    auto Volume=[&](FVector At,float Radius,float Density,FLinearColor Albedo,FLinearColor Emission=FLinearColor::Black) {
        Volumes.Add({At,Radius,Density,Albedo,Emission});
    };
    const auto RenderCannonMuzzle=[&](const FVector& Origin,const FVector& Direction,float Age) {
        constexpr float FlashLife=.11f;
        if(Age<FlashLife) {
            const float Fade=Age/FlashLife;
            const float Length=FMath::Lerp(85.f,130.f,Fade);
            const FQuat ViewPlane=FRotationMatrix::MakeFromXZ(Direction,Facing).ToQuat();
            for(float Roll : {-PI*.25f,PI*.25f}) {
                const FQuat Pose=FQuat(Direction,Roll)*ViewPlane;
                Muzzles.Emplace(Pose,Origin+Direction*Length*.49f,FVector(Length/100.f,.52f,1));
                MuzzleData.Append({1.f,Fade,0.f});
            }
            Light(Origin+Direction*24.f,FLinearColor(1,.63f,.28f),
                .95f*FMath::Square(1.f-Fade),215.f,10.f,0.f,FQuat::Identity,.19f,6.f);
        }
        for(int32 Puff=0;Puff<5;++Puff) {
            const float Fade=(Age-Puff*.012f)/(.60f+Puff*.054f);
            if(Fade<0.f||Fade>=1.f)continue;
            const float Turn=Puff*2.399963f;
            const FVector Drift=Direction*(19.+53.*Fade)+
                FVector(FMath::Cos(Turn),FMath::Sin(Turn),.8)*(7.+23.*Fade);
            Wisp(Origin+Drift,40.f+65.f*Fade,Fade,Turn,1);
        }
    };
    const auto RenderCannonFlight=[&](const FVector& Origin,const FVector& Target,float Flight,float Age,float GlowLife) {
        const FVector Shot=Target-Origin;
        const float Distance=Shot.Size();
        if(Distance<.5f)return;
        if(Age>0.f&&Age<Flight) {
            const float Travel=Age/Flight;
            const FVector Head=Origin+Shot*Travel;
            const float TailLength=FMath::Min(FSiegeEffect::CannonTracerLength,Distance*Travel);
            Quad(Head-Shot*(TailLength/Distance),Head,26.f,CannonTracerStyle,0.f);
        }
        const int32 TrailSamples=FMath::CeilToInt(FMath::Min(28.f,Distance/40.f));
        const FVector Step=Shot/TrailSamples;
        for(int32 Sample=1;Sample<=TrailSamples;++Sample) {
            const float SincePass=Age-(float(Sample)/TrailSamples)*Flight;
            if(SincePass<0.f)break;
            if(SincePass>=CannonWakeLife)continue;
            const FVector Emitter=Origin+Step*Sample;
            if(SincePass<GlowLife)
                Quad(Emitter-Step,Emitter,12.f+SincePass*36.f,CannonWakeStyle,SincePass/GlowLife);
            const float Fade=SincePass/CannonWakeLife;
            const float Spin=Sample*2.399963f;
            const FVector Drift(FMath::Sin(Spin)*Fade*15.,FMath::Cos(Spin)*Fade*15.,Fade*38.);
            Wisp(Emitter+Drift,22.f+51.f*Fade,FMath::Lerp(.16f,1.f,Fade),Spin,2);
        }
    };
    if(TankShotPreviewAge>=0.f) {
        // Keep the preview readable at every wave speed. A paused redraw passes zero elapsed time.
        const float PrevAge=TankShotPreviewAge;
        TankShotPreviewAge+=Dt/Speed;
        if(TankShotPreviewAge>=TankShotPreviewLength)ClearTankShotPreview();
        else for(float FireAt : {TankShotFirstFire,TankShotFirstFire+TankShotRepeat}) {
            const float Age=TankShotPreviewAge-FireAt;
            if(Age<0.f||Age>=TankShotFlight+CannonWakeLife)continue;
            if(PrevAge<FireAt) {
                const auto* Sounds=TowerShotSounds.Find(1);
                if(Sounds&&!Sounds->Variants.IsEmpty())PlayCombatSound(Sounds->Variants[0],TankShotMuzzle,.62f);
            }
            RenderCannonMuzzle(TankShotMuzzle,(TankShotTarget-TankShotMuzzle).GetSafeNormal(),Age);
            RenderCannonFlight(TankShotMuzzle,TankShotTarget,TankShotFlight,Age,TankShotWakeGlowLife);
            const float ImpactAge=Age-TankShotFlight;
            if(ImpactAge>=0.f&&ImpactAge<.20f) {
                const float Fade=ImpactAge/.20f;
                Sprite(TankShotTarget,46.f+Fade*34.f,7,Fade);
                Light(TankShotTarget,FLinearColor(1,.52f,.18f),.65f*(1.f-Fade),155.f);
            }
        }
    }
    const auto RenderArtilleryShell=[&](FVector P,FVector Direction,float Travel,bool bVeteran) {
        constexpr float Scale=3.f,FrameTravel=600.f/30*Scale;
        constexpr float Body=2.492308f*FrameTravel;
        const FVector Head=P-Direction*(Body*.16f);
        const float ExitFade=1-FMath::SmoothStep(0.f,FrameTravel,Travel);
        const FQuat Rotation=FRotationMatrix::MakeFromZ(Direction).ToQuat();
        if(bVeteran) {
            if(Travel>.5f) {
                const float Length=FMath::Min(Travel,135.f);
                const float WidthScale=FMath::Lerp(.12f,1.f,1.f-ExitFade);
                const FVector MeshScale=TracerScale*(3.25f*WidthScale*(FVector::OneVector-TracerAxis)+(Length/65.f)*TracerAxis);
                const FQuat MeshRotation=FQuat::FindBetweenNormals(TracerAxis,Direction);
                const FVector Center=P-Direction*(Length*.5f);
                Hellcores.Emplace(MeshRotation,Center-MeshRotation.RotateVector(TracerCenter*MeshScale),MeshScale);
                Quad(P-Direction*FMath::Min(Travel,152.f),P+Direction*(12.f*WidthScale),
                    64.f*WidthScale,HellcoreHaloStyle,ExitFade);
            }
            Light(Head,HellcoreLight,.9f*(1-ExitFade),95,12,22,Rotation,.25f,5);
            Light(Head,FLinearColor(.18f,.45f,1.f),.38f*(1-ExitFade),190,23,36,Rotation,.17f,4);
            return;
        }
        // The EDF shell uses the same two crossed layers for the tower and for support fire.
        constexpr float InnerGlow=2.243077f*FrameTravel;
        const FVector ViewRay=(Camera->GetComponentLocation()-P).GetSafeNormal();
        const FQuat ViewPlane=FRotationMatrix::MakeFromXZ(Direction,ViewRay).ToQuat();
        const auto ShellLayer=[&](float Length,float HalfWidth,int32 Style) {
            const FVector Center=P-Direction*(Length*.5f);
            const FVector Dimensions(Length/100,HalfWidth*2*Scale/100,1);
            for(float Roll:{PI*.25f,-PI*.25f}) {
                FX.Emplace(FQuat(Direction,Roll)*ViewPlane,Center,Dimensions);
                Data.Emplace(Style,ExitFade);
            }
        };
        ShellLayer(Body,11.4f,1);
        ShellLayer(InnerGlow,22.8f,25);
        ShellLayer(1.121539f*FrameTravel,18.24f,26);
        ShellLayer(2.367693f*FrameTravel,6.27f,27);
        Sprite(P-Direction*(InnerGlow*.5f),28.f,28,ExitFade);
        Light(Head,FLinearColor(1,.9f,.3f),.9f*(1-ExitFade),80,11,Body*.15f,Rotation,.25f,5);
        Light(Head,FLinearColor(1,.8f,.2f),.4f*(1-ExitFade),150,22,Body*.25f,Rotation,.14f,4);
        Light(Head,FLinearColor(1,.67f,.08f),.1f*(1-ExitFade),240,30,Body*.35f,Rotation,.05f,3);
    };
    for(const auto& Area:AbilityProgress.Areas) {
        using E=ESiegeAbility;
        using namespace SiegeStrike;
        const bool Artillery=Area.Ability==E::Artillery;
        if(!Area.FlightSequence||(!Artillery&&Area.Ability!=E::Bombardment))continue;
        const float Age=GameTime-Area.StartedAt;
        for(int32 Index=0;Index<SiegeAbilitySpec(Area.Ability).Impacts;++Index) {
            const float HitAt=ImpactTime(Area,Index);
            const float SinceHit=Age-HitAt;
            const auto XY=Target(Area.Ability,Area.Center,Index);
            const FVector Hit=WorldAt(XY.X,XY.Y,12.f);
            if(Artillery&&SinceHit>-ShellFlight&&SinceHit<1.9f) {
                const FVector Source(Area.Center.X-6300.+Index*220.,-TerrainRadius-320.-Index*160.,
                    Height(Area.Center.X,Area.Center.Y)+110.);
                const float Elapsed=SinceHit+ShellFlight;
                if(SinceHit<0.f) {
                    const float T=Elapsed/ShellFlight;
                    const FVector At=SupportShellPosition(Source,Hit,T);
                    FVector Tangent=(Hit-Source)*(3.f*FMath::Square(1.f-T));
                    Tangent.Z=Hit.Z-Source.Z+SupportArc*(1.f-2.f*T);
                    RenderArtilleryShell(At,Tangent.GetSafeNormal(),FVector::Dist(Source,At),false);
                }
                constexpr float Rate=28.f,Lifetime=1.9f;
                const int32 First=FMath::Max(1,FMath::CeilToInt((Elapsed-Lifetime)*Rate));
                const int32 Last=FMath::FloorToInt(FMath::Min(Elapsed,ShellFlight)*Rate);
                for(int32 Sample=First;Sample<=Last;++Sample) {
                    const float Born=Sample/Rate;
                    const float Phase=Sample*2.399963f+Index;
                    const float T=(Elapsed-Born)/Lifetime;
                    const FVector Trail=SupportShellPosition(Source,Hit,Born/ShellFlight)+
                        FVector(FMath::Cos(Phase)*T*27.,FMath::Sin(Phase)*T*32.,T*86.);
                    if(FVector::DistSquared2D(Trail,Hit)>FMath::Square(6500.))continue;
                    Wisp(Trail,88.f+T*133.f,T,Phase+.4f*T,1);
                    if(Sample%4==0)Volume(Trail,42.f+T*58.f,.72f*(1.f-T),FLinearColor(.038f,.03f,.021f));
                }
            }
            if(SinceHit<0.f||SinceHit>=SupportSmokeLifetime)continue;
            const float Size=Artillery?1.22f:1.f;
            for(int32 Puff=0;Puff<16;++Puff) {
                const float Birth=Puff*.045f;
                const float Normalized=(SinceHit-Birth)/(SupportSmokeLifetime-Birth);
                if(Normalized<0.f)continue;
                const float Angle=(Puff+Index*4)*2.399963f;
                const float Spread=Size*(28.f+Puff*4.5f+Normalized*(118.f+Puff*8.f));
                const FVector At=Hit+FVector(FMath::Cos(Angle)*Spread+Normalized*145.f,
                    FMath::Sin(Angle)*Spread+Normalized*35.f,18.f+Size*Normalized*(220.f+Puff*13.f));
                const float Diameter=Size*(90.f+Puff*8.f+Normalized*195.f);
                Wisp(At,Diameter,Normalized,Angle+Normalized*.6f,Puff%4==0?2:1);
            }
        }
    }
    BossSparkBursts.RemoveAllSwap([this](const FBossSparkBurst& Burst) {
        return GameTime-Burst.BirthTime>=BossSparkLifetime;
    });
    for(const auto& Burst:BossSparkBursts) {
        const float Age=GameTime-Burst.BirthTime;
        if(Age<.005f)continue;
        FRandomStream Random(HashCombineFast(GetTypeHash(Burst.Origin),GetTypeHash(Burst.BirthTime)));
        for(int32 Index=0;Index<BossSparksPerBurst;++Index) {
            const float Lifetime=Random.FRandRange(.14f,BossSparkLifetime);
            const FVector Velocity=Random.VRandCone(Burst.Normal,.43f)*Random.FRandRange(115.f,192.f);
            const float Width=Random.FRandRange(1.8f,3.1f);
            if(Age>=Lifetime)continue;
            const auto Position=[&](float Time){return Burst.Origin+Velocity*Time-FVector(0,0,210.*Time*Time);};
            Quad(Position(FMath::Max(0.f,Age-.048f)),Position(Age),Width,BossSparkStyle,Age/Lifetime);
        }
    }
    TArray<int32,TInlineAllocator<2>> FiringKronex;
    if(!Finished)for(const auto& Unit:Orcs) {
        if(!Unit.Alive||Unit.Kind!=FSiegeOrc::KronexKind||Unit.KronexTowersBurned>=KronexTowerLimit||Unit.StunTimeLeft(GameTime)>0.f)continue;
        const auto* Pose=KronexLastPose.Find(Unit.Id);
        if(!Pose)continue;
        const int32 Target=KronexTargetPad(Unit);
        if(!EnemiesStopped()&&Unit.KronexFiring&&Pads.IsValidIndex(Target)) {
            const FVector Muzzle=(*Pose)[FKronexBoss::GunPiece].TransformPosition({81.23,0,.77});
            const auto& Tower=Pads[Target];
            const FVector Contact=KronexTowerContact(Tower);
            const FLinearColor Cyan=EnergyColors[KronexImpactPalette];
            const float Pulse=.88f+.12f*FMath::Sin(GameTime*35.f);
            Quad(Muzzle,Contact,38.f,KronexLaserStyle,0.f);
            Sprite(Muzzle,47.f,KronexLaserHitStyle,Pulse);
            EnergyImpact(Contact,KronexImpactPalette,FSiegeEffect::LaserImpactFrame(GameTime),Pulse*1.35f);
            Light(Contact,Cyan,1.f*Pulse,340.f,12.f,0.f,FQuat::Identity,.15f,9.f);
            Light(Muzzle,Cyan,.6f,240.f,8.f,0.f,FQuat::Identity,0.f,6.f);
            for(float Along:{.28f,.55f,.80f}) Light(FMath::Lerp(Muzzle,Contact,Along),Cyan,.36f,240.f);
            FiringKronex.Add(Unit.Id);
            UpdateKronexBeamAudio(Unit.Id,Muzzle);
            const float Scorch=1.f-Tower.Health/FSiegePad::MaxHealth;
            if(Scorch>.25f) {
                const float Age=FMath::Frac(GameTime*.72f);
                Wisp(Contact+FVector(6*Age,-11*Age,25+80*Age),45+85*Age,Age,Age*.5f);
            }
        } else if(Target!=INDEX_NONE||(Unit.KronexTargetTowerId==0&&Unit.KronexScanElapsed>0.f)) {
            const auto& Turret=(*Pose)[FKronexBoss::TurretPiece];
            // Source atlas: red vertical lamp on the forward face of the turret.
            const FVector Lens=Turret.TransformPosition({28.,-10.,5.});
            const FVector Ahead=Turret.GetUnitAxis(EAxis::X);
            const float Sweep=20.f*FMath::Sin(GameTime*2.3f+Unit.Id*.6f);
            double Tracking=0.,ScanHeight=0.,ScanRange=1500.;
            FVector TowerTop=FVector::ZeroVector,Across=FVector::ZeroVector;
            if(Target!=INDEX_NONE) {
                const auto& Tower=Pads[Target];
                TowerTop=TowerStatusAnchor(Tower)-FVector(0,0,28);
                const FVector ToTower=(TowerTop-Turret.GetLocation()).GetSafeNormal2D(UE_SMALL_NUMBER,Ahead);
                Across=FVector::CrossProduct(FVector::UpVector,ToTower);
                Tracking=FMath::SmoothStep(.82,.98,FVector::DotProduct(Ahead,ToTower));
                ScanRange=FVector::Dist2D(Lens,TowerTop);
                const double Progress=Unit.KronexScanElapsed/FKronexBoss::TargetScanSeconds;
                ScanHeight=FMath::Lerp(Tower.Position.Z+16.,TowerTop.Z,Progress);
            }
            const auto ScanSpot=[&](const FVector& Point,float Size,float Strength) {
                LaserImpacts.Emplace(Billboard,Point,FVector(Size/100.f,Size/100.f,1));
                LaserImpactData.Append({KronexScanSpotStyle,Strength,0.f});
            };
            ScanSpot(Lens,37.f,1.2f);
            for(int32 Ray=-1;Ray<=1;++Ray) {
                const FVector Direction=Ahead.RotateAngleAxis(Sweep+Ray*22.f,FVector::UpVector);
                const FVector Aim=Lens+Direction*(ScanRange*(Ray==0?1.:1450./1500.));
                FVector End=WorldAt(Aim.X,Aim.Y,7.f);
                if(Tracking>0.) {
                    const FVector TowerSpot=FVector(TowerTop.X,TowerTop.Y,ScanHeight)+Ray*(Across*23.+FVector(0,0,6));
                    End=FMath::Lerp(End,TowerSpot,Tracking);
                }
                // Put the spot on the first slope reached by the ray.
                for(int32 Step=1;Step<16;++Step) {
                    const FVector At=FMath::Lerp(Lens,End,Step/16.);
                    const float Ground=Height(At.X,At.Y)+7.f;
                    if(At.Z>Ground)continue;
                    End=FVector(At.X,At.Y,Ground);
                    break;
                }
                const float Strength=Ray==0?1.f:.64f;
                LaserImpacts.Add(BeamTransform(Lens,End,Ray==0?13.f:10.f));
                LaserImpactData.Append({KronexScanStyle,Strength,GameTime});
                ScanSpot(End,44.f,Strength);
                Light(End+FVector(0,0,11),FLinearColor(1.f,.018f,.018f),.31f*Strength,92.f);
            }
        }
    }
    StopKronexBeamAudio(FiringKronex);
    for(auto& E:Effects) {
        if(E.Kind==FSiegeEffect::Flamethrower) continue;
        const float T=FMath::Clamp(1-E.Life/FMath::Max(.001f,E.MaxLife),0.f,1.f);
        const FVector D=(E.B-E.A).GetSafeNormal();
        if(E.Kind==1) {
            const FVector P=ShellPosition(E,T);
            const FVector Direction=TowerShotDirection(1,E.A,E.B,T).GetSafeNormal();
            RenderArtilleryShell(P,Direction,FVector::Dist(E.A,P),E.VeteranArtillery);
        } else if(E.IsPulseShell()) {
            RenderCannonFlight(E.A,E.B,E.MaxLife,E.MaxLife-E.Life,D04WakeGlowLife);
        } else if(E.Kind==FSiegeEffect::PulseShellWake) {
            RenderCannonFlight(E.A,E.B,E.Radius,E.Radius+(E.MaxLife-E.Life),D04WakeGlowLife);
        } else if(E.Kind==13) {
            RenderNativeWeapon(E,E.A,D.Rotation().Quaternion());
            const int32 Count=FMath::Clamp(FMath::CeilToInt(FVector::Dist(E.A,E.B)/560),1,3);
            const FLinearColor BeamLight=E.VeteranBeam?FLinearColor(1,.19f,.008f):FLinearColor(.2f,.55f,1);
            for(int32 I=0;I<Count;++I)Light(FMath::Lerp(E.A,E.B,(I+.5f)/Count),BeamLight,.6f,270,7,0,FQuat::Identity,0,2);
            EnergyImpact(E.B,E.VeteranBeam?3:1,FSiegeEffect::LaserImpactFrame(E.MaxLife-E.Life),1.f,true);
        } else if(E.Kind==14) {
            const FVector P=FMath::Lerp(E.A,E.B,T);
            const FQuat Rotation=FQuat::FindBetweenNormals(TracerAxis,D);
            Tracers.Emplace(Rotation,P-D*32.5f-Rotation.RotateVector(TracerCenter*TracerScale),TracerScale);
        } else if(E.Kind==0) {
            const FVector P=FMath::Lerp(E.A,E.B,T),Direction=D;
            // CBitmapMuzzleFlame dimensions at the source's 30Hz.
            constexpr float SourceScale=.65f;
            constexpr float Body=4.3076923f*650/30*SourceScale;
            constexpr float Width=9.5f*2*SourceScale;
            // Bring the glow up as the bullet body clears the muzzle.
            const float ExitFade=1-FMath::SmoothStep(0.f,Body,float(FVector::Dist(E.A,P)));
            Quad(P-Direction*Body,P,Width,E.Kind,ExitFade);
            // All light layers share the luminous head. From the hot inner
            // glow to the wide faint halo, neither centre nor hue jumps.
            const FVector BulletHead=P-Direction*(Body*.16f);
            Quad(BulletHead-Direction*(Body*.42f),BulletHead+Direction*(Body*.42f),Width*1.4f,13,ExitFade);
            Quad(BulletHead-Direction*(Body*.65f),BulletHead+Direction*(Body*.65f),Width*2.5f,14,ExitFade);
            Quad(BulletHead-Direction*(Body*.90f),BulletHead+Direction*(Body*.90f),Width*4.f,16,ExitFade);
        } else if (E.Kind == FSiegeEffect::ArtilleryWake && E.VeteranArtillery) {
            constexpr float SourceRate = 30.f;
            constexpr float EmissionRate = 40.f;
            constexpr float SourceScale = 3.f;
            constexpr float Drag = .97f;
            const float Flight = FMath::Max(.08f, E.Radius);
            const float Elapsed = E.MaxLife - E.Life;
            const int32 FirstEmission = 1 + FMath::CeilToInt(ArtilleryWakeDelay * EmissionRate);
            const int32 First = FMath::Max(FirstEmission, FMath::CeilToInt((Elapsed - FSiegeEffect::HellcoreSmokeLifetime) * EmissionRate));
            const int32 Last = FMath::FloorToInt(FMath::Min(Elapsed, Flight) * EmissionRate);
            const uint32 Seed = HashCombineFast(GetTypeHash(E.A), GetTypeHash(E.B));
            for (int32 Emission = First; Emission <= Last; ++Emission) {
                const float Born = Emission / EmissionRate;
                const float Frames = FMath::Max(0.f, Elapsed - Born) * SourceRate;
                const float Travel = (1.f - FMath::Pow(Drag, Frames)) / (1.f - Drag);
                const FVector Origin = ShellPosition(E, Born / Flight);
                FRandomStream Random(int32(HashCombineFast(Seed, GetTypeHash(Emission))));
                for (int32 Puff = 0; Puff < 3; ++Puff) {
                    const float Lifetime = Random.FRandRange(42.f, 62.f);
                    const float Size = Random.FRandRange(8.f, 12.f) + .144f * Frames;
                    const float Spin = Random.FRandRange(-PI, PI);
                    const FVector Direction = Random.VRand();
                    const float PuffSpeed = Random.FRandRange(.20f, .64f);
                    const FVector Jitter(Random.FRandRange(-1.2f, 1.2f), Random.FRandRange(-1.2f, 1.2f),
                        Random.FRandRange(-1.2f, 1.2f));
                    if (Frames >= Lifetime) continue;
                    const float Rise = .12f * Frames + .003f * Frames * Frames;
                    const FVector At = Origin + SourceScale * (Jitter + Direction * (PuffSpeed * Travel) + FVector(0,0,Rise));
                    Wisp(At, 2.f * SourceScale * Size, Frames / Lifetime, Spin, 2);
                }
            }
        } else if(E.Kind==FSiegeEffect::ArtilleryWake) {
            // Start the trail from the shell's position after it clears the flash.
            const float Flight=FMath::Max(.08f,E.Radius),Elapsed=E.MaxLife-E.Life;
            const float Travel=float(FVector::Dist(E.A,E.B));
            const int32 Count=FMath::Clamp(FMath::CeilToInt(Travel/36),4,48);
            for(int32 S=0;S<Count;++S) {
                const float Born=float(S)/Count*Flight+.055f+ArtilleryWakeDelay;
                if(Born>Flight||Born>Elapsed)break;
                const float Seconds=Elapsed-Born;
                if(Seconds>=1.4f)continue;
                const float Age=Seconds/1.4f;
                const float Phase=S*2.399963f+E.A.X*.011f;
                const FVector Drift(FMath::Sin(Phase+Age*2)*Age*19,FMath::Cos(Phase*.83f+Age*3)*Age*22,Age*(34+S%4*5));
                const FVector At=ShellPosition(E,Born/Flight)+Drift;
                const float Fade=FMath::SmoothStep(0.f,.08f,Age)*(1-FMath::SmoothStep(.32f,1.f,Age));
                Volume(At,24+Age*27,.9f*Fade,FLinearColor(.018f,.018f,.018f));
                for(int32 Puff=0;Puff<3;++Puff) {
                    const float Angle=Phase+Puff*2.399963f;
                    const float PuffAge=Seconds/(1.f+(S+Puff)%5*.1f);
                    if(PuffAge>=1)continue;
                    const FVector Spread(FMath::Cos(Angle),FMath::Sin(Angle),Puff*.35f);
                    const float Size=50+(S+Puff*2)%5*5+PuffAge*49;
                    Wisp(At+Spread*(4+PuffAge*19),Size,PuffAge,Angle+PuffAge*.65f,1);
                }
            }
        } else if(E.Kind>=2&&E.Kind<=4) {
            const int32 Tint=E.Kind==2?21:E.Kind==3?22:23;
            const FLinearColor Color=EnergyColors[E.Kind-2];
            const bool Branch=E.Kind==4&&E.Radius<=0;
            const float Width=(E.Kind==2?31:E.Kind==3?26:24)*(Branch?.5f:1);
            const float BeamAge=Branch?.93f+.07f*T:T;
            const float Length=FVector::Dist(E.A,E.B);
            auto BeamPoint=[&](float Along){return FMath::Lerp(E.A,E.B,Along)+FVector(0,0,Branch?FMath::Sin(Along*PI)*FMath::Clamp(Length*.25f,35.f,70.f):0);};
            // Secondary links lift clear of uneven ground while retaining the
            // exact impact and victim endpoints. The main beam stays straight.
            const int32 Sections=Branch?4:1;
            for(int32 S=0;S<Sections;++S){const FVector From=BeamPoint(float(S)/Sections),To=BeamPoint(float(S+1)/Sections);Quad(From,To,Width*2.8f,Tint,BeamAge);Quad(From,To,Width,E.Kind,BeamAge);}
            if(E.IsSustainedLaser())
                EnergyImpact(E.B,E.Kind-2,FSiegeEffect::LaserImpactFrame(E.MaxLife-E.Life),1.f);
            if(!Branch) {
                constexpr double NozzleUV=(23.5-4.5)/183.;
                const double FlashLength=Width*4.8;
                const FVector Center=E.A+D*((.5-NozzleUV)*FlashLength);
                const FVector View=(Camera->GetComponentLocation()-Center).GetSafeNormal();
                const FQuat Pose=FRotationMatrix::MakeFromXZ(D,View).ToQuat();
                LaserMuzzles.Emplace(Pose,Center,FVector(FlashLength/100,FlashLength*.85/100,1));

                const float Age=FMath::Max(0.f,E.MaxLife-E.Life);
                const float Cycle=FMath::Clamp(E.MaxLife,.001f,.42f);
                const float Frame=FMath::Fmod(Age,Cycle)*(60.f/Cycle);
                const float Attack=FMath::Lerp(.65f,1.f,FMath::SmoothStep(0.f,.035f,Age));
                const float Release=FMath::SmoothStep(0.f,.036f,E.Life);
                LaserMuzzleData.Append({E.Kind+8.f,Attack*Release,FMath::Min(Frame,59.999f)});
            }
            if(E.Kind==4) {
                const int32 BeamSamples=FMath::Clamp(FMath::CeilToInt(Length/200),1,10);
                const FQuat Rotation=FRotationMatrix::MakeFromZ(D).ToQuat();
                const float Energy=Branch?.14f:.55f;
                for(int32 S=0;S<BeamSamples;++S)Light(BeamPoint((S+.5f)/BeamSamples),Color,1.25f*Energy,460.f,10,Length/BeamSamples*.85f,Rotation,0,2);
            } else {
                // Keep the lights at a consistent height above the terrain and
                // distribute their energy by segment length as the target moves.
                constexpr int32 BeamSamples=6;
                constexpr float GroundLightHeight=115.f;
                const bool Fortress=E.Kind==3;
                const FVector Delta=E.B-E.A;
                const float SegmentLength=Delta.Size2D()/BeamSamples;
                const FQuat Rotation=FRotationMatrix::MakeFromZ(Delta.GetSafeNormal2D(SMALL_NUMBER,FVector::ForwardVector)).ToQuat();
                const float Fade=FMath::Min(1.f,(1-T)*8);
                const float BeamStrength=(Fortress?.19f:.155f)*(SegmentLength/200)*Fade;
                const float BeamRadius=Fortress?250.f:235.f;
                for(int32 S=0;S<BeamSamples;++S) {
                    const FVector At=BeamPoint((S+.5f)/BeamSamples);
                    Light(WorldAt(At.X,At.Y,GroundLightHeight),Color,BeamStrength,BeamRadius,12,SegmentLength,Rotation,0,2);
                }
            }
        } else if(E.Kind==5) {
            const FTransform Pose=MissilePose(E.A,E.B,T);
            Rockets.Add(Pose);
            const FVector Forward=Pose.GetUnitAxis(EAxis::X);
            const FVector Nozzle=Pose.TransformPosition(MissileFlare);
            const float Phase=E.MaxLife-E.Life+float(E.A.X*.0023+E.A.Y*.0017);
            const float Pulse=FMath::Sin(Phase*29.f)*.55f+FMath::Sin(Phase*47.f)*.45f;
            const float Length=77.f+Pulse*9.f;
            const FVector Center=Nozzle-Forward*(Length*.5f);
            const FQuat ViewPlane=FRotationMatrix::MakeFromXZ(Forward,Camera->GetComponentLocation()-Nozzle).ToQuat();
            for(float Angle:{PI*.25f,-PI*.25f}) {
                FX.Emplace(FQuat(Forward,Angle)*ViewPlane,Center,FVector(Length/100,(22.f+Pulse*2.f)/100,1));
                Data.Emplace(5,Phase);
            }
            Sprite(Nozzle-Forward*8,23,34,Phase);
            Light(Nozzle-Forward*14,FLinearColor(1,.73f,.45f),.115f+.018f*Pulse,146,5,0,FQuat::Identity,.28f,4);
        } else if(E.Kind==FSiegeEffect::PulseMuzzle) {
            RenderCannonMuzzle(E.A,D,FMath::Max(0.f,E.MaxLife-E.Life));
        } else if(E.Kind==FSiegeEffect::ArtilleryMuzzle||E.Kind==FSiegeEffect::TracerMuzzle) {
            const bool bArtillery=E.Kind==FSiegeEffect::ArtilleryMuzzle;
            constexpr float PeakTime=FSiegeEffect::ArtilleryMuzzlePeakTime;
            constexpr float Duration=FSiegeEffect::ArtilleryMuzzleDuration;
            const float PlaybackRate=bArtillery?1.f:Duration/FSiegeEffect::TracerMuzzleDuration;
            const float Age=FMath::Max(0.f,E.MaxLife-E.Life)*PlaybackRate;
            if(Age<Duration) {
                // Reach the authored peak promptly and show the taper over a longer interval.
                const float Frame=Age<PeakTime?29.f*Age/PeakTime:
                    29.f+30.f*(Age-PeakTime)/(Duration-PeakTime);
                const double Span=bArtillery?140.:35.;
                // Project the source canvas with its nozzle at local x = 0.
                const FVector Center=E.A+D*(.52*Span);
                const FVector Size(1.20*Span/100.,1.02*Span/100.,1.);
                const FVector View=(Camera->GetComponentLocation()-Center).GetSafeNormal();
                const FQuat Pose=FRotationMatrix::MakeFromXZ(D,View).ToQuat();
                Muzzles.Emplace(Pose,Center,Size);
                MuzzleData.Append({9.f,Frame/59.f,Frame});
                if(bArtillery) {
                    const float Glow=FMath::SmoothStep(0.f,PeakTime*.8f,Age)*
                        (1.f-FMath::SmoothStep(PeakTime,PeakTime+.12f,Age));
                    Light(E.A+D*18.f,FLinearColor(1.f,.65f,.29f),Glow,450.f,12.f,0.f,FQuat::Identity,.23f,7.f);
                }
            }
            if(bArtillery)DrawMuzzleSmoke(E,D,Billboard,Muzzles,MuzzleData);
        } else if(E.Kind==FSiegeEffect::MachineGunMuzzle) {
            DrawMuzzleSmoke(E,D,Billboard,Muzzles,MuzzleData);
            DrawMachineGunFlash(E,D,Camera->GetComponentLocation(),Muzzles,MuzzleData);
            const float Age=FMath::Max(0.f,E.MaxLife-E.Life);
            if(Age<.09f) {
                Light(E.A+D*8.f,FLinearColor(1.f,.71f,.29f),.18f*FMath::Square(1-Age/.09f),145.f,5.f);
            }
        } else if(E.Kind==6) {
            if(E.Radius>0) {
                Sprite(E.A,29,17,T);
                Light(E.A,FLinearColor(1,.7f,.28f),.14f*FMath::Square(1-T),E.Radius,5);
            } else {
                Sprite(E.A,46,6,T);Light(E.A,FLinearColor(1,.7f,.28f),.8f*(1-T));
            }
        } else if (E.Kind == FSiegeEffect::ArtilleryWave) {
            const FLinearColor Color = E.VeteranArtillery ? FLinearColor(.11f,.35f,1.f) : FLinearColor(1.f,.25f,.045f);
            if (T < .32f) {
                Light(E.A + FVector(0,0,50), Color, 2.1f * FMath::Square(1.f - T / .32f),
                      E.Radius, 22, 0, FQuat::Identity, .27f, 6);
            }
            if (!E.VeteranArtillery) continue;
            const float Front = E.Radius * HellcoreWaveFront(T);
            const float LightRadius = FMath::Min(E.Radius, FMath::Clamp(E.Radius - Front + 22.f, 55.f, 86.f));
            const float LitFront = FMath::Min(Front, E.Radius - LightRadius);
            const float Strength = FMath::SmoothStep(.20f,.40f,T) * (1.f - FMath::SmoothStep(.85f,1.f,T));
            constexpr int32 WaveLights = 16;
            for (int32 Sample = 0; Sample < WaveLights; ++Sample) {
                const float Angle = 2.f * PI * Sample / WaveLights;
                const FVector2D Offset(FMath::Cos(Angle) * LitFront, FMath::Sin(Angle) * LitFront);
                const FVector At = WorldAt(E.A.X + Offset.X,E.A.Y + Offset.Y, 26.f);
                Light(At,Color,.05f*Strength,LightRadius,5,0,FQuat::Identity,.07f,5);
            }
        } else if(E.IsEnergyImpact()) {
            const bool Electric=E.IsElectricImpact();
            const bool Red=E.Kind==FSiegeEffect::RedLaserImpact;
            const float Age=E.MaxLife-E.Life;
            const float Cycle=Red?E.MaxLife:FSiegeEffect::LaserImpactCycle;
            const float Fade=Red?FMath::Max(.001f,E.MaxLife-FSiegeEffect::RedLaserBeamLifetime):FSiegeEffect::LaserImpactLifetime;
            const int32 Palette=Electric?(E.Kind==FSiegeEffect::VeteranElectricImpact?3:1):E.Kind-FSiegeEffect::VioletLaserImpact;
            EnergyImpact(E.A,Palette,FSiegeEffect::LaserImpactFrame(Age,Cycle),FMath::SmoothStep(0.f,Fade,E.Life),
                Electric,Red&&E.Radius<=0);
        } else if(E.Kind==11||E.Kind==FSiegeEffect::GuardianImpact) {
            const bool Blast=E.Kind==11;
            const float Size=Blast?(55+T*E.Radius*.85f):32+T*26;
            if(Blast) {
                if(T<.4f)Core(E.A+FVector(0,0,25+T*42),FVector::UpVector,Size*.6f,Size*.8f,1-T*2);
                for(int32 S=0;S<5;++S) {
                    const float Phase=S*2.399963f;const FVector Spread(FMath::Cos(Phase),FMath::Sin(Phase),.5f);
                    Volume(E.A+Spread*T*E.Radius*.3f+FVector(0,0,30+T*85),35+T*95,.65f*(1-T),FLinearColor(.065f,.06f,.05f));
                }
                Light(E.A+FVector(0,0,45),FLinearColor(1,.6f,.2f),12.f*(1-T),1050.f,35.f,0,FQuat::Identity,.25f,4);
            } else Sprite(E.A+FVector(0,0,T*8),Size,7,T);
            if(Blast&&T<.6f) {
                for(int32 S=0;S<9;++S) {
                    const float Angle=S*2.399963f;const FVector Dir(FMath::Cos(Angle),FMath::Sin(Angle),.2f+(S%3)*.17f);
                    const FVector P=E.A+Dir*(T*E.Radius*.9f)+FVector(0,0,70*T-65*T*T);
                    Core(P,Dir,19*(1-T),2.4f,1-T);
                }
            }
        }
    }
    const FVector Eye=Camera->GetComponentLocation();
    DrawMissileWakes(MissileWakes,MissileWakeTime,*MissileWakeMesh);
    DrawHellcoreWaves(*this,Effects,*ArtilleryWaveMesh);
    UpdateTankHeadlights();
    auto Upload=[](UInstancedStaticMeshComponent* C,const TArray<FTransform>& Instances,const TArray<FVector2f>& Custom) {
        if(C->GetInstanceCount()==Instances.Num()) {if(!Instances.IsEmpty())C->BatchUpdateInstancesTransforms(0,Instances,false,false,true);}
        else {C->ClearInstances();C->AddInstances(Instances,false,false,false);}
        for(int32 I=0;I<Custom.Num();++I) {
            const auto& Values=Custom[I];
            C->SetCustomDataValue(I,0,Values.X,false);
            if(C->NumCustomDataFloats>1)C->SetCustomDataValue(I,1,Values.Y,false);
        }
        C->MarkRenderStateDirty();
    };
    Upload(WeaponFX,FX,Data);Upload(CombatSmoke,Smoke,SmokeData);Upload(Missiles,Rockets,{});Upload(ProjectileCores,Cores,CoreData);Upload(NativeTracers,Tracers,{});FinishNativeWeapons();
    Upload(HellcoreProjectiles,Hellcores,{});
    auto UploadMuzzles=[](UInstancedStaticMeshComponent* Component,const TArray<FTransform>& Instances,const TArray<float>& Custom) {
        if(Component->GetInstanceCount()!=Instances.Num()) {
            Component->ClearInstances();
            Component->AddInstances(Instances,false,false,false);
        } else if(!Instances.IsEmpty()) {
            Component->BatchUpdateInstancesTransforms(0,Instances,false,false,true);
        }
        if(!Instances.IsEmpty()) {
            Component->SetCustomData(0,Instances.Num()-1,Custom);
            Component->MarkRenderInstancesDirty();
        }
    };
    UploadMuzzles(MuzzleFX,Muzzles,MuzzleData);
    UploadMuzzles(LaserMuzzleFX,LaserMuzzles,LaserMuzzleData);
    UploadMuzzles(LaserImpactFX,LaserImpacts,LaserImpactData);
    Lights.Sort([&](const FLight& A,const FLight& B){return A.Priority/(1+FVector::DistSquared(A.At,Eye)/16000000)>B.Priority/(1+FVector::DistSquared(B.At,Eye)/16000000);});
    if(Lights.Num()>64)Lights.SetNum(64);
    // Keep the actual projectile lights before allocating the remaining fog
    // budget to their wakes. Distant smoke cannot hide a nearby luminous core.
    Volumes.StableSort([&](const FVolume& A,const FVolume& B){return (A.Emission.GetMax()>0?10.:1.)/(1+FVector::DistSquared(A.At,Eye)/16000000)>(B.Emission.GetMax()>0?10.:1.)/(1+FVector::DistSquared(B.At,Eye)/16000000);});
    if(Volumes.Num()>64)Volumes.SetNum(64);
    while(CombatLights.Num()<Lights.Num()) {
        auto* L=NewObject<UPointLightComponent>(this);L->SetMobility(EComponentMobility::Movable);L->SetCastShadows(false);
        L->SetIntensityUnits(ELightUnits::Lumens);L->bUseInverseSquaredFalloff=true;L->bAffectTranslucentLighting=false;
        L->SetIntensity(0);L->RegisterComponent();CombatLights.Add(L);
    }
    for(int32 I=0;I<CombatLights.Num();++I) {
        auto* L=CombatLights[I].Get();L->SetVisibility(Lights.IsValidIndex(I));
        if(Lights.IsValidIndex(I)){
            const auto& R=Lights[I];L->SetWorldLocationAndRotation(R.At,R.Rotation);L->SetLightColor(R.Color);L->SetIntensity(R.Lumens);
            if(L->LightingChannels.bChannel2!=R.bImpactOnly)L->SetLightingChannels(!R.bImpactOnly,false,R.bImpactOnly);
            L->SetAttenuationRadius(R.Radius);L->SetSourceRadius(R.Source);L->SetSourceLength(R.Length);L->SetVolumetricScatteringIntensity(R.Scatter);
        }
    }
    while(CombatVolumes.Num()<Volumes.Num()) {
        auto* V=NewObject<ULocalFogVolumeComponent>(this);V->SetMobility(EComponentMobility::Movable);
        // UE multiplies radial and height coverage: zero height density also
        // cancels radial fog. Keep a shallow height field behind the sphere.
        V->HeightFogExtinction=2;V->HeightFogFalloff=1;V->FogPhaseG=.05f;V->FogEmissive=FLinearColor::Black;
        V->RegisterComponent();CombatVolumes.Add(V);
    }
    for(int32 I=0;I<CombatVolumes.Num();++I) {
        auto* V=CombatVolumes[I].Get();V->SetVisibility(Volumes.IsValidIndex(I));
        if(Volumes.IsValidIndex(I)){
            const auto& R=Volumes[I];V->SetWorldLocation(R.At);V->SetWorldScale3D(FVector(R.Radius/ULocalFogVolumeComponent::GetBaseVolumeSize()));
            V->SetRadialFogExtinction(R.Density);V->SetFogAlbedo(R.Albedo);V->SetFogEmissive(R.Emission);
        }
    }
}
