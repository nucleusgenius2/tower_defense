#include "SiegeWorld.h"
#include "SiegeVehicleRender.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LocalFogVolumeComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

namespace {
using E=ESiegeAbility;
using namespace SiegeStrike;
constexpr int32 BomberEngineCount=2;
constexpr float BomberSmokeLifetime=2.45f;

struct FStrikeMesh {
    TArray<FVector> Positions;
    TArray<int32> Indices;
    TArray<FVector2D> UV,State,Shape,Motion;
    TArray<FLinearColor> Colors;

    void Add(FVector Position,FVector2D TextureUV,FVector2D Parameters,FLinearColor Color) {
        Positions.Add(Position);UV.Add(TextureUV);State.Add(Parameters);Colors.Add(Color);
    }

    void QuadIndices(int32 Base,int32 Stride) {
        Indices.Append({Base,Base+Stride,Base+1,Base+1,Base+Stride,Base+Stride+1});
    }

    void Upload(UProceduralMeshComponent& Mesh,int32 Index) const {
        const auto* Previous=Mesh.GetProcMeshSection(Index);
        if(Positions.IsEmpty()) {
            if(Previous&&Previous->bSectionVisible)Mesh.SetMeshSectionVisible(Index,false);
            return;
        }
        const bool SameTopology=Previous&&Previous->ProcVertexBuffer.Num()==Positions.Num()&&
            Previous->ProcIndexBuffer.Num()==Indices.Num()&&
            FMemory::Memcmp(Previous->ProcIndexBuffer.GetData(),Indices.GetData(),Indices.Num()*sizeof(int32))==0;
        if(SameTopology) {
            Mesh.UpdateMeshSection_LinearColor(Index,Positions,{},UV,State,Shape,Motion,Colors,{},false);
            if(!Previous->bSectionVisible)Mesh.SetMeshSectionVisible(Index,true);
        } else {
            Mesh.CreateMeshSection_LinearColor(Index,Positions,Indices,{},UV,State,Shape,Motion,Colors,{},false,false);
        }
    }
};

void GroundPatch(FStrikeMesh& Mesh,const ASiegeGameMode& Game,FVector2D Center,float Radius,
    float Mode,float Age,FLinearColor Color,bool Detailed) {
    const int32 Divisions=Detailed?24:8;
    const int32 First=Mesh.Positions.Num(),Stride=Divisions+1;
    for(int32 Y=0;Y<=Divisions;++Y)for(int32 X=0;X<=Divisions;++X) {
        const FVector2D Point=(FVector2D(X,Y)*(2.18/Divisions)-FVector2D(1.09));
        const FVector2D At=Center+Point*Radius;
        Mesh.Add(Game.WorldAt(At.X,At.Y,Detailed?12.f:15.f),
            Mode<0.f?Point*.5+FVector2D(.5):Point,{FMath::Abs(Mode),Age},Color);
        if(X<Divisions&&Y<Divisions)Mesh.QuadIndices(First+Y*Stride+X,Stride);
    }
}

void Sprite(FStrikeMesh& Mesh,FVector At,FVector Right,FVector Up,float Radius,
    float Mode,float Age,FLinearColor Color) {
    const int32 First=Mesh.Positions.Num();
    for(int32 Y=0;Y<2;++Y)for(int32 X=0;X<2;++X)
        Mesh.Add(At+(Right*(2*X-1)+Up*(2*Y-1))*Radius,{double(X),double(Y)},{Mode,Age},Color);
    Mesh.QuadIndices(First,2);
}

enum class ESunLightShape : uint8 { Shaft, ImpactGlow, Core, AttackCore, PreviewBeamGlow, EclipseCorona };

void SunLightBounds(FStrikeMesh& Mesh,FVector Anchor,float Radius,float Height,ESunLightShape Shape,
    FVector2D Animation,FLinearColor Tint) {
    const bool bSphere=Shape!=ESunLightShape::Shaft&&Shape!=ESunLightShape::PreviewBeamGlow;
    const int32 First=Mesh.Positions.Num();
    const float NearZ=bSphere?-Radius:0.f;
    const float FarZ=bSphere?Radius:Height;
    for(int32 Corner=0;Corner<8;++Corner) {
        const FVector Position=Anchor+FVector(Corner&1?Radius:-Radius,Corner&2?Radius:-Radius,Corner&4?FarZ:NearZ);
        Mesh.Add(Position,FVector2D(Anchor.X,Anchor.Y),FVector2D(Anchor.Z,Height),Tint);
        Mesh.Shape.Emplace(Radius,static_cast<float>(Shape));
        Mesh.Motion.Add(Animation);
    }
    constexpr int32 Faces[]={0,2,1,1,2,3,4,5,6,5,7,6,0,1,4,1,5,4,2,6,3,3,6,7,0,4,2,2,4,6,1,3,5,3,7,5};
    for(int32 Vertex:Faces)Mesh.Indices.Add(First+Vertex);
}

void SunEclipseSphere(FStrikeMesh& Mesh,FVector Center,FVector Eye,float Radius,float Age,FLinearColor Tint) {
    constexpr int32 Rings=24,Sides=48,Stride=Sides+1;
    static const TArray<FVector> Normals=[] {
        TArray<FVector> Result;
        Result.Reserve((Rings+1)*Stride);
        for(int32 Ring=0;Ring<=Rings;++Ring) {
            const double Latitude=UE_PI*Ring/Rings;
            for(int32 Side=0;Side<=Sides;++Side) {
                const double Longitude=UE_TWO_PI*Side/Sides;
                Result.Emplace(FMath::Sin(Latitude)*FMath::Cos(Longitude),
                    FMath::Sin(Latitude)*FMath::Sin(Longitude),FMath::Cos(Latitude));
            }
        }
        return Result;
    }();
    const int32 First=Mesh.Positions.Num();
    for(int32 Ring=0;Ring<=Rings;++Ring)for(int32 Side=0;Side<=Sides;++Side) {
        const int32 Index=Ring*Stride+Side;
        const FVector Normal=Normals[Index];
        const FVector Position=Center+Normal*Radius;
        const double Facing=FVector::DotProduct(Normal,(Eye-Position).GetSafeNormal());
        Mesh.Add(Position,{double(Side)/Sides,double(Ring)/Rings},{Facing,-1.-Age},Tint);
        if(Ring<Rings&&Side<Sides)Mesh.QuadIndices(First+Index,Stride);
    }
}

struct FSunSmokeLayer {
    float Lifetime,Radius,Growth,Opacity;
    FLinearColor Color;
};

void SunBeamSmoke(FStrikeMesh& Mesh,const ASiegeGameMode& Game,FVector2D Center,
    FVector Right,FVector Up,float Age,float Scale=1.f,float Opacity=1.f) {
    constexpr float Interval=4.f/30.f;
    constexpr FSunSmokeLayer Layers[]={
        {2.65f,35.f,47.f,.73f,FLinearColor(.19f,.19f,.20f)},
        {3.45f,39.f,42.f,.55f,FLinearColor(.26f,.27f,.29f)},
        {4.20f,62.f,32.f,.43f,FLinearColor(.36f,.37f,.39f)},
    };
    // A fixed emission clock keeps old smoke in the ground track as the shafts sweep onward.
    const int32 First=FMath::Max(0,FMath::CeilToInt((Age-Layers[2].Lifetime)/Interval));
    const int32 Last=FMath::FloorToInt(FMath::Min(Age,SunCharge)/Interval);
    for(int32 Tick=First;Tick<=Last;++Tick) {
        const float Birth=Tick*Interval;
        const float DriftAge=Age-Birth;
        const float FadeIn=FMath::SmoothStep(0.f,.18f,DriftAge);
        if(FadeIn<=0.f)continue;
        for(int32 Beam=0;Beam<SunBeamCount;++Beam) {
            float Strength;
            const FVector2D Contact=SunBeamContact(Center,Birth/SunCharge,Beam,Strength);
            if(Strength<.007f)continue;
            const FVector Ground=Game.WorldAt(Contact.X,Contact.Y,20.f);
            for(int32 Layer=0;Layer<UE_ARRAY_COUNT(Layers);++Layer) {
                const auto& Smoke=Layers[Layer];
                if(DriftAge>=Smoke.Lifetime)continue;
                const float Seed=Tick*2.3999632f+Beam*1.61f+Layer*2.09f;
                const float SizeVariation=1.f+.26f*FMath::Sin(Seed*1.71f);
                const float Radius=(Smoke.Radius+Smoke.Growth*DriftAge)*SizeVariation*Scale;
                const double Spread=13.+13.*DriftAge;
                const FVector Drift(DriftAge*18.+FMath::Cos(Seed)*Spread,
                    DriftAge*7.+FMath::Sin(Seed)*Spread,DriftAge*(22.+8.*SizeVariation)+Radius*.17);
                const float FadeOut=1.f-FMath::SmoothStep(.22f,Smoke.Lifetime,DriftAge);
                const float Alpha=Smoke.Opacity*FadeIn*FadeOut*FMath::Sqrt(Strength)*Opacity;
                const float Rotation=FMath::Sin(Seed*.63f)*.68f;
                const double Cos=FMath::Cos(Rotation),Sin=FMath::Sin(Rotation);
                Sprite(Mesh,Ground+Drift,Right*Cos+Up*Sin,Up*Cos-Right*Sin,Radius,
                    .5f+.5f*FMath::Sin(Seed),DriftAge/Smoke.Lifetime,Smoke.Color.CopyWithNewOpacity(Alpha));
            }
        }
    }
}

FVector RibbonSide(FVector Axis,FVector TowardEye) {
    const FVector Side=FVector::CrossProduct(Axis,TowardEye).GetSafeNormal();
    return Side.IsNearlyZero()?FVector::RightVector:Side;
}

void BomberJet(FStrikeMesh& Mesh,FVector Outlet,FVector Aft,FVector Eye,FVector2D Animation,float Coverage) {
    constexpr float Length=76.f,HalfWidth=17.f;
    // Airjets GL4 rotates the rectangular flame around the exhaust axis to face the camera.
    const FVector Side=RibbonSide(Aft,Eye-Outlet)*HalfWidth;
    const FVector Tip=Outlet+Aft*Length;
    const FLinearColor Tint(.1f,.4f,.6f,Coverage);
    const int32 First=Mesh.Positions.Num();
    Mesh.Add(Outlet-Side,{0,1},Animation,Tint);
    Mesh.Add(Outlet+Side,{1,1},Animation,Tint);
    Mesh.Add(Tip-Side,{0,0},Animation,Tint);
    Mesh.Add(Tip+Side,{1,0},Animation,Tint);
    Mesh.QuadIndices(First,2);
}

void BomberWake(FStrikeMesh& Mesh,FVector Ground,FVector Eye,int32 Plane,FVector Mount,float Age) {
    constexpr float SampleInterval=.1f;
    const float Tail=FMath::Max(0.f,Age-BomberSmokeLifetime);
    const float Head=FMath::Min(Age,BomberExitAge);
    if(Head<=Tail)return;

    const int32 Segments=FMath::CeilToInt((Head-Tail)/SampleInterval);
    TArray<FVector,TInlineAllocator<26>> Centers;
    for(int32 Index=0;Index<=Segments;++Index) {
        const float Birth=FMath::Lerp(Tail,Head,Index/float(Segments));
        const double Elapsed=Age-Birth;
        const FTransform Flight=BomberTransform(Ground,Plane,Birth);
        const double Phase=Plane*1.83+Mount.Y*.19;
        const double Eddy=FMath::SmoothStep(0.,.8,Elapsed);
        const FVector Drift(5.*Elapsed,18.*Elapsed+Eddy*11.*FMath::Sin(Birth*3.72+Phase),
            11.*Elapsed+Eddy*8.*FMath::Sin(Birth*6.21+Phase));
        const double ExhaustTravel=96.*(1.-FMath::Exp(-9.*Elapsed));
        Centers.Add(Flight.TransformPosition(Mount)-Flight.GetUnitAxis(EAxis::X)*ExhaustTravel+Drift);
    }
    const int32 First=Mesh.Positions.Num();
    const float Detached=FMath::SmoothStep(0.f,.22f,Age-Head);
    const double Seed=Plane*.137+Mount.Y*.014;
    for(int32 Index=0;Index<=Segments;++Index) {
        const float Birth=FMath::Lerp(Tail,Head,Index/float(Segments));
        const float Life=FMath::Clamp((Age-Birth)/BomberSmokeLifetime,0.f,1.f);
        const double Billow=(FMath::Sin(Birth*5.24+Seed*13.)+FMath::Sin(Birth*9.87+Seed*6.))*3.5;
        const double HalfWidth=13.+(32.+Billow)*Life;
        const float EndFade=FMath::Lerp(1.f-Detached,1.f,FMath::SmoothStep(0.f,.12f,Head-Birth));
        const FVector Center=Centers[Index];
        const FVector Axis=Centers[FMath::Min(Index+1,Segments)]-Centers[FMath::Max(0,Index-1)];
        const FVector Side=RibbonSide(Axis,Eye-Center)*HalfWidth;
        const double DistanceFade=1.-FMath::SmoothStep(6800.,11500.,FVector::Distance(Center,Eye));
        const FVector2D State(Life,EndFade*DistanceFade);
        Mesh.Add(Center-Side,{-1,Seed},State,FLinearColor::White);
        Mesh.Add(Center+Side,{1,Seed},State,FLinearColor::White);
        if(Index<Segments)Mesh.QuadIndices(First+Index*2,2);
    }
}

void Ribbon(FStrikeMesh& Mesh,FVector A,FVector B,FVector Eye,float HalfWidth,FLinearColor Color,
    FVector2D StartState,FVector2D EndState,FVector2D TextureSpan={0,1}) {
    const int32 First=Mesh.Positions.Num();
    const FVector Side=RibbonSide(B-A,Eye-(A+B)*.5)*HalfWidth;
    Mesh.Add(A-Side,{TextureSpan.X,0},StartState,Color);
    Mesh.Add(A+Side,{TextureSpan.X,1},StartState,Color);
    Mesh.Add(B-Side,{TextureSpan.Y,0},EndState,Color);
    Mesh.Add(B+Side,{TextureSpan.Y,1},EndState,Color);
    Mesh.QuadIndices(First,2);
}

void SunShaftRibbon(FStrikeMesh& Mesh,FVector Sky,FVector Contact,FVector Eye,float Elapsed,FLinearColor Color) {
    // TechFront's orbital beam scales the original 256-unit tile from half-width 7 to 76.
    constexpr double TileLength=256. * 76. / 7.;
    constexpr double CyclesPerSecond=1.5;
    const double Scroll=-CyclesPerSecond*Elapsed;
    const double End=Scroll+FVector::Distance(Sky,Contact)/TileLength;
    Ribbon(Mesh,Sky,Contact,Eye,152.f,Color,{0,0},{1,0},{Scroll,End});
}

FLinearColor StrikeColor(E Ability) {
    if(Ability==E::BlackSun)return FLinearColor(1.f,.61f,.13f);
    if(Ability==E::Bombardment)return FLinearColor(1.f,.48f,.16f);
    return FLinearColor(1.f,.18f,.115f);
}

float ReticleMode(E Ability) {
    if(Ability==E::BlackSun)return 3.f;
    return Ability==E::Bombardment?2.f:1.f;
}

void UpdateInstances(UInstancedStaticMeshComponent& Mesh,const TArray<FTransform>& Transforms) {
    if(Mesh.GetInstanceCount()==Transforms.Num()) {
        if(!Transforms.IsEmpty())Mesh.BatchUpdateInstancesTransforms(0,Transforms,true,true,true);
    } else {
        Mesh.ClearInstances();
        if(!Transforms.IsEmpty())Mesh.AddInstances(Transforms,false,true,false);
    }
}

struct FStrikeLight {
    FVector Position;
    FLinearColor Color;
    float Lumens,Radius;
};

struct FSunShaft {
    FVector Source,Contact;
    FLinearColor Color;
    float Strength;
};
}

