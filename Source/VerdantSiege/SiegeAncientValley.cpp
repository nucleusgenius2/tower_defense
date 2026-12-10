#include "SiegeWorld.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"

namespace {
float AncientAxis(float X) {
    return 156.f*FMath::Sin(X/1060.f)+82.f*FMath::Sin(X/405.f+.72f);
}

float AncientOffset(float X) {
    const float T=FMath::Clamp(X/6240.f,0.f,1.f);
    const float Bulge=FMath::Square(FMath::Sin(PI*T));
    return 520.f+20.f*Bulge+10.f*FMath::Sin(X/735.f+.4f);
}

float AncientRoadGrade(float X) {
    return -255.f+25.f*FMath::Sin(X/870.f)+9.f*FMath::Sin(X/330.f+.8f);
}

constexpr float TerraceRise=235.f;

enum class EPassRock : uint8 { Wall, Wash, Apron, Stone };

constexpr const TCHAR* AncientMeshPaths[]={
    TEXT("/Game/ValleyAncient/Meshes/SM_DaylightWall16.SM_DaylightWall16"),
    TEXT("/Game/ValleyAncient/Meshes/SM_Erosion_Ground_02.SM_Erosion_Ground_02"),
    TEXT("/Game/ValleyAncient/Meshes/SM_Erosion_Ground_02_Slope_02.SM_Erosion_Ground_02_Slope_02"),
    TEXT("/Game/ValleyAncient/Meshes/SM_RockSandstone_045.SM_RockSandstone_045")
};

struct FPassRockPlacement {
    EPassRock Rock;
    float Along;
    float Across;
    FRotator Rotation;
    FVector Scale;
    float BuriedFraction;
};

// This reusable cliff assembly contains the faces, ledges and rubble in the
// source asset's relative positions. Each placement uses a uniform scale.
const FPassRockPlacement AncientWalls[]={
    {EPassRock::Wall,-500,-2310,{0,12,0},FVector(.40),.31f},
    {EPassRock::Wall,720,-2200,{0,-13,0},FVector(.42),.30f},
    {EPassRock::Wall,2050,-2290,{0,15,0},FVector(.44),.33f},
    {EPassRock::Wall,3490,-2175,{0,-7,0},FVector(.41),.30f},
    {EPassRock::Wall,4780,-2270,{0,19,0},FVector(.43),.34f},
    {EPassRock::Wall,6140,-2230,{0,-14,0},FVector(.42),.31f},
    {EPassRock::Wall,-390,2210,{0,187,0},FVector(.40),.32f},
    {EPassRock::Wall,950,2320,{0,168,0},FVector(.44),.34f},
    {EPassRock::Wall,2420,2250,{0,193,0},FVector(.42),.33f},
    {EPassRock::Wall,3730,2340,{0,174,0},FVector(.43),.32f},
    {EPassRock::Wall,5220,2200,{0,185,0},FVector(.42),.33f},
    {EPassRock::Wall,6530,2250,{0,168,0},FVector(.40),.31f},

    {EPassRock::Wash,-75,-2020,{1,12,-5},{1.08,.88,2.2},.33f},
    {EPassRock::Wash,810,-2040,{-3,126,4},{.68,.64,2.1},.33f},
    {EPassRock::Wash,2050,-2050,{2,-25,-7},{1.0,.74,2.7},.38f},
    {EPassRock::Wash,3140,-1950,{1,21,9},{.92,.59,2.5},.38f},
    {EPassRock::Wash,4270,-1890,{-2,-5,-5},{.76,.57,2.1},.36f},
    {EPassRock::Wash,5050,-2060,{-3,176,6},{.95,.76,2.4},.33f},
    {EPassRock::Wash,6600,-1980,{0,-15,6},{1.01,.71,2.7},.33f},
    {EPassRock::Wash,390,2000,{2,21,5},{.71,.66,2.6},.36f},
    {EPassRock::Wash,1250,1960,{-2,-12,6},{.84,.62,2.2},.36f},
    {EPassRock::Wash,2500,2040,{4,-13,4},{.89,.76,2.1},.37f},
    {EPassRock::Wash,3300,1900,{-4,13,6},{.91,.54,2.4},.35f},
    {EPassRock::Wash,4725,2090,{1,16,7},{.98,.70,2.1},.35f},
    {EPassRock::Wash,5790,2050,{0,-23,10},{.88,.68,2.5},.37f},

    {EPassRock::Apron,380,-1620,{1,-21,-4},{1.65,.90,1.3},.30f},
    {EPassRock::Apron,1010,-1660,{-1,35,-7},{1.65,1.30,1.7},.32f},
    {EPassRock::Apron,1620,-1650,{4,-13,6},{1.42,1.1,1.9},.36f},
    {EPassRock::Apron,2240,-1695,{2,106,1},{1.61,1.28,1.5},.30f},
    {EPassRock::Apron,2960,-1680,{0,-27,4},{1.55,1.19,1.6},.33f},
    {EPassRock::Apron,3620,-1650,{0,41,3},{1.68,1.11,1.6},.30f},
    {EPassRock::Apron,4750,-1630,{2,-17,-3},{1.44,1.04,1.5},.31f},
    {EPassRock::Apron,5430,-1690,{0,62,4},{1.63,1.22,1.8},.33f},
    {EPassRock::Apron,6100,-1650,{2,-13,4},{1.50,1.03,1.5},.33f},
    {EPassRock::Apron,340,1620,{0,23,4},{1.36,1.14,1.7},.32f},
    {EPassRock::Apron,920,1680,{1,-12,4},{1.60,1.12,1.5},.32f},
    {EPassRock::Apron,1540,1670,{0,45,2},{1.46,1.06,1.6},.32f},
    {EPassRock::Apron,2270,1695,{-2,86,-4},{1.58,1.17,1.5},.30f},
    {EPassRock::Apron,3070,1650,{0,-20,-2},{1.41,1.02,1.8},.32f},
    {EPassRock::Apron,3710,1700,{0,-13,0},{1.53,1.22,1.9},.34f},
    {EPassRock::Apron,4510,1695,{1,-23,-1},{1.54,1.23,1.5},.34f},
    {EPassRock::Apron,5040,1638,{3,30,-1},{1.45,1.08,1.3},.32f},
    {EPassRock::Apron,6040,1650,{0,14,-3},{1.50,1.12,1.7},.35f}
};

struct FScreePatch {
    float Along;
    float Across;
    float Bearing;
};

constexpr FScreePatch AncientScree[]={
    {195,-1520,29},{490,-1630,79},{1010,-1540,7},{1420,-1680,166},{1770,-1520,213},
    {2150,-1575,176},{2530,-1650,33},{2870,-1520,16},{3210,-1580,78},{3650,-1640,180},
    {4080,-1535,33},{4420,-1660,26},{4750,-1510,88},{5210,-1580,13},{5610,-1660,48},{6030,-1590,113},
    {270,1540,18},{510,1620,8},{900,1550,82},{1350,1640,165},{1750,1550,84},
    {2140,1660,129},{2530,1540,53},{2970,1630,23},{3440,1580,9},{3820,1630,126},
    {4230,1540,32},{4660,1640,16},{4870,1580,80},{5320,1625,45},{5680,1560,64},{6140,1550,122}
};
}

