#include "SiegeWorld.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/LocalFogVolumeComponent.h"
#include "Camera/CameraComponent.h"
#include "Engine/GameViewportClient.h"
#include "ProceduralMeshComponent.h"

namespace {
constexpr int32 GuardianImpactKind=15;
constexpr float MissileScale=3.2f;
constexpr float MissileArc=80.f;
constexpr double WakeInterval=1.0/60;
constexpr double WakeLifetime=48.0/30;
constexpr int32 MaxMissileWakes=48;
constexpr double WakeNoiseLength=600*MissileScale;
// Flare1 is the authored exhaust anchor in Cruiser_Missile_small.s3o,
// after the S3O importer rotates and centers the model.
const FVector MissileFlare(-7.382991,0,1.209602);

FTransform MissilePose(const FVector& A,const FVector& B,float T) {
    const FVector Position=FMath::Lerp(A,B,T)+FVector(0,0,FMath::Sin(T*PI)*MissileArc);
    const FVector Tangent=B-A+FVector(0,0,FMath::Cos(T*PI)*MissileArc*PI);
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
        auto Position=[&](int32 Index){return Wake[Index].Position+FVector(0,0,8*MissileScale*FMath::Square(Age(Index)));};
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
            const double Taper=FMath::SmoothStep(0.,52.,Distance-Wake[0].Distance)
                *FMath::SmoothStep(0.,35.,Wake.Last().Distance-Distance);
            const double Radius=5.2*MissileScale*FMath::Lerp(1.05,2.65,Fraction)*FMath::Lerp(.65,1.,Taper);
            const double Along=Distance/WakeNoiseLength+Seed*13-Now*.03;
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

FVector ShellPosition(const FSiegeEffect& E,float T) {
    return FMath::Lerp(E.A,E.B,T)+FVector(0,0,4*T*(1-T)*FMath::Min(430.f,float(FVector::Dist(E.A,E.B))*.20f));
}
}

void ASiegeGameMode::UpdateTankHeadlights() {
    const float Intensity = IsRainyWeather() ? 2.f * FMath::SmoothStep(.5f, 1.f, static_cast<float>(RainAmount)) : 0.f;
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
            const FVector HeadAt=Tank.At+Tank.Rotation.RotateVector(HeadlampOffsets[Side]*2.5)+Forward*.8f;
            auto* Headlight=HeadlightLights[HeadlightIndex++].Get();
            Headlight->SetWorldLocationAndRotation(HeadAt,Tank.Rotation*HeadlightPitch);
            Headlight->SetIntensity(Intensity);
            Headlight->SetVisibility(true);
        }
    }
    for(int32 I=HeadlightIndex;I<HeadlightLights.Num();++I)HeadlightLights[I]->SetVisibility(false);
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
        auto& E=Effects[I];
        if(E.IsSustainedLaser()) {
            const int32* Target=Targets.Find(E.TargetId);
            UpdateSustainedLaser(E,Target?*Target:INDEX_NONE,Dt);
            if(E.Life<=0)Effects.RemoveAtSwap(I);
            continue;
        }
        const FVector PreviousTarget=E.B;
        if(E.TargetId>0&&(E.Kind==5||E.Kind==13||(E.Kind>=2&&E.Kind<=4))) {
            if(const int32* Index=Targets.Find(E.TargetId))if(Orcs[*Index].Alive)E.B=EnemyLocation(Orcs[*Index]);
        }
        if(E.Kind==5&&Dt>0)RecordMissileWake(E,PreviousTarget,Dt,MissileWakeTime,MissileWakes,NextMissileWakeId);
        E.Life-=Dt;if(E.Life>0)continue;
        const FSiegeEffect Hit=E;Effects.RemoveAtSwap(I);
        if(Hit.Kind==1) {
            // In-flight shells from older saves also use the current balance.
            const float Radius = TowerSpec(1).Splash;
            const float RadiusSquared = FMath::Square(Radius);
            const FVector2f Center(Hit.B.X, Hit.B.Y);
            SpawnArtilleryExplosion(WorldAt(Center.X, Center.Y, 15.f));
            for (int32 J = 0; J < Orcs.Num(); ++J) {
                const FSiegeOrc& Orc = Orcs[J];
                if (Orc.Alive && CanTarget(1, Orc.Kind) && FVector2f::DistSquared(Orc.Position, Center) <= RadiusSquared) {
                    Damage(J, Hit.Damage, 1, Hit.SourceTowerId);
                }
            }
        } else if(Hit.Kind==0||Hit.Kind==5||Hit.Kind==14) {
            if(Hit.Kind==5) PlayCombatSound(AirDefenseImpactSound,Hit.B,.85f);
            if(const int32* Index=Targets.Find(Hit.TargetId))if(Orcs[*Index].Alive) {
                const int32 J=*Index;
                if(Hit.Kind==5||FVector::DistSquared(EnemyLocation(Orcs[J]),Hit.B)<FMath::Square(90.f))Damage(J,Hit.Damage,Hit.Kind==5?3:Hit.Kind==14?7:0,Hit.SourceTowerId);
            }
            Effects.Add({Hit.B,Hit.B,.18f,.18f,Hit.Kind==0?GuardianImpactKind:7});
        }
    }
    if(!Camera)return;
    DrawFlamethrowers();
    NativeParticlesUsed.Reset();
    TArray<FTransform> FX,Smoke,Rockets,Cores,Tracers;TArray<FVector2f> Data,SmokeData,CoreData;
    struct FLight {FVector At;FLinearColor Color;float Lumens,Radius,Source,Length,Scatter,Priority;FQuat Rotation;};TArray<FLight> Lights;
    struct FVolume {FVector At;float Radius,Density;FLinearColor Albedo,Emission;};TArray<FVolume> Volumes;
    const FVector Facing=-Camera->GetForwardVector();
    const FQuat Billboard=FRotationMatrix::MakeFromXZ(Camera->GetRightVector(),Facing).ToQuat();
    auto Quad=[&](FVector A,FVector B,float Width,int32 Kind,float Age) {
        FVector D=B-A;const float Length=D.Size();
        FX.Emplace(FRotationMatrix::MakeFromXZ(D.GetSafeNormal(),Facing).ToQuat(),(A+B)*.5,FVector(FMath::Max(.5f,Length)/100,Width/100,1));
        Data.Emplace(Kind,Age);
    };
    auto Sprite=[&](FVector At,float Size,int32 Kind,float Age) {FX.Emplace(Billboard,At,FVector(Size/100,Size/100,1));Data.Emplace(Kind,Age);};
    auto Wisp=[&](FVector At,float Size,float Age,float Spin,int32 Style=0) {
        Smoke.Emplace(Billboard*FQuat(FVector::UpVector,Spin),At,FVector(Size/100,Size*.7f/100,1));SmokeData.Emplace(Style,FMath::Clamp(Age,0.f,1.f));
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
    for(auto& E:Effects) {
        if(E.Kind==FSiegeEffect::Flamethrower) continue;
        const float T=FMath::Clamp(1-E.Life/FMath::Max(.001f,E.MaxLife),0.f,1.f);
        const FVector D=(E.B-E.A).GetSafeNormal();
        if(E.Kind==1) {
            const FVector P=ShellPosition(E,T);
            const FVector Direction=(ShellPosition(E,FMath::Min(1.f,T+.01f))-ShellPosition(E,FMath::Max(0.f,T-.01f))).GetSafeNormal();
            // EDF battleship CEG lengths are scaled by the projectile's
            // source-frame travel. All four layers run back from its nose.
            constexpr float Scale=3.f,FrameTravel=600.f/30*Scale;
            constexpr float Body=2.492308f*FrameTravel;
            constexpr float InnerGlow=2.243077f*FrameTravel;
            const FVector Head=P-Direction*(Body*.16f);
            const float ExitFade=1-FMath::SmoothStep(0.f,FrameTravel,float(FVector::Dist(E.A,P)));
            // Recoil's camera-oriented muzzle flame has two perpendicular
            // sides at 45 degrees to the view, with an empty front texture.
            const FVector ViewRay=(Camera->GetComponentLocation()-P).GetSafeNormal();
            const FQuat ViewPlane=FRotationMatrix::MakeFromXZ(Direction,ViewRay).ToQuat();
            const FQuat SideA=FQuat(Direction,PI*.25f)*ViewPlane;
            const FQuat SideB=FQuat(Direction,-PI*.25f)*ViewPlane;
            auto ShellLayer=[&](float Length,float HalfWidth,int32 Style) {
                const FVector Center=P-Direction*(Length*.5f);
                const FVector Dimensions(Length/100,HalfWidth*2*Scale/100,1);
                FX.Emplace(SideA,Center,Dimensions);
                FX.Emplace(SideB,Center,Dimensions);
                Data.Emplace(Style,ExitFade);
                Data.Emplace(Style,ExitFade);
            };
            ShellLayer(Body,11.4f,1);
            ShellLayer(InnerGlow,22.8f,25);
            ShellLayer(1.121539f*FrameTravel,18.24f,26);
            ShellLayer(2.367693f*FrameTravel,6.27f,27);
            Sprite(P-Direction*(InnerGlow*.5f),28.f,28,ExitFade);

            const FQuat Rotation=FRotationMatrix::MakeFromZ(Direction).ToQuat();
            Light(Head,FLinearColor(1,.9f,.3f),.9f*(1-ExitFade),80,11,Body*.15f,Rotation,.25f,5);
            Light(Head,FLinearColor(1,.8f,.2f),.4f*(1-ExitFade),150,22,Body*.25f,Rotation,.14f,4);
            Light(Head,FLinearColor(1,.67f,.08f),.1f*(1-ExitFade),240,30,Body*.35f,Rotation,.05f,3);
        } else if(E.Kind==13) {
            RenderNativeWeapon(E,E.A,D.Rotation().Quaternion());
            Sprite(E.B+Facing*6,76,E.VeteranBeam?33:32,E.MaxLife-E.Life);
            const int32 Count=FMath::Clamp(FMath::CeilToInt(FVector::Dist(E.A,E.B)/560),1,3);
            const FLinearColor BeamLight=E.VeteranBeam?FLinearColor(1,.19f,.008f):FLinearColor(.2f,.55f,1);
            for(int32 I=0;I<Count;++I)Light(FMath::Lerp(E.A,E.B,(I+.5f)/Count),BeamLight,.6f,270,7,0,FQuat::Identity,0,2);
        } else if(E.Kind==14) {
            const FVector P=FMath::Lerp(E.A,E.B,T);
            const FQuat Rotation=FQuat::FindBetweenNormals(TracerAxis,D);
            Tracers.Emplace(Rotation,P-D*32.5f-Rotation.RotateVector(TracerCenter*TracerScale),TracerScale);
            Light(P,FLinearColor(1,.5f,.08f),.10f,120,3);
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
        } else if(E.Kind==12) {
            // Sample the world-space wake behind the tail. Each group spreads
            // and rises from its emission point for up to 1.4 seconds.
            const float Flight=FMath::Max(.08f,E.Radius),Elapsed=E.MaxLife-E.Life;
            const float Travel=float(FVector::Dist(E.A,E.B));
            const int32 Count=FMath::Clamp(FMath::CeilToInt(Travel/36),4,48);
            for(int32 S=0;S<Count;++S) {
                const float Along=float(S)/Count;
                const float Born=Along*Flight+.055f;
                if(Born>Flight||Born>Elapsed)break;
                const float Seconds=Elapsed-Born;
                if(Seconds>=1.4f)continue;
                const float Age=Seconds/1.4f;
                const float Phase=S*2.399963f+E.A.X*.011f;
                const FVector Drift(FMath::Sin(Phase+Age*2)*Age*19,FMath::Cos(Phase*.83f+Age*3)*Age*22,Age*(34+S%4*5));
                const FVector At=ShellPosition(E,Along)+Drift;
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
            const FLinearColor Color=E.Kind==2?FLinearColor(.75f,.25f,1):E.Kind==3?FLinearColor(.3f,.7f,1):FLinearColor(1,.2f,.2f);
            const bool Branch=E.Kind==4&&E.Radius<=0;
            const float Width=(E.Kind==2?31:E.Kind==3?26:24)*(Branch?.5f:1);
            const float BeamAge=Branch?.93f+.07f*T:T;
            const float Length=FVector::Dist(E.A,E.B);
            auto BeamPoint=[&](float Along){return FMath::Lerp(E.A,E.B,Along)+FVector(0,0,Branch?FMath::Sin(Along*PI)*FMath::Clamp(Length*.25f,35.f,70.f):0);};
            // Secondary links lift clear of uneven ground while retaining the
            // exact impact and victim endpoints. The main beam stays straight.
            const int32 Sections=Branch?4:1;
            for(int32 S=0;S<Sections;++S){const FVector From=BeamPoint(float(S)/Sections),To=BeamPoint(float(S+1)/Sections);Quad(From,To,Width*2.8f,Tint,BeamAge);Quad(From,To,Width,E.Kind,BeamAge);}
            Sprite(E.A,Branch?35:75,E.Kind+6,Branch?.6f+.4f*T:T);Sprite(E.B,Branch?45:90,E.Kind+6,Branch?.6f+.4f*T:T);
            if(E.Kind==4) {
                const int32 BeamSamples=FMath::Clamp(FMath::CeilToInt(Length/200),1,10);
                const FQuat Rotation=FRotationMatrix::MakeFromZ(D).ToQuat();
                const float Energy=Branch?.14f:.55f;
                for(int32 S=0;S<BeamSamples;++S)Light(BeamPoint((S+.5f)/BeamSamples),Color,1.25f*Energy,460.f,10,Length/BeamSamples*.85f,Rotation,0,2);
                Light(E.B+FVector(0,0,20),Color,2.5f*Energy,560.f,16,0,FQuat::Identity,0,3);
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
                Light(WorldAt(E.B.X,E.B.Y,GroundLightHeight),Color,(Fortress?.18f:.17f)*Fade,225.f,16,0,FQuat::Identity,0,3);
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
        } else if(E.Kind==6) {
            if(E.Radius>0) {
                Sprite(E.A,29,17,T);
                Light(E.A,FLinearColor(1,.7f,.28f),.14f*FMath::Square(1-T),E.Radius,5);
            } else {
                Sprite(E.A,46,6,T);Light(E.A,FLinearColor(1,.7f,.28f),.8f*(1-T));
            }
        } else if((E.Kind>=7&&E.Kind<=11)||E.Kind==GuardianImpactKind) {
            const bool Blast=E.Kind==11;
            const bool GuardianImpact=E.Kind==GuardianImpactKind;
            const float Size=Blast?(55+T*E.Radius*.85f):E.Kind==10?70+T*E.Radius*.65f:32+T*26;
            if(Blast) {
                if(T<.4f)Core(E.A+FVector(0,0,25+T*42),FVector::UpVector,Size*.6f,Size*.8f,1-T*2);
                for(int32 S=0;S<5;++S) {
                    const float Phase=S*2.399963f;const FVector Spread(FMath::Cos(Phase),FMath::Sin(Phase),.5f);
                    Volume(E.A+Spread*T*E.Radius*.3f+FVector(0,0,30+T*85),35+T*95,.65f*(1-T),FLinearColor(.065f,.06f,.05f));
                }
            } else Sprite(E.A+FVector(0,0,T*8),Size,GuardianImpact?7:E.Kind,T);
            if(!GuardianImpact&&E.Kind!=8&&E.Kind!=9) {
                const FLinearColor Color=E.Kind==10?FLinearColor(1,.2f,.2f):FLinearColor(1,.6f,.2f);
                const float ImpactStrength=Blast?12.f:E.Kind==10?.8f:2.5f;
                Light(E.A+FVector(0,0,45),Color,ImpactStrength*(1-T),Blast?1050.f:520.f,Blast?35:10,0,FQuat::Identity,Blast?.25f:0,Blast?4:2);
            }
            if(Blast||E.Kind==10) {
                const float Radius=FMath::Max(12.f,E.Radius*T);
                if(!Blast){FX.Emplace(FQuat::Identity,E.A+FVector(0,0,3),FVector(Radius*2/100,Radius*2/100,1));Data.Emplace(31,T);}
                for(int32 S=0;S<9;++S) {
                    const float Angle=S*2.399963f;const FVector Dir(FMath::Cos(Angle),FMath::Sin(Angle),.2f+(S%3)*.17f);
                    const FVector P=E.A+Dir*(T*E.Radius*.9f)+FVector(0,0,70*T-65*T*T);
                    if(T<.6f){if(Blast)Core(P,Dir,19*(1-T),2.4f,1-T);else Quad(P-Dir*19*(1-T),P,2.4f,23,T);}
                }
            }
        }
    }
    const FVector Eye=Camera->GetComponentLocation();
    DrawMissileWakes(MissileWakes,MissileWakeTime,*MissileWakeMesh);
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