FVector ASiegeGameMode::SunRayContact(FVector2D Center,int32 Ray) const {
    return SunRayContact(WorldAt(Center.X,Center.Y,SunCoreHeight),SunRayTarget(Center,Ray));
}

FVector ASiegeGameMode::SunRayContact(FVector Origin,FVector2D XY) const {
    const FVector End=WorldAt(XY.X,XY.Y,10.f);
    double Last=0.;
    constexpr int32 Steps=32;
    for(int32 I=1;I<Steps;++I) {
        double Next=I/double(Steps);
        const FVector At=FMath::Lerp(Origin,End,Next);
        if(At.Z<=Height(At.X,At.Y)+10.f) {
            for(int32 Refine=0;Refine<7;++Refine) {
                const double Mid=(Last+Next)*.5;
                const FVector Sample=FMath::Lerp(Origin,End,Mid);
                if(Sample.Z<=Height(Sample.X,Sample.Y)+10.f)Next=Mid;
                else Last=Mid;
            }
            const FVector Hit=FMath::Lerp(Origin,End,Next);
            return WorldAt(Hit.X,Hit.Y,10.f);
        }
        Last=Next;
    }
    return End;
}

void ASiegeGameMode::PrimeStrikeMaterials() {
    FStrikeMesh Mesh;
    Sprite(Mesh,WorldAt(TerrainCenterX,0,220),Camera->GetRightVector(),Camera->GetUpVector(),12.f,
        0.f,0.f,FLinearColor::Transparent);
    for(int32 Section=0;Section<3;++Section)Mesh.Upload(*StrikeVisuals,Section);
    Mesh.Upload(*StrikeVisuals,BomberSmokeSection);
    Mesh.Upload(*StrikeVisuals,BomberFlameSection);
    FStrikeMesh Bounds;
    SunLightBounds(Bounds,WorldAt(TerrainCenterX,0,220),30.f,0.f,ESunLightShape::Core,{0,1},FLinearColor::Transparent);
    Bounds.Upload(*StrikeVisuals,3);
    if(ShieldDome->GetStaticMesh()) {
        ShieldDome->SetWorldLocation(WorldAt(TerrainCenterX,0,-80));
        ShieldDome->SetWorldScale3D(FVector(.1));
        ShieldDome->SetVisibility(true);
    }
}