float ASiegeGameMode::AncientRoadCenter(float X,int32 Route) {
    return AncientAxis(X)+(Route==0?1.f:-1.f)*AncientOffset(X);
}

FVector2f ASiegeGameMode::AncientPadSite(int32 Index) {
    constexpr float Sites[]={680.f,1320.f,1960.f,2600.f,3240.f,3880.f,4520.f,5160.f,5800.f};
    constexpr int32 PadsPerRoute=MissionPadCount/2;
    const int32 Route=Index/PadsPerRoute;
    const float X=Sites[Index%PadsPerRoute];
    const float Side=Route==0?1.f:-1.f;
    return {X,AncientRoadCenter(X,Route)+Side*(DesertRoadHalfWidth+195.f)};
}

float ASiegeGameMode::AncientValleyGroundHeight(float X,float Y) const {
    const float Across=FMath::Abs(Y-AncientAxis(X));
    const float Bear=Y-AncientAxis(X);
    const float Shoulder=Across-AncientOffset(X)-DesertRoadHalfWidth;
    const float Broad=FMath::PerlinNoise2D(FVector2D(X/515.f+12.4f,Y/390.f-23.7f));
    const float Fine=FMath::PerlinNoise2D(FVector2D(X/187.f-31.2f,Y/151.f+9.6f));

    // The shallow terrain bench supports the pads. The rock faces are static
    // meshes seated beyond it, with sand showing at their base.
    const float Wash=FMath::Sin(X/253.f+Bear/195.f+1.25f*FMath::Sin(Bear/240.f));
    const float BankNoise=FMath::PerlinNoise2D(FVector2D(X/780.f+2.7f,Bear/425.f-11.f));
    const float TerraceEdge=42.f*BankNoise+24.f*Wash;
    float Surface=AncientRoadGrade(X)+Broad*31.f+Fine*11.f+Wash*9.f;
    Surface+=TerraceRise*FMath::SmoothStep(-115.f,160.f,Shoulder+TerraceEdge);
    Surface+=(205.f+225.f*Broad+100.f*BankNoise)*FMath::SmoothStep(1400.f,2550.f,Across+90.f*Wash);
    Surface+=(165.f+145.f*BankNoise)*FMath::SmoothStep(2420.f,3560.f,Across);

    if (Shoulder>0.f && Shoulder<400.f && X>470.f && X<6010.f) {
        const int32 FirstPad=Y>AncientAxis(X)?0:MissionPadCount/2;
        for(int32 I=FirstPad;I<FirstPad+MissionPadCount/2;++I) {
            const FVector2f Site=AncientPadSite(I);
            const float RadiusSq=FVector2f::DistSquared({X,Y},Site);
            if(RadiusSq<FMath::Square(181.f)) {
                const float Level=AncientRoadGrade(Site.X)+TerraceRise;
                Surface=FMath::Lerp(Level,Surface,FMath::SmoothStep(126.f,181.f,FMath::Sqrt(RadiusSq)));
                break;
            }
        }
    }
    return Surface;
}

