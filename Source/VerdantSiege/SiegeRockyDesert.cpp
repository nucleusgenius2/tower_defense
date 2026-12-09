#include "SiegeWorld.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace {
constexpr float RouteSpacing=1620.f;
constexpr float RidgeRise=119.f;
constexpr float OutcropSetback=265.f;
constexpr int32 SandReliefSize=256;
struct FPadSite {float X,Offset;bool Outer;};
constexpr FPadSite PadLayout[2][9]={
    {{780,255,false},{1090,621,true},{1700,245,false},{2460,596,true},{2700,260,false},
     {3710,252,false},{3840,613,true},{4840,246,false},{5240,618,true}},
    {{1080,248,false},{1240,607,true},{2160,257,false},{2610,623,true},{3190,244,false},
     {4150,600,true},{4230,258,false},{5310,251,false},{5500,612,true}}
};
struct FStoneShelf {
    float X,Cross,Yaw,Length,Width,Rise;
    int32 Side;
};
constexpr FStoneShelf StoneShelves[]={
    {  310,1750,-19,940,470,222,-1},
    { 1660,2390,-24,870,560,289,-1},
    { 3070,1700, 12,945,500,232,-1},
    { 4740,2320, 23,960,530,303,-1},
    { 6330,1660,-15,965,535,222,-1},
    {  485,1640, 18,920,525,188, 1},
    { 2180,2320,-24,975,545,257, 1},
    { 3750,1670, 15,980,460,203, 1},
    { 5320,2450, 21,970,610,273, 1},
    { 6650,1750,-16,870,475,192, 1},
    { 8120,2210,-17,1160,630,278,-1},
    { 8930,2390, 15,1220,680,320, 1},
    {10230,2730,-13,1440,840,369,-1},
    {11640,3070, 18,1470,830,390, 1}
};
constexpr int32 FirstGrassMesh=8;
constexpr const TCHAR* DesertMeshes[]={
    TEXT("SM_RockSide_A1"),TEXT("SM_Rock_Side-A2"),
    TEXT("SM_Small_Rock_1"),TEXT("SM_Small_Rock_2"),TEXT("SM_Small_Rock_3"),
    TEXT("SM_Small_Rock_B1"),TEXT("SM_Small_Rock_B2"),TEXT("SM_Small_Rock_B3"),
    TEXT("SM_DeadGrass_A"),TEXT("SM_DeadGrass_A1"),TEXT("SM_DeadGrass_A2")
};

float ValleyAxis(float X) {
    return 245.f*FMath::Sin(X/1170.f)+89.f*FMath::Sin(X/620.f+1.1f);
}

float SandOnStone(float X,float Band) {
    float Surface=0.f;
    for(const auto& Shelf:StoneShelves) {
        const float Across=Band*Shelf.Side-Shelf.Cross-OutcropSetback;
        const float Along=X-Shelf.X;
        if(FMath::Abs(Along)>Shelf.Length*1.6f||Across<-Shelf.Width*1.5f||Across>Shelf.Width*1.7f)continue;
        const float Twist=FMath::Tan(FMath::DegreesToRadians(Shelf.Yaw))*Shelf.Side;
        const float Spread=Across-Twist*Along;
        const float Nose=.16f*FMath::Sin(Along/116.f)+.10f*FMath::Sin(Along/67.f+.7f);
        const float Foot=FMath::Square(Along/Shelf.Length)+FMath::Square((Spread+138.f)/(Shelf.Width*(1.f+Nose)));
        const float Ramp=FMath::SmoothStep(-Shelf.Width*.92f,Shelf.Width*.75f,Spread+104.f*Nose);
        const float Sandbank=Shelf.Rise*.74f*Ramp*(1.f-FMath::SmoothStep(.18f,1.30f,Foot));
        Surface=FMath::Max(Surface,Sandbank);
    }
    return Surface;
}