void ASiegeGameMode::DrawStrikeReticle(E Ability,FVector2D Center) {
    if(!HasSequence(Ability)) {
        if(StrikeReticle->IsVisible())StrikeReticle->SetVisibility(false);
        return;
    }
    StrikeReticle->SetVisibility(true);
    const auto& Spec=SiegeAbilitySpec(Ability);
    const float Clock=GetWorld()->GetRealTimeSeconds();
    const FLinearColor Color=StrikeColor(Ability);
    FStrikeMesh Mesh;
    GroundPatch(Mesh,*this,Center,Spec.Radius,ReticleMode(Ability),Clock,Color,true);
    if(Ability!=E::BlackSun)for(int32 I=0;I<Spec.Impacts;++I) {
        const FVector2D At=Target(Ability,Center,I);
        GroundPatch(Mesh,*this,At,Spec.Radius*(Ability==E::Artillery?.052f:.035f),1.f,Clock,
            Color.CopyWithNewOpacity(.64f),false);
    }
    // Reticle topology can switch between a disk, three markers and seven markers.
    Mesh.Upload(*StrikeReticle,0);
}

void ASiegeGameMode::UpdateShieldDome() {
    const UStaticMesh* Mesh=ShieldDome->GetStaticMesh();
    if(!Mesh)return;
    const auto* Area=AbilityProgress.Areas.FindByPredicate([](const auto& Item){return Item.Ability==E::Shield;});
    const auto& Spec=SiegeAbilitySpec(E::Shield);
    if(!Area||GameTime>=Area->StartedAt+Spec.Duration) {
        ShieldDome->SetVisibility(false);
        return;
    }
    if(!ShieldDome->IsVisible()||FVector2D(ShieldDome->GetComponentLocation())!=Area->Center) {
        const double Scale=Spec.Radius/Mesh->GetBounds().BoxExtent.X;
        // Cupol_glass is raised by 680 * 2/3 from its baked Y offset in TechFront.
        constexpr double NativeCenterZ=-6.57374;
        ShieldDome->SetWorldLocation(WorldAt(Area->Center.X,Area->Center.Y,NativeCenterZ*Scale));
        ShieldDome->SetWorldScale3D(FVector(Scale));
        ShieldDome->SetVisibility(true);
    }

    const float Age=GameTime-Area->StartedAt;
    // scriptVirexShieldGeneratorTech1 rocks the glass at 0.3 degrees/sec,
    // pausing for 350 ms at each 4-degree extreme and 200 ms at center.
    constexpr float DegreesPerSecond=.3f,Limit=4.f,HalfCycle=2.f*Limit/DegreesPerSecond+.35f+.20f;
    const float Phase=FMath::Fmod(Age,HalfCycle);
    const float Degrees=FMath::Min3(Limit,Phase*DegreesPerSecond,FMath::Max(0.f,HalfCycle-.20f-Phase)*DegreesPerSecond);
    const int32 Direction=(FMath::FloorToInt(Age/HalfCycle)&1)?-1:1;
    const float Sway=FMath::DegreesToRadians(Degrees*Direction);
    ShieldDome->SetWorldRotation(FQuat(FVector::YAxisVector,Sway));

    auto* Material=Cast<UMaterialInstanceDynamic>(ShieldDome->GetMaterial(0));
    if(!Material)return;
    Material->SetScalarParameterValue(TEXT("DomeAge"),Age);
    Material->SetScalarParameterValue(TEXT("DomeSway"),Sway);
    const FVector Sun=WeatherSun?-WeatherSun->GetForwardVector():FVector::UpVector;
    Material->SetVectorParameterValue(TEXT("SunDirection"),FLinearColor(Sun.X,Sun.Y,Sun.Z));
}

