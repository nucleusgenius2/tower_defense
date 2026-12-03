#include "SiegeWorld.h"
#include "SiegeTankSpriteLayout.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/LocalFogVolumeComponent.h"
#include "Camera/CameraComponent.h"

namespace {
FVector ShellPosition(const FSiegeEffect& E,float T) {
    return FMath::Lerp(E.A,E.B,T)+FVector(0,0,4*T*(1-T)*FMath::Min(430.f,float(FVector::Dist(E.A,E.B))*.20f));
}
}

void ASiegeGameMode::UpdateWeaponFX(float Dt) {
    TMap<int32,int32> Targets;
    if(!Effects.IsEmpty()){Targets.Reserve(Orcs.Num());for(int32 I=0;I<Orcs.Num();++I)if(Orcs[I].Alive)Targets.Add(Orcs[I].Id,I);}
    for(int32 I=Effects.Num()-1;I>=0;--I) {
        // Stable IDs prevent a missile from switching victims after swap removal.
        auto& E=Effects[I];
        if(E.TargetId>0&&(E.Kind==5||E.Kind==13||(E.Kind>=2&&E.Kind<=4))) {
            if(const int32* Index=Targets.Find(E.TargetId))if(Orcs[*Index].Alive)E.B=EnemyLocation(Orcs[*Index]);
        }
        E.Life-=Dt;if(E.Life>0)continue;
        const FSiegeEffect Hit=E;Effects.RemoveAtSwap(I);
        if(Hit.Kind==1) {
            for(int32 J=0;J<Orcs.Num();++J)if(Orcs[J].Alive&&Orcs[J].Kind!=2&&FVector2f::DistSquared(Orcs[J].Position,FVector2f(Hit.B.X,Hit.B.Y))<=FMath::Square(Hit.Radius>0?Hit.Radius:300.f))Damage(J,Hit.Damage,1,Hit.SourceTowerId);
            Effects.Add({Hit.B,Hit.B,.9f,.9f,11,0,0,Hit.Radius>0?Hit.Radius:300.f});
        } else if(Hit.Kind==0||Hit.Kind==5||Hit.Kind==14) {
            if(const int32* Index=Targets.Find(Hit.TargetId))if(Orcs[*Index].Alive) {
                const int32 J=*Index;
                if(Hit.Kind==5||FVector::DistSquared(EnemyLocation(Orcs[J]),Hit.B)<FMath::Square(90.f))Damage(J,Hit.Damage,Hit.Kind==5?3:Hit.Kind==14?7:0,Hit.SourceTowerId);
            }
            Effects.Add({Hit.B,Hit.B,.18f,.18f,7});
        }
    }
    if(!Camera)return;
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
        const float T=FMath::Clamp(1-E.Life/FMath::Max(.001f,E.MaxLife),0.f,1.f);
        const FVector D=(E.B-E.A).GetSafeNormal();
        if(E.Kind==1) {
            const FVector P=ShellPosition(E,T);
            const FVector Direction=(ShellPosition(E,FMath::Min(1.f,T+.01f))-ShellPosition(E,FMath::Max(0.f,T-.01f))).GetSafeNormal();
            // EDF_Battleship_Weapon: velocity 600, CEG body -2.492308,
            // size 11.4; source units map to 3cm. No camera-facing light cards.
            constexpr float Scale=3,Body=2.492308f*600/30*Scale;
            const FVector Head=P-Direction*(Body*.16f);
            const FQuat Rotation=FRotationMatrix::MakeFromZ(Direction).ToQuat();
            // Native M5 projectile, with its authored head and ribbon. Tint is
            // applied to a template copy, preserving the original asset.
            RenderNativeWeapon(E,P,Direction.Rotation().Quaternion());
            // Terrain lighting stays local: a flying shell has no ten-metre
            // pool of light. Its largest surface-light radius is 2.4 metres.
            Light(Head,FLinearColor(1,.9f,.3f),.9f,80,11,Body*.15f,Rotation,.25f,5);
            Light(Head,FLinearColor(1,.8f,.2f),.4f,150,22,Body*.25f,Rotation,.14f,4);
            Light(Head,FLinearColor(1,.67f,.08f),.1f,240,30,Body*.35f,Rotation,.05f,3);
        } else if(E.Kind==13) {
            RenderNativeWeapon(E,E.A,D.Rotation().Quaternion());
            const int32 Count=FMath::Clamp(FMath::CeilToInt(FVector::Dist(E.A,E.B)/240),1,7);
            const FLinearColor BeamLight=E.VeteranBeam?FLinearColor(1,.25f,.05f):FLinearColor(.2f,.55f,1);
            for(int32 I=0;I<Count;++I)Light(FMath::Lerp(E.A,E.B,(I+.5f)/Count),BeamLight,.6f,270,7,0,FQuat::Identity,0,2);
        } else if(E.Kind==14) {
            const FVector P=FMath::Lerp(E.A,E.B,T);
            const FQuat Rotation=FQuat::FindBetweenNormals(TracerAxis,D);
            Tracers.Emplace(Rotation,P-D*32.5f-Rotation.RotateVector(TracerCenter*TracerScale),TracerScale);
            Light(P,FLinearColor(1,.5f,.08f),.10f,120,3);
        } else if(E.Kind==0) {
            const FVector P=FMath::Lerp(E.A,E.B,T),Direction=D;
            // CBitmapMuzzleFlame dimensions at the source's 30Hz, retaining
            // the actual textures and both nose-anchored glow layers.
            const float SourceScale=E.Kind==0?.65f:3.f;
            const float Body=(E.Kind==0?4.3076923f*650:2.492308f*600)/30*SourceScale;
            const float Width=(E.Kind==0?9.5f:11.4f)*2*SourceScale;
            Quad(P-Direction*Body,P,Width,E.Kind,0);
            // All light layers share the luminous head. From the hot inner
            // glow to the wide faint halo, neither centre nor hue jumps.
            const FVector BulletHead=P-Direction*(Body*.16f);
            Quad(BulletHead-Direction*(Body*.42f),BulletHead+Direction*(Body*.42f),Width*1.4f,13,0);
            Quad(BulletHead-Direction*(Body*.65f),BulletHead+Direction*(Body*.65f),Width*2.5f,14,0);
            Quad(BulletHead-Direction*(Body*.90f),BulletHead+Direction*(Body*.90f),Width*4.f,16,0);
            Light(P,FLinearColor(1,.72f,.28f),.35f);
        } else if(E.Kind==12) {
            // Smoke has its own lifetime, so the wake remains after impact.
            // Fixed emission positions and deterministic turbulent drift avoid
            // a tail glued to the current shell or expensive particle actors.
            const float Flight=FMath::Max(.08f,E.Radius),Elapsed=E.MaxLife-E.Life;
            const float Travel=float(FVector::Dist(E.A,E.B));
            const int32 Count=FMath::Clamp(FMath::CeilToInt(Travel/45),4,32);
            const float Step=Flight/Count;
            for(int32 S=0;S<=Count;++S) {
                const float Born=S*Step,Age=(Elapsed-Born)/1.4f;
                if(Age<0||Age>=1)continue;
                const float Phase=S*2.399963f+E.A.X*.011f;
                const FVector Drift(FMath::Sin(Phase+Age*3)*Age*14,FMath::Cos(Phase*.83f+Age*4)*Age*19,Age*38);
                const FVector At=ShellPosition(E,FMath::Clamp(Born/Flight,0.f,1.f))+Drift;
                const float Size=32+Age*52+(S%3)*3;
                const float Fade=FMath::SmoothStep(0.f,.06f,Age)*(1-FMath::SmoothStep(.4f,1.f,Age));
                Volume(At,Size,1.25f*Fade,FLinearColor(.055f,.06f,.065f));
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
            const int32 BeamSamples=FMath::Clamp(FMath::CeilToInt(Length/200),1,10);
            const FQuat Rotation=FRotationMatrix::MakeFromZ(D).ToQuat();
            const float Energy=E.Kind==4?(Branch?.14f:.55f):1;
            for(int32 S=0;S<BeamSamples;++S)Light(BeamPoint((S+.5f)/BeamSamples),Color,1.25f*Energy,460,10,Length/BeamSamples*.85f,Rotation,0,2);
            Light(E.B+FVector(0,0,20),Color,2.5f*Energy,560,16,0,FQuat::Identity,0,3);
        } else if(E.Kind==5) {
            const FVector P=FMath::Lerp(E.A,E.B,T)+FVector(0,0,FMath::Sin(T*PI)*80);
            const FVector Forward=(E.B-E.A+FVector(0,0,FMath::Cos(T*PI)*80*PI)).GetSafeNormal();
            Rockets.Emplace(Forward.Rotation(),P,FVector(2.4));
            const FVector Nozzle=P-Forward*19;
            Quad(Nozzle-Forward*38,Nozzle,15,5,0);Sprite(Nozzle,27,6,.1f);
            for(int32 S=1;S<=8;++S)Wisp(P-Forward*(S*12+20)+FVector(0,0,S*1.5f),12+S*3,S/9.f,S);
            Light(Nozzle,FLinearColor(1,.54f,.16f),.5f);
        } else if(E.Kind==6) {
            Sprite(E.A,46,6,T);Light(E.A,FLinearColor(1,.7f,.28f),.8f*(1-T));
        } else if(E.Kind>=7&&E.Kind<=11) {
            const bool Blast=E.Kind==11;
            const float Size=Blast?(55+T*E.Radius*.85f):E.Kind==10?70+T*E.Radius*.65f:32+T*26;
            if(Blast) {
                if(T<.4f)Core(E.A+FVector(0,0,25+T*42),FVector::UpVector,Size*.6f,Size*.8f,1-T*2);
                for(int32 S=0;S<5;++S) {
                    const float Phase=S*2.399963f;const FVector Spread(FMath::Cos(Phase),FMath::Sin(Phase),.5f);
                    Volume(E.A+Spread*T*E.Radius*.3f+FVector(0,0,30+T*85),35+T*95,.65f*(1-T),FLinearColor(.065f,.06f,.05f));
                }
            } else Sprite(E.A+FVector(0,0,T*8),Size,E.Kind,T);
            const FLinearColor Color=E.Kind==8?FLinearColor(.75f,.25f,1):E.Kind==9?FLinearColor(.3f,.7f,1):E.Kind==10?FLinearColor(1,.2f,.2f):FLinearColor(1,.6f,.2f);
            Light(E.A+FVector(0,0,45),Color,(Blast?12.f:E.Kind==10?.8f:2.5f)*(1-T),Blast?1050:520,Blast?35:10,0,FQuat::Identity,Blast?.25f:0,Blast?4:2);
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
    struct FHeadlight {FVector At;FQuat Rotation;double Distance;int32 SpriteId;};TArray<FHeadlight,TInlineAllocator<4>> Nearest;
    int32 SpriteIndex=0;
    for(const auto& O:Orcs)if(O.Alive&&(O.Kind==1||O.Kind==3)) {
        const int32 SpriteId=O.Kind==3?SpriteIndex++:INDEX_NONE;
        const FVector At=WorldAt(O.Position.X,O.Position.Y,5);
        const FVector Forward=O.Velocity.IsNearlyZero()?FVector::ForwardVector:FVector(O.Velocity.X,O.Velocity.Y,0).GetSafeNormal();
        const FVector Up=FVector(Height(O.Position.X-20,O.Position.Y)-Height(O.Position.X+20,O.Position.Y),Height(O.Position.X,O.Position.Y-20)-Height(O.Position.X,O.Position.Y+20),40).GetSafeNormal();
        const FQuat Rotation=FRotationMatrix::MakeFromZX(Up,Forward).ToQuat();
        if(SpriteId==INDEX_NONE)for(const FVector& Offset:HeadlampOffsets) {
            const FVector Lamp=At+Rotation.RotateVector(Offset*2.5)+Forward*.8f;
            const float FacingWeight=FMath::Clamp(float(FVector::DotProduct((Camera->GetComponentLocation()-Lamp).GetSafeNormal(),Forward))+.12f,0.f,1.f);
            if(FacingWeight>.05f)Sprite(Lamp,10,32,1-FacingWeight);
        }
        const double CameraDistance=FVector::DistSquared(At,Camera->GetComponentLocation());
        if(Nearest.Num()<4)Nearest.Add({At,Rotation,CameraDistance,SpriteId});
        else {int32 Farthest=0;for(int32 I=1;I<4;++I)if(Nearest[I].Distance>Nearest[Farthest].Distance)Farthest=I;if(CameraDistance<Nearest[Farthest].Distance)Nearest[Farthest]={At,Rotation,CameraDistance,SpriteId};}
    }
    while(HeadlightLights.Num()<8) {
        auto* L=NewObject<USpotLightComponent>(this);L->SetMobility(EComponentMobility::Movable);L->SetCastShadows(false);
        L->SetAttenuationRadius(650);L->SetInnerConeAngle(13);L->SetOuterConeAngle(26);
        L->SetVolumetricScatteringIntensity(0);L->RegisterComponent();HeadlightLights.Add(L);
    }
    // Rear lamps have a separate, fixed eight-light budget and never consume
    // projectile lights. No light actors are created per tank or per frame.
    if(Nearest.ContainsByPredicate([](const FHeadlight& N){return N.SpriteId!=INDEX_NONE;}))while(TankTailLights.Num()<8) {
        auto* L=NewObject<USpotLightComponent>(this);L->SetMobility(EComponentMobility::Movable);L->SetCastShadows(false);
        L->SetIntensityUnits(ELightUnits::Lumens);L->bUseInverseSquaredFalloff=true;
        L->SetLightColor(FLinearColor(1,.008f,.002f));L->SetIntensity(8);L->SetAttenuationRadius(130);
        L->SetInnerConeAngle(25);L->SetOuterConeAngle(50);L->SetSourceRadius(3);
        L->SetVolumetricScatteringIntensity(0);L->RegisterComponent();TankTailLights.Add(L);
    }
    for(int32 I=0;I<8;++I) {
        const int32 Tank=I/2,Side=I%2;auto* L=HeadlightLights[I].Get();
        auto* Tail=TankTailLights.IsValidIndex(I)?TankTailLights[I].Get():nullptr;
        L->SetVisibility(Nearest.IsValidIndex(Tank));if(Tail)Tail->SetVisibility(false);
        if(!Nearest.IsValidIndex(Tank))continue;
        const auto& N=Nearest[Tank];const bool IsSprite=N.SpriteId!=INDEX_NONE;
        FVector HeadAt=N.At+N.Rotation.RotateVector(IsSprite?FVector(65,Side==0?-43:43,34):HeadlampOffsets[Side]*2.5);
        FVector TailAt=N.At+N.Rotation.RotateVector(FVector(-65,Side==0?-43:43,27));
        if(IsSprite&&N.SpriteId<TankSprites->GetInstanceCount()) {
            // Visible emitters follow the authored sprite fixtures exactly.
            // Occluded lights retain physical hull offsets and still light terrain.
            FTransform T;TankSprites->GetInstanceTransform(N.SpriteId,T);
            const int32 Frame=FMath::Clamp(FMath::RoundToInt(TankSprites->PerInstanceSMCustomData[N.SpriteId]),0,7);
            auto LampAt=[&](SiegeTankArt::FLamp P){return T.GetLocation()+Camera->GetRightVector()*((P.X/512-.5f)*280)-Camera->GetUpVector()*((P.Y/512-.5f)*280);};
            if(Side<SiegeTankArt::HeadCount[Frame])HeadAt=LampAt(SiegeTankArt::Head[Frame][Side]);
            if(Side<SiegeTankArt::TailCount[Frame])TailAt=LampAt(SiegeTankArt::Tail[Frame][Side]);
        }
        L->SetIntensityUnits(ELightUnits::Lumens);L->bUseInverseSquaredFalloff=true;
        L->SetIntensity(IsSprite?120:1200);L->SetSourceRadius(3);
        L->SetLightColor(IsSprite?FLinearColor::White:FLinearColor(.933f,.953f,.655f));
        L->SetWorldLocation(HeadAt);L->SetWorldRotation(N.Rotation*FRotator(-16,0,0).Quaternion());
        if(Tail&&IsSprite){Tail->SetVisibility(true);Tail->SetWorldLocation(TailAt);Tail->SetWorldRotation(N.Rotation*FRotator(-22,180,0).Quaternion());}
    }
    auto Upload=[](UInstancedStaticMeshComponent* C,const TArray<FTransform>& Instances,const TArray<FVector2f>& Custom) {
        if(C->GetInstanceCount()==Instances.Num()) {if(!Instances.IsEmpty())C->BatchUpdateInstancesTransforms(0,Instances,false,false,true);}
        else {C->ClearInstances();C->AddInstances(Instances,false,false,false);}
        for(int32 I=0;I<Custom.Num();++I){C->SetCustomDataValue(I,0,Custom[I].X,false);if(C->NumCustomDataFloats>1)C->SetCustomDataValue(I,1,Custom[I].Y,false);}
        C->MarkRenderStateDirty();
    };
    Upload(WeaponFX,FX,Data);Upload(CombatSmoke,Smoke,SmokeData);Upload(Missiles,Rockets,{});Upload(ProjectileCores,Cores,CoreData);Upload(NativeTracers,Tracers,{});FinishNativeWeapons();
    const FVector Eye=Camera->GetComponentLocation();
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