float SandRelief(FVector2D At) {
    constexpr int32 Size=SandReliefSize;
    static const TArray<uint8> Samples=[] {
        TArray<uint8> Data;
        const FString File=FPaths::ProjectContentDir()/TEXT("RockyDesert/SandRelief.r8");
        if(!FFileHelper::LoadFileToArray(Data,*File)||Data.Num()!=Size*Size)
            UE_LOG(LogTemp,Fatal,TEXT("Invalid Rocky Desert sand relief: %s"),*File);
        return Data;
    }();
    const FVector2D Cell=At*Size;
    const int32 X=FMath::FloorToInt(Cell.X),Y=FMath::FloorToInt(Cell.Y);
    const float U=Cell.X-X,V=Cell.Y-Y;
    const auto Sample=[&](int32 A,int32 B){return Samples[(B&(Size-1))*Size+(A&(Size-1))]/255.f;};
    return FMath::Lerp(FMath::Lerp(Sample(X,Y),Sample(X+1,Y),U),FMath::Lerp(Sample(X,Y+1),Sample(X+1,Y+1),U),V);
}

float DesertUplands(float X,float Band,float Warp) {
    struct FDrift {float X,Y,Length,Width,Rise;};
    constexpr FDrift Drifts[]={
        {-420,-2230,1550,1400,240}, {1170,-2800,1860,1690,401},
        {2900,-1960,1340,970,191}, {4760,-2850,1720,1810,336},
        {6220,-2590,1060,1400,220}, {7270,-3850,1870,1510,419},
        {-100,2090,1510,1210,184}, {1790,2740,1710,1600,247},
        {3390,2390,1250,1120,153}, {4500,3540,1990,1740,286},
        {6300,2690,1350,1120,192}, {2200,4900,2150,1540,322},
        {7920,-2700,1970,1710,461}, {9200,2760,2310,1920,552},
        {10600,-3450,2310,2170,539}, {12400,3690,2490,2260,602}
    };
    float Height=0.f;
    for(const auto& Drift:Drifts) {
        const float Across=Band-Drift.Y;
        const float Along=X-Drift.X-Across*.44f;
        const float Radius=FMath::Square(Along/Drift.Length)+FMath::Square(Across/Drift.Width);
        Height=FMath::Max(Height,Drift.Rise*(1.f-FMath::SmoothStep(.13f,1.10f,Radius+Warp*.16f)));
    }
    return Height;
}
}

float ASiegeGameMode::DesertRoadCenter(float X,int32 Route) {
    const float HalfSpacing=RouteSpacing*.5f+12.f*FMath::Sin(X/1130.f+.4f);
    return ValleyAxis(X)+(Route==0?HalfSpacing:-HalfSpacing);
}

float ASiegeGameMode::DesertRoadElevation(float X,int32) {
    return 38.f*FMath::Sin(X/1400.f)+14.f*FMath::Sin(X/610.f+.9f);
}

int32 ASiegeGameMode::GroundRouteAt(float X,float Y) const {
    return IsRockyDesert()&&Y<ValleyAxis(X)?1:0;
}

bool ASiegeGameMode::TowerCanReachRoute(const FSiegePad& Pad,const FSiegeOrc& Enemy) const {
    return !IsRockyDesert()||Enemy.Kind==2||
        GroundRouteAt(Pad.Position.X,Pad.Position.Y)==GroundRouteAt(Enemy.Position.X,Enemy.Position.Y);
}

FVector2f ASiegeGameMode::DesertPadSite(int32 Index) {
    constexpr int32 PadsPerRoute=MissionPadCount/2;
    const int32 Route=Index/PadsPerRoute;
    const int32 Pad=Index%PadsPerRoute;
    const FPadSite& Site=PadLayout[Route][Pad];
    const float Base=Site.Outer?DesertRoadCenter(Site.X,Route):ValleyAxis(Site.X);
    return {Site.X,Base+(Route==0?1.f:-1.f)*Site.Offset};
}