void ASiegeGameMode::DrawStrikeEffects() {
    UpdateShieldDome();
    if(!Camera)return;
    const FVector Eye=Camera->GetComponentLocation(),Right=Camera->GetRightVector(),Up=Camera->GetUpVector();
    FStrikeMesh Energy,Cloud,Footprints,SunVolumes,SunSmoke,SunShaftTextures,BomberSmoke,BomberFlame;
    FVehicleMeshPoses Bombers;
    TArray<FTransform> Bombs;
    const float PreviousRenderTime=LastStrikeRenderTime.Get(GameTime);
    LastStrikeRenderTime=GameTime;
    TArray<FStrikeLight> Lights;
    TArray<FSunShaft,TInlineAllocator<SunBeamCount>> Shafts;
    const bool bHasLaserPreview=BlackSunLaserAge>=0.f;
    const int32 ActiveAreas=AbilityProgress.Areas.Num();
    for(int32 Index=0;Index<ActiveAreas+int32(bHasLaserPreview);++Index) {
        const bool bLaserPreview=Index==ActiveAreas;
        const auto& Area=bLaserPreview?BlackSunLaserArea:AbilityProgress.Areas[Index];
        if(!Area.FlightSequence)continue;
        const auto& Spec=SiegeAbilitySpec(Area.Ability);
        const float Age=bLaserPreview?BlackSunLaserAge:GameTime-Area.StartedAt;
        const FVector Ground=WorldAt(Area.Center.X,Area.Center.Y,15.f);
        const float LastHit=ImpactTime(Area,Spec.Impacts-1);
        const float MarkAlpha=.43f*(1.f-(Area.Ability==E::BlackSun?FMath::SmoothStep(.45f,1.8f,Age):
            FMath::SmoothStep(LastHit,LastHit+.62f,Age)));
        // Reserve a constant topology when two or more strikes overlap.
        GroundPatch(Footprints,*this,Area.Center,AreaRadius(Area),ReticleMode(Area.Ability),Age,
            StrikeColor(Area.Ability).CopyWithNewOpacity(MarkAlpha),true);
        if(Area.Ability==E::Artillery||Area.Ability==E::Bombardment) {
            const bool IsBomb=Area.Ability==E::Bombardment;
            if(IsBomb&&Age<BomberExitAge+BomberSmokeLifetime) {
                for(int32 Plane=0;Plane<3;++Plane) {
                    if(Age<BomberExitAge) {
                        const FTransform Flight=BomberTransform(Ground,Plane,Age);
                        Bombers.Current.Add(Flight);
                        const float PreviousAge=PreviousRenderTime-Area.StartedAt;
                        Bombers.Previous.Add(PreviousAge>=0.f&&PreviousAge<Age ?
                            BomberTransform(Ground,Plane,PreviousAge) : Flight);
                        const FVector Aft=-Flight.GetUnitAxis(EAxis::X);
                        const float Coverage=FMath::SmoothStep(0.f,.18f,Age);
                        for(int32 Engine=0;Engine<BomberEngineCount;++Engine) {
                            const FVector Outlet=Flight.TransformPosition(StrikeBomberHardpoints[Engine]);
                            BomberJet(BomberFlame,Outlet,Aft,Eye,{Age,Plane*.31+Engine*.53},Coverage);
                            Lights.Add({Outlet+Aft*17.f,FLinearColor(.58f,.77f,1.f),15.f*Coverage,90.f});
                        }
                    }
                    for(int32 Engine=0;Engine<BomberEngineCount;++Engine)
                        BomberWake(BomberSmoke,Ground,Eye,Plane,StrikeBomberHardpoints[Engine],Age);
                }
            }
            for(int32 I=0;I<Spec.Impacts;++I) {
                const float HitAge=ImpactTime(Area,I);
                const float LaunchAge=HitAge-BombFlight;
                const auto XY=Target(Area.Ability,Area.Center,I);
                const FVector Hit=WorldAt(XY.X,XY.Y,12.f);
                if(IsBomb&&Age>=LaunchAge&&Age<HitAge) {
                    constexpr float Step=.016f;
                    const int32 Plane=BombPlane(I);
                    const FVector Mount=StrikeBomberHardpoints[2];
                    const auto ReleasePoint=[&](float Time) {
                        return BomberTransform(Ground,Plane,Time).TransformPosition(Mount);
                    };
                    const FVector Source=ReleasePoint(LaunchAge);
                    const FVector Travel=(ReleasePoint(LaunchAge+Step)-ReleasePoint(LaunchAge-Step))*(BombFlight/(2.f*Step));
                    const double T=(Age-LaunchAge)/BombFlight;
                    const FVector Curve=Hit-Source-Travel;
                    const FVector At=Source+Travel*T+Curve*(T*T);
                    const FQuat Rotation=(Travel+Curve*(2.*T)).Rotation().Quaternion();
                    Bombs.Emplace(Rotation,At,FVector(2.65));
                }
                const float SinceHit=Age-HitAge;
                if(SinceHit>=0.f&&SinceHit<.44f) {
                    const float Flash=FMath::Exp(-SinceHit*9.f);
                    Lights.Add({Hit+FVector(0,0,115),FLinearColor(1.f,.55f,.26f),10500.f*Flash,960.f});
                }
            }
            continue;
        }

        const float Charge=FMath::Clamp(Age/SunCharge,0.f,1.f);
        const float Since=Age-SunImpact;
        const float DarkenStart=Area.bExpandedSun?SunDarkenStart:SunLegacyDarkenStart;
        const float DarkenEnd=Area.bExpandedSun?SunDarkenEnd:SunLegacyDarkenEnd;
        const float HoldUntil=DarkenEnd+SunHold;
        const float OrbFade=1.f-FMath::SmoothStep(HoldUntil,HoldUntil+SunFade,Since);
        const float Reveal=FMath::SmoothStep(0.f,.07f,Charge);
        const float Core=SunCoreRadius(Charge);
        const FVector Orb=WorldAt(Area.Center.X,Area.Center.Y,bLaserPreview?BlackSunLaserCoreHeight:SunCoreHeight);
        const FLinearColor SunLight(1.f,.69f,.27f),ContactLight(1.f,.81f,.43f);
        const FLinearColor EclipseLight(FColor(186,116,240));
        const float Blacken=FMath::SmoothStep(DarkenStart,DarkenEnd,Since);
        const float Eclipse=FMath::SmoothStep(.2f,.94f,Blacken);
        const float CoreGlow=FMath::Lerp(.45f,1.f,FMath::SmoothStep(0.f,.88f,Charge));
        if(!bLaserPreview&&Eclipse<1.f)
            SunLightBounds(SunVolumes,Orb,Core*1.85f,0.f,ESunLightShape::AttackCore,
                {Age,CoreGlow},SunLight.CopyWithNewOpacity(Reveal*OrbFade*(1.f-Eclipse)));
        const float EclipseAge=bLaserPreview?Age:FMath::Max(0.f,Since-DarkenStart);
        const float EclipseOpacity=bLaserPreview?
            Reveal*(1.f-FMath::SmoothStep(BlackSunLaserFinalImpact,BlackSunLaserDarkenStart,Since)):OrbFade*Eclipse;
        if(EclipseOpacity>0.f) {
            const FLinearColor Tint=EclipseLight.CopyWithNewOpacity(EclipseOpacity);
            if(bLaserPreview)SunEclipseSphere(Cloud,Orb,Eye,Core,EclipseAge,Tint);
            else Sprite(Cloud,Orb,Right,Up,Core*1.64f,1.f+EclipseAge,0.f,Tint);
            for(int32 Lobe=0;Lobe<2;++Lobe) {
                const double Angle=EclipseAge*1.36+Lobe*UE_PI;
                const double X=Orb.X+FMath::Cos(Angle)*Core*.94;
                const double Y=Orb.Y+FMath::Sin(Angle)*Core*.94;
                const float Pulse=.79f+.21f*FMath::Sin(EclipseAge*4.7f+Lobe*1.65f);
                Lights.Add({WorldAt(X,Y,78.f),EclipseLight,920.f*Pulse*EclipseOpacity,480.f});
            }
        }
        // The archive cycles blue to magenta over two seconds. Keep the two halo tints equally luminous.
        const float HuePhase=FMath::Frac(Age*.5f);
        const float Magenta=1.f-FMath::SmoothStep(0.f,1.f,FMath::Abs(2.f*HuePhase-1.f));
        const FLinearColor BeamGlowTint=FMath::Lerp(FLinearColor(.18f,.178f,.98f),FLinearColor(.70f,.058f,.63f),Magenta);
        const FLinearColor GroundGlowTint=FMath::Lerp(FLinearColor(.42f,.12f,.87f),FLinearColor(.70f,.058f,.63f),Magenta);
        if(Age<SunCharge+.95f)for(int32 I=0;I<SunBeamCount;++I) {
            float Strength;
            const auto XY=SunBeamContact(Area.Center,Charge,I,Strength);
            const FVector Contact=WorldAt(XY.X,XY.Y,12.f);
            const FVector Sky(XY.X,XY.Y,Ground.Z+SunBeamSkyHeight);
            if(Strength>.003f) {
                if(bLaserPreview) {
                    // Carry the soft cross-section through low intensity without depending on bloom.
                    const float Glow=Strength*FMath::Lerp(1.f,.22f,FMath::SmoothStep(.14f,.72f,Strength));
                    const FVector Base=WorldAt(XY.X,XY.Y,-BlackSunBeamGroundDepth);
                    SunLightBounds(SunVolumes,Base,140.f,Sky.Z-Base.Z,ESunLightShape::PreviewBeamGlow,{0.f,Glow},BeamGlowTint);
                    SunLightBounds(SunVolumes,Contact,56.f,0.f,ESunLightShape::ImpactGlow,{0.f,.72f*Glow},GroundGlowTint);
                    Lights.Add({Contact+FVector(0,0,20),GroundGlowTint,420.f*Strength,260.f});
                    continue;
                }
                SunLightBounds(SunVolumes,Contact,138.f,Sky.Z-Contact.Z,ESunLightShape::Shaft,{Age,I*2.1f},
                    SunLight.CopyWithNewOpacity(Strength));
                const FLinearColor ShaftColor=FMath::Lerp(FLinearColor(1.f,.96f,.84f),FLinearColor(1.f,.90f,.66f),
                    FMath::SmoothStep(.04f,.94f,Charge));
                SunShaftRibbon(SunShaftTextures,Sky,Contact,Eye,Age,
                    ShaftColor.CopyWithNewOpacity(Strength));
                SunLightBounds(SunVolumes,Contact+FVector(0,0,13),61.f,0.f,ESunLightShape::ImpactGlow,{0.f,1.25f},
                    ContactLight.CopyWithNewOpacity(.64f*Strength));
                Shafts.Add({Sky,Contact,SunLight,Strength});
            }
        }
        if(bLaserPreview) {
            const float SmokeOpacity=.48f*(1.f-FMath::SmoothStep(SunCharge-.9f,SunImpact,Age));
            if(SmokeOpacity>0.f)SunBeamSmoke(SunSmoke,*this,Area.Center,Right,Up,Age,.5f,SmokeOpacity);
            if(EclipseOpacity>0.f) {
                SunLightBounds(SunVolumes,Orb,Core*1.64f,0.f,ESunLightShape::EclipseCorona,
                    {EclipseAge,EclipseOpacity},EclipseLight);
                Lights.Add({Orb,EclipseLight,(410.f+610.f*Charge)*EclipseOpacity,850.f});
            }
            continue;
        }

        SunBeamSmoke(SunSmoke,*this,Area.Center,Right,Up,Age);
        if(Since>=0.f&&Since<4.7f) {
            const FLinearColor Amber(1.f,.33f,.065f);
            GroundPatch(Energy,*this,Area.Center,SunOriginalRadius*FMath::Lerp(.26f,1.15f,FMath::SmoothStep(0.f,1.22f,Since)),
                -3.f,Since,Amber.CopyWithNewOpacity(.58f*FMath::Exp(-Since*1.8f)),false);
            for(int32 I=0;I<SunAirRayCount;++I) {
                const float Fraction=I/float(SunAirRayCount-1);
                const float Flight=Since-Fraction*SunAirSalvoDuration;
                if(Flight<=0.f||Flight>=4.5f)continue;
                const FVector Direction=SunAirDirection(I);
                const float Spread=1.f-FMath::Exp(-Flight*2.6f);
                const float Length=SunOriginalRadius*(2.7f+1.5f*FMath::Abs(FMath::Cos(I*4.8f)))*Spread;
                const float Width=FMath::Lerp(7.f,21.f,FMath::Abs(FMath::Sin(I*4.3f)))*FMath::Lerp(.65f,1.f,Spread);
                const float Brightness=FMath::SmoothStep(0.f,.32f,Flight)*(1.f-FMath::SmoothStep(2.2f,4.5f,Flight));
                const FVector Departure=Orb+Direction*Core*.80f;
                Ribbon(Energy,Departure,Departure+Direction*Length,Eye,Width,
                    SunLight.CopyWithNewOpacity(.62f*Brightness*(1.f-Eclipse)),{5.f,Flight},{5.f,Flight});
            }
        }
        const int32 GroundRays=SunRayCount(Area);
        if(Age>=SunRayLaunch(0)&&Age<SunRayHit(GroundRays-1)+SunRayTail) {
            for(int32 I=0;I<GroundRays;++I) {
                const float Launch=SunRayLaunch(I),Hit=SunRayHit(I);
                if(Age<=Launch||Age>=Hit+SunRayTail)continue;
                const float Travel=FMath::SmoothStep(Launch,Hit,Age);
                const float Glow=FMath::SmoothStep(Launch,Launch+7.f/30.f,Age)*
                    (1.f-FMath::SmoothStep(Hit+SunRayFadeStart,Hit+SunRayTail,Age));
                const FVector End=SunRayContact(Area.Center,I);
                const FVector Offset=End-Orb;
                const double RayLength=Offset.Length();
                if(RayLength<=UE_SMALL_NUMBER)continue;
                const FVector Departure=Orb+Offset*FMath::Min(Core/RayLength,.85);
                const float Width=FMath::Lerp(7.f,21.f,FMath::Abs(FMath::Cos(I*5.1f)));
                Ribbon(Energy,Departure,FMath::Lerp(Departure,End,Travel),Eye,Width,
                    SunLight.CopyWithNewOpacity(.88f*Glow),{6.f,Travel},{6.f,Travel});
                const float ContactGlow=FMath::SmoothStep(.90f,1.f,Travel)*Glow;
                if(ContactGlow>.003f) {
                    SunLightBounds(SunVolumes,End+FVector(0,0,21),68.f,0.f,ESunLightShape::ImpactGlow,{0.f,1.15f},
                        ContactLight.CopyWithNewOpacity(.55f*ContactGlow));
                }
            }
        }
        if(Eclipse>0.f)
            Lights.Add({Orb,EclipseLight,1170.f*OrbFade*Eclipse,1140.f});
    }

    DrawBlackSunOverheadBeams();
    DrawBlackSunLaserCores();
    Energy.Upload(*StrikeVisuals,0);Cloud.Upload(*StrikeVisuals,1);Footprints.Upload(*StrikeVisuals,2);
    SunVolumes.Upload(*StrikeVisuals,3);SunSmoke.Upload(*StrikeVisuals,4);
    SunShaftTextures.Upload(*StrikeVisuals,SunShaftTextureSection);
    BomberSmoke.Upload(*StrikeVisuals,BomberSmokeSection);
    BomberFlame.Upload(*StrikeVisuals,BomberFlameSection);
    bStrikeBombersMoved=Bombers.Upload(*StrikeBombers,IsVehicleMotionActive());
    UpdateVehicleDetail();
    UpdateInstances(*StrikeBombs,Bombs);
    while(StrikeLights.Num()<Lights.Num()) {
        auto* Light=NewObject<UPointLightComponent>(this);
        Light->SetMobility(EComponentMobility::Movable);
        Light->SetCastShadows(false);
        Light->SetIntensityUnits(ELightUnits::Lumens);
        Light->bAffectTranslucentLighting=false;
        Light->SetVolumetricScatteringIntensity(.35f);
        Light->RegisterComponent();
        StrikeLights.Add(Light);
    }
    for(int32 I=0;I<StrikeLights.Num();++I) {
        auto* Light=StrikeLights[I].Get();
        Light->SetVisibility(Lights.IsValidIndex(I));
        if(!Lights.IsValidIndex(I))continue;
        const auto& Setup=Lights[I];
        Light->SetWorldLocation(Setup.Position);
        Light->SetLightColor(Setup.Color);
        Light->SetIntensity(Setup.Lumens);
        Light->SetAttenuationRadius(Setup.Radius);
    }

    // The daylight fog is almost transparent. Confine the scattering medium to each shaft.
    // Its sky light can then cast a terrain shadow and illuminate nearby smoke at the contact.
    constexpr float Heights[]={110.f,345.f,595.f,865.f,1155.f,1460.f};
    constexpr float Radii[]={232.f,216.f,202.f,185.f,169.f,152.f};
    constexpr int32 VolumesPerShaft=UE_ARRAY_COUNT(Heights);
    while(SunShaftLights.Num()<Shafts.Num()) {
        auto* Light=NewObject<USpotLightComponent>(this);
        Light->SetMobility(EComponentMobility::Movable);
        Light->SetCastShadows(true);
        Light->SetCastVolumetricShadow(true);
        Light->SetIntensityUnits(ELightUnits::Candelas);
        Light->SetInnerConeAngle(1.8f);
        Light->SetOuterConeAngle(5.4f);
        Light->SetSourceRadius(14.f);
        Light->SetVolumetricScatteringIntensity(2.5f);
        Light->bAffectTranslucentLighting=false;
        Light->RegisterComponent();
        SunShaftLights.Add(Light);
        for(int32 I=0;I<VolumesPerShaft;++I) {
            auto* Fog=NewObject<ULocalFogVolumeComponent>(this);
            Fog->SetMobility(EComponentMobility::Movable);
            Fog->SetWorldScale3D(FVector(Radii[I]/ULocalFogVolumeComponent::GetBaseVolumeSize()));
            Fog->SetHeightFogExtinction(.8f);
            Fog->SetHeightFogFalloff(1.f);
            Fog->SetFogPhaseG(.12f);
            Fog->SetFogAlbedo(FLinearColor(.76f,.71f,.62f));
            Fog->RegisterComponent();
            SunShaftFog.Add(Fog);
        }
    }
    for(int32 I=0;I<SunShaftLights.Num();++I) {
        auto* Light=SunShaftLights[I].Get();
        const bool Active=Shafts.IsValidIndex(I);
        Light->SetVisibility(Active);
        for(int32 Layer=0;Layer<VolumesPerShaft;++Layer)
            SunShaftFog[I*VolumesPerShaft+Layer]->SetVisibility(Active);
        if(!Active)continue;
        const auto& Beam=Shafts[I];
        const FVector Down=Beam.Contact-Beam.Source;
        const FVector UpShaft=-Down.GetSafeNormal();
        Light->SetWorldLocationAndRotation(Beam.Source,Down.Rotation());
        Light->SetAttenuationRadius(Down.Size()+525.f);
        Light->SetLightColor(Beam.Color);
        Light->SetIntensity(2150.f*Beam.Strength);
        for(int32 Layer=0;Layer<VolumesPerShaft;++Layer) {
            auto* Fog=SunShaftFog[I*VolumesPerShaft+Layer].Get();
            Fog->SetWorldLocation(Beam.Contact+UpShaft*Heights[Layer]);
            Fog->SetRadialFogExtinction(.22f*Beam.Strength);
        }
    }
}