void ASiegeGameMode::CreateAncientValleyScenery() {
    int32 Placed=0;
    int32 MaxLod0Triangles=0;
    for(int32 Variant=0;Variant<UE_ARRAY_COUNT(AncientMeshPaths);++Variant) {
        auto* Mesh=LoadObject<UStaticMesh>(nullptr,AncientMeshPaths[Variant]);
        checkf(Mesh,TEXT("Missing Valley of the Ancient rock mesh %s"),AncientMeshPaths[Variant]);
        const FBox Bounds=Mesh->GetBoundingBox();

        TArray<FTransform> Instances;
        const auto SeatMesh=[&](float Along,float Across,const FRotator& Rotation,const FVector& Scale,float Buried) {
            const float Y=AncientAxis(Along)+Across;
            const FBox Seat=Bounds.TransformBy(FTransform(Rotation,FVector::ZeroVector,Scale));
            const FVector Center=Seat.GetCenter();
            const double HeightAtBase=Height(Along,Y)-Seat.GetSize().Z*Buried;
            Instances.Emplace(Rotation,FVector(Along-Center.X,Y-Center.Y,HeightAtBase-Seat.Min.Z),Scale);
        };
        for(const auto& Rock:AncientWalls) {
            if(static_cast<int32>(Rock.Rock)==Variant)
                SeatMesh(Rock.Along,Rock.Across,Rock.Rotation,Rock.Scale,Rock.BuriedFraction);
        }
        if(Variant==static_cast<int32>(EPassRock::Stone)) {
            for(const auto& Patch:AncientScree) {
                const float Inward=FMath::Sign(Patch.Across);
                SeatMesh(Patch.Along,Patch.Across,FRotator(-7,Patch.Bearing,2),FVector(.52,.67,.59),.34f);
                SeatMesh(Patch.Along-83,Patch.Across+47*Inward,FRotator(5,Patch.Bearing+93,0),FVector(.24,.35,.29),.38f);
                SeatMesh(Patch.Along+48,Patch.Across-33*Inward,FRotator(0,Patch.Bearing-28,-5),FVector(.19,.28,.23),.30f);
            }
        }

        auto* Batch=NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
        Batch->SetStaticMesh(Mesh);
        Batch->SetMobility(EComponentMobility::Static);
        Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Batch->SetCanEverAffectNavigation(false);
        Batch->SetCastShadow(true);
        Batch->ComponentTags.Add(TEXT("AncientValleyRock"));
        Batch->bAutoRebuildTreeOnInstanceChanges=false;
        Batch->RegisterComponent();
        Batch->AddInstances(Instances,false,true,false);
        Batch->BuildTreeIfOutdated(false,true);
        Placed+=Instances.Num();
        MaxLod0Triangles+=Instances.Num()*Mesh->GetNumTriangles(0);
    }
    UE_LOG(LogTemp,Display,TEXT("Ancient Valley: %d rock instances, %d triangles if all are drawn at LOD0."),
        Placed,MaxLod0Triangles);
}