float ASiegeGameMode::DesertGroundHeight(float X,float Y) const {
    const int32 Route=GroundRouteAt(X,Y);
    const float Center=DesertRoadCenter(X,Route);
    const float Across=FMath::Abs(Y-Center);
    const float Band=Y-ValleyAxis(X);
    const FVector2D At(X,Band);
    const float Grade=DesertRoadElevation(X,Route);
    const float Broad=FMath::PerlinNoise2D(At/920.+FVector2D(14.5,31.7));
    const float Sandbank=FMath::PerlinNoise2D(At/FVector2D(412.,655.)+FVector2D(42.8,29.3));
    const float Shoulder=FMath::SmoothStep(215.f,798.f,Across+49.f*Sandbank);
    const float Outer=FMath::SmoothStep(835.f,1670.f,FMath::Abs(Band));
    const float CrestWidth=309.f+23.f*FMath::Sin(X/450.f)+18.f*Broad;
    const float RidgeEdge=1.f-FMath::SmoothStep(CrestWidth,526.f,FMath::Abs(Band+29.f*Sandbank));
    const float Ridge=RidgeEdge*(RidgeRise+15.f*Broad+6.f*FMath::Sin(X/347.f));
    const float OpenSand=Outer*(54.f+DesertUplands(X,Band-FMath::Sign(Band)*190.f,Sandbank)+38.f*Broad);

    // Break the pattern into patches by crossing two scales and changing
    // their weights with the shape of the dunes. Keep the vehicle beds smooth.
    const FVector2D Rotated(.81*X-.58*Y,.58*X+.81*Y);
    const float Primary=SandRelief((Rotated+FVector2D(54.f*Sandbank,77.f*Broad))/560.);
    const float Secondary=SandRelief(FVector2D(X+.45*Y,Y-.43*X)/1080.+FVector2D(.38,.17));
    const float Relief=FMath::Lerp(Primary,Secondary,FMath::SmoothStep(-.50f,.45f,Broad))-.40f;
    const float ReliefGain=FMath::Lerp(6.f,41.f,Shoulder)*(1.f-.66f*RidgeEdge);
    const float Base=Grade+Ridge+OpenSand+Relief*ReliefGain+SandOnStone(X,Band);
    if(FMath::Abs(Band)>1840.f||X<245.f||X>6000.f)return Base;

    float Surface=Base;
    for(int32 I=0;I<MissionPadCount;++I) {
        const FVector2f Site=DesertPadSite(I);
        const float Along=X-Site.X,AcrossPad=Y-Site.Y;
        if(FMath::Abs(Along)>475.f||FMath::Abs(AcrossPad)>260.f)continue;
        const float Dist=FVector2f(Along,AcrossPad).Size();
        const float ShelfHeight=DesertRoadElevation(Site.X,Route)+RidgeRise;
        const bool OuterSite=FMath::Abs(Site.Y-ValleyAxis(Site.X))>600.f;
        if(OuterSite) {
            const float Radius=FMath::Square(Along/470.f)+FMath::Square(AcrossPad/257.f);
            const float Bank=(1.f-FMath::SmoothStep(.17f,1.f,Radius))*FMath::SmoothStep(320.f,487.f,Across);
            Surface=FMath::Max(Surface,FMath::Lerp(Base,ShelfHeight-4.f,Bank));
        }
        if(Dist<178.f)Surface=FMath::Lerp(Surface,ShelfHeight,1.f-FMath::SmoothStep(131.f,178.f,Dist));
    }
    return Surface;
}

void ASiegeGameMode::CreateDesertScenery() {
    TArray<UHierarchicalInstancedStaticMeshComponent*> Batches;
    TArray<FBox> Bounds;
    TMap<UMaterialInterface*,UMaterialInstanceDynamic*> Finishes;
    for(int32 Index=0;Index<UE_ARRAY_COUNT(DesertMeshes);++Index) {
        const TCHAR* Name=DesertMeshes[Index];
        const FString Path=FString::Printf(TEXT("/Game/RockyDesert/Meshes/%s.%s"),Name,Name);
        auto* Mesh=LoadObject<UStaticMesh>(nullptr,*Path);
        checkf(Mesh,TEXT("Missing Rocky Desert mesh %s"),*Path);
        auto* Batch=NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
        Batch->SetStaticMesh(Mesh);
        Batch->SetMobility(EComponentMobility::Static);
        Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Batch->SetCanEverAffectNavigation(false);
        Batch->ComponentTags.Add(TEXT("RockyDesertRock"));
        Batch->bAutoRebuildTreeOnInstanceChanges=false;
        if(Index<FirstGrassMesh) {
            auto* Original=Mesh->GetMaterial(0);
            auto*& Finish=Finishes.FindOrAdd(Original);
            if(!Finish) {
                Finish=UMaterialInstanceDynamic::Create(Original,this);
                Finish->SetVectorParameterValue(TEXT("Color"),FLinearColor(.72f,.49f,.31f));
                Finish->SetVectorParameterValue(TEXT("Color2"),FLinearColor(.78f,.52f,.35f));
                FLinearColor Dust;
                if(Original->GetVectorParameterValue(FMaterialParameterInfo(TEXT("SandColor")),Dust))
                    Finish->SetVectorParameterValue(TEXT("SandColor"),Dust*FLinearColor(1.04f,.88f,.67f));
            }
            Batch->SetMaterial(0,Finish);
        }
        Batch->RegisterComponent();
        Batches.Add(Batch);
        Bounds.Add(Mesh->GetBoundingBox());
    }

    auto Place=[&](int32 Variant,float X,float Y,FRotator Rotation,FVector Scale,float Exposed) {
        const FBox Box=Bounds[Variant].TransformBy(FTransform(Rotation,FVector::ZeroVector,Scale));
        const FBox2D Footprint(FVector2D(X+Box.Min.X,Y+Box.Min.Y),FVector2D(X+Box.Max.X,Y+Box.Max.Y));
        for(float TestX=Footprint.Min.X;TestX<=Footprint.Max.X+1.;TestX+=FMath::Max(1.,Footprint.GetSize().X/12.)) {
            for(int32 Route:{0,1}) {
                const double Mid=DesertRoadCenter(TestX,Route);
                if(Footprint.Min.Y<Mid+DesertRoadHalfWidth+30.&&Footprint.Max.Y>Mid-DesertRoadHalfWidth-30.)return;
            }
        }
        for(const auto& Pad:Pads) {
            if(Footprint.ComputeSquaredDistanceToPoint(FVector2D(Pad.Position))<FMath::Square(133.))return;
        }
        const auto Bedrock=[&](float A,float B) {
            const float Sand=Variant<2?SandOnStone(A,B-ValleyAxis(A))*.95f:0.f;
            return Height(A,B)-Sand;
        };
        const float CenterGround=Bedrock(X,Y);
        const float FootDepth=FMath::Min3(CenterGround,Bedrock(X,Y+Box.Max.Y*.48),Bedrock(X,Y+Box.Min.Y*.48));
        const float Bed=FMath::Lerp(CenterGround,FootDepth,.51f);
        const float Bottom=Bed-(Box.Max.Z-Box.Min.Z)*(1.f-Exposed);
        Batches[Variant]->AddInstance(FTransform(Rotation,FVector(X,Y,Bottom-Box.Min.Z),Scale),true);
    };

    // Each shelf presents several bands at a common strike. They step back
    // up the bank and share the sand apron that enters their lower surfaces.
    struct FLayer {float Along,Across;int32 Mesh;FVector Scale;float Exposed;};
    static const FLayer StoneLayers[]={
        {-.50f,-.41f,1,{.54,.48,.22},.36f},
        { .05f,-.29f,1,{.63,.52,.24},.40f},
        { .52f,-.03f,0,{.60,.49,.28},.40f},
        {-.33f, .29f,1,{.72,.55,.34},.52f},
        { .27f, .43f,1,{.70,.57,.36},.45f},
        {-.03f, .93f,1,{.77,.61,.39},.54f}
    };
    FRandomStream StoneRandom(721093);
    for(const auto& Shelf:StoneShelves) {
        const float Twist=FMath::Tan(FMath::DegreesToRadians(Shelf.Yaw));
        for(const auto& Layer:StoneLayers) {
            const float Along=Layer.Along*Shelf.Length+StoneRandom.FRandRange(-72.f,76.f);
            const float X=Shelf.X+Along;
            const float Y=ValleyAxis(X)+(Shelf.Cross+OutcropSetback+Layer.Across*Shelf.Width)*Shelf.Side+Twist*Along;
            const FRotator Rotation(StoneRandom.FRandRange(-3.f,5.f),Shelf.Yaw+StoneRandom.FRandRange(-11.f,11.f),
                Shelf.Side*StoneRandom.FRandRange(3.f,11.f));
            const double Width=StoneRandom.FRandRange(.88f,1.08f);
            Place(Layer.Mesh,X,Y,Rotation,Layer.Scale*FVector(Width,Width,Shelf.Rise/240.f),Layer.Exposed);
        }
    }

    FRandomStream Random(427031);
    for(int32 I=0;I<535;++I) {
        const bool Scree=I<91,Grass=I>=455;
        const auto& Shelf=StoneShelves[Random.RandRange(0,UE_ARRAY_COUNT(StoneShelves)-1)];
        const float X=Shelf.X+Random.FRandRange(-.95f,.95f)*Shelf.Length;
        const float Y=ValleyAxis(X)+Shelf.Side*(Shelf.Cross+OutcropSetback+Random.FRandRange(-1.06f,.34f)*Shelf.Width);
        const int32 Variant=Grass?Random.RandRange(FirstGrassMesh,UE_ARRAY_COUNT(DesertMeshes)-1):
            Scree?Random.RandRange(2,4):Random.RandRange(5,7);
        const float Size=Scree?Random.FRandRange(.19f,.60f):Random.FRandRange(.61f,1.53f);
        const FRotator Rotation(Random.FRandRange(-14.f,14.f),Random.FRandRange(0.f,360.f),Random.FRandRange(-14.f,14.f));
        Place(Variant,X,Y,Rotation,FVector(Size,Size*.86f,Size*(Grass?1.f:.59f)),
            Grass?.94f:Random.FRandRange(.34f,.53f));
    }
    // Set dimensions in world units so each outcrop reads from the gameplay camera.
    struct FRidgeStone {
        float X, Offset, Length, Height, Yaw;
        int32 Mesh;
    };
    constexpr FRidgeStone RidgeStones[] = {
        { 515, -28, 112, 42, -27, 2},
        { 626,  14,  59, 23,   5, 6},
        {1390,  32, 132, 51,  14, 3},
        {1505, -24,  72, 30, -16, 5},
        {2085, -40, 113, 41, -33, 4},
        {2905,  46, 120, 45,  19, 2},
        {3035,  -8,  65, 27, -10, 7},
        {3980, -55, 137, 52, -21, 3},
        {4095,  17,  61, 25,   9, 6},
        {4680,  57, 118, 47,  35, 4},
        {5540, -22, 126, 48, -12, 2},
        {5660, -71,  70, 28, -35, 5}
    };
    for (const FRidgeStone& Stone : RidgeStones) {
        const FVector Size = Bounds[Stone.Mesh].GetSize();
        const double HorizontalScale = Stone.Length / FMath::Max(Size.X, Size.Y);
        const FVector Scale(HorizontalScale, HorizontalScale, Stone.Height / Size.Z);
        Place(Stone.Mesh, Stone.X, ValleyAxis(Stone.X) + Stone.Offset,
            FRotator(3., Stone.Yaw, -4.), Scale, .49f);
    }
    for(auto* Batch:Batches)Batch->BuildTreeIfOutdated(false,true);
}
