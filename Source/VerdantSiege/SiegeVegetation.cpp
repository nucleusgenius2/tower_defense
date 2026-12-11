#include "SiegeWorld.h"
#include "SiegeSnowVillage.h"
#include "SiegeEntranceGrove.h"

#include "Async/ParallelFor.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RotationMatrix.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#if WITH_EDITOR
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"
#endif




namespace {
enum EGroundPlant : uint8 { Bare, ShortGrass, Fescue, DryGrass, Clover, MeadowForbs, SeedGrass, MeadowTurf,
    Wildflower, ShaderMeadow, SpreadingShrub, LayeredShrub, TallShrub, FloweringShrub, RoundShrub, PlantCount };
enum EMeadowBiome : uint8 { FreshMeadow, DryMeadow, Scrub, BiomeCount };
constexpr uint8 PlantBits = 4;
constexpr uint8 PlantMask = (1 << PlantBits) - 1;

constexpr int32 CoverColumns = 104;
constexpr int32 CoverRows = 76;
constexpr float CoverCell = 60.f;
constexpr float CoverMinX = -720.f;
constexpr float CoverMinY = -2280.f;
// Include the detailed terrain and the forest relief's sampling footprint.
constexpr int32 CoverPadding = 36;
constexpr int32 CachedCoverColumns = CoverColumns + 2 * CoverPadding;
constexpr int32 CachedCoverRows = CoverRows + 2 * CoverPadding;
// Foliage spans the whole detailed highland surface. Keep the independent
// 104x76 biome grid above exactly as painted; expanding plants must not repaint it.
constexpr int32 VegetationColumns=160;
constexpr int32 VegetationRows=132;
constexpr float VegetationMinX=-2400.f;
constexpr float VegetationMinY=-3960.f;
TArray<FLinearColor> GroundBiomes;
TMap<FIntPoint, FLinearColor> ExtendedGroundBiomes;

FVector2f CoverCellCenter(int32 Col, int32 Row) {
    return FVector2f(CoverMinX + (Col + .5f) * CoverCell,
                     CoverMinY + (Row + .5f) * CoverCell);
}

FVector2f VegetationCellCenter(int32 Cell) {
    return FVector2f(VegetationMinX+(Cell%VegetationColumns+.5f)*CoverCell,
        VegetationMinY+(Cell/VegetationColumns+.5f)*CoverCell);
}

FVector2f PlantPosition(int32 Cell) {
    FRandomStream Random(21791 + Cell * 397);
    return VegetationCellCenter(Cell) + FVector2f(Random.FRandRange(-10.f,10.f), Random.FRandRange(-10.f,10.f));
}

float PlantRadius(uint8 Plant) {
    return Plant >= SpreadingShrub ? 120.f : Plant==MeadowForbs?110.f:80.f;
}

bool HighlandFootprint(FVector2f At,float Radius) {
    if(FMath::Abs(At.Y)<=Radius) return false;
    const int32 Side=At.Y>0?1:-1;
    // Follow the irregular mountain foot on both sides of the valley. Check
    // the full footprint so shrubs and tree crowns cannot overhang the lowland.
    for(float Offset:{-Radius,0.f,Radius}) {
        if(FMath::Abs(At.Y)-Radius<ASiegeGameMode::Edge(At.X+Offset,Side)+12.f) return false;
    }
    return true;
}

float Fields(FVector2f At, float Period, FVector2D Offset) {
    return FMath::PerlinNoise2D(FVector2D(At) / Period + Offset);
}

struct FVegetationPatch {
    FVector2f Center;
    FVector2f Extent;
    float Slant;
};

const FVegetationPatch WoodlandSites[] = {
    {{-650, 2240}, {830, 620}, -.28f},
    {{1690, 2530}, {910, 655},  .36f},
    {{4030, 2670}, {1100, 720}, -.25f},
    {{560, -2480}, {1050, 770}, -.38f},
    {{3530, -2490}, {1120, 750}, .26f},
};

float VegetationPatchWeight(FVector2f At, const FVegetationPatch& Site) {
    FVector2f Local = At - Site.Center;
    Local.Y -= Local.X * Site.Slant;
    const float Radius = (Local / Site.Extent).SizeSquared();
    if (Radius > 1.42f) return 0.f;
    const float Boundary = Fields(At, 410.f, FVector2D(41.2, 17.9)) * .44f;
    return 1.f - FMath::SmoothStep(.38f, 1.14f, Radius + Boundary);
}

float PlatformMeadowWeight(FVector2f At) {
    // Leave room between the meadow patches, including between the pads and
    // the trees. The planting pass handles the actual sand and pad footprints.
    static const FVegetationPatch Patches[] = {
        {{420, 1490}, {275, 355}, .43f},
        {{710, 1750}, {355, 410}, -.35f},
        {{1580, -1730}, {415, 460}, -.29f},
        {{2140, -1740}, {490, 530}, .28f},
        {{2670, -1470}, {430, 365}, -.46f},
        {{2510, -2110}, {385, 340}, -.23f},
    };
    float Weight = 0.f;
    for (const FVegetationPatch& Patch : Patches) {
        Weight = FMath::Max(Weight, VegetationPatchWeight(At, Patch));
    }
    return Weight;
}

bool RealGrassPatchAt(FVector2f At) {
    return Fields(At,480.f,FVector2D(7.4,25.3))>.015f||SiegeEntranceGrove::Weight(At)>.03f||PlatformMeadowWeight(At)>.03f;
}

float RealGrassDensityAt(FVector2f At) {
    // Keep the existing stands, but feather their silhouettes from scattered
    // low tufts into a fuller core instead of filling a binary patch mask.
    const float Meadow=FMath::SmoothStep(.015f,.36f,Fields(At,480.f,FVector2D(7.4,25.3)));
    const float Grove=SiegeEntranceGrove::Weight(At)*FMath::Lerp(.56f,.88f,
        FMath::SmoothStep(-.35f,.35f,Fields(At,210.f,FVector2D(16.1,53.7))));
    const float PlatformMeadow=PlatformMeadowWeight(At)*FMath::Lerp(.59f,.99f,
        FMath::SmoothStep(-.35f,.32f,Fields(At,180.f,FVector2D(13.9,42.1))));
    return FMath::Max3(Meadow,Grove,PlatformMeadow);
}

FLinearColor CoverTint(uint8 Cell) {
    if (!Cell) return FLinearColor(0, 0, 0, 1);
    switch (Cell >> PlantBits) {
        case FreshMeadow: return FLinearColor(.92f, 0, 0, 1);
        case DryMeadow: return FLinearColor(0, .95f, 0, 1);
        case Scrub: return FLinearColor(0, 0, .96f, 1);
        default: return FLinearColor(0, 0, 0, 1);
    }
}

EMeadowBiome BiomeAt(FVector2f At) {
    struct FBiomeSite { FVector2f Position; EMeadowBiome Biome; };
    static const FBiomeSite Sites[] = {
        {{0,-360}, FreshMeadow}, {{660,360}, DryMeadow}, {{1410,-430}, Scrub},
        {{2280,360}, FreshMeadow}, {{3250,-390}, DryMeadow}, {{4300,430}, Scrub},
        {{470,-1460}, DryMeadow}, {{1510,-1580}, FreshMeadow}, {{2530,-1490}, Scrub},
        {{3800,-1530}, DryMeadow}, {{4840,-1640}, FreshMeadow},
        {{460,1520}, Scrub}, {{1550,1360}, DryMeadow}, {{2570,1660}, FreshMeadow},
        {{3720,1400}, Scrub}, {{4930,1680}, DryMeadow},
    };
    // Break up the boundaries without breaking up the larger zones.
    const FVector2f Warped = At + 310.f * FVector2f(
        Fields(At, 475.f, FVector2D(16.2, -39.1)), Fields(At, 520.f, FVector2D(-32.1, 70.4)));
    float BestDistance = MAX_flt;
    EMeadowBiome Best = FreshMeadow;
    for (const FBiomeSite& Site : Sites) {
        const FVector2f Delta = Warped - Site.Position;
        const float Distance = Delta.X * Delta.X + Delta.Y * Delta.Y * 1.35f;
        if (Distance < BestDistance) { BestDistance = Distance; Best = Site.Biome; }
    }
    return Best;
}

FLinearColor BiomeBlendAt(FVector2f Center) {
    FLinearColor Blend(0, 0, 0, 0);
    for (int32 Y = -1; Y <= 1; ++Y) for (int32 X = -1; X <= 1; ++X) {
        const float Weight = (X == 0 ? 2.f : 1.f) * (Y == 0 ? 2.f : 1.f) / 16.f;
        const uint8 Biome = BiomeAt(Center + FVector2f(X, Y) * 90.f);
        Blend += CoverTint((Biome << PlantBits) | ShortGrass) * Weight;
    }
    return Blend;
}

struct FTerraceStone {
    FVector2f Position;
    FVector HalfSize;
    double Yaw;
};

TArray<FTerraceStone> TerraceStones(TConstArrayView<FSiegePad> Pads) {
    const int32 Sites[] = {0, 3, 7, 10, 14, 17};
    const float Offsets[] = {255, 365, 255, 325, 260, 295};
    TArray<FTerraceStone> Result;
    for (int32 I = 0; I < UE_ARRAY_COUNT(Sites); ++I) {
        const FVector& Pad = Pads[Sites[I]].Position;
        const float Side = Pad.Y > 0 ? 1.f : -1.f;
        const FVector2f At(Pad.X + (I % 2 ? 104 : -84), Pad.Y + Side * Offsets[I]);
        Result.Add({At, FVector(60 + (I * 19) % 38, 46 + (I * 13) % 25, 41 + (I * 11) % 22), 32.f + I * 71.f});
    }
    return Result;
}

struct FPlantGeometry {
    FMeshDescription& Mesh;
    FStaticMeshAttributes Attributes;
    FPolygonGroupID Group;

    explicit FPlantGeometry(FMeshDescription& Description)
        : Mesh(Description), Attributes(Description) {
        Attributes.Register();
        Attributes.GetVertexInstanceUVs().SetNumChannels(1);
        Group = Mesh.CreatePolygonGroup();
    }

    FVertexInstanceID Vertex(FVector3f Position, FVector3f Normal, float Height, float Light, float Leaf,
        FVector2f UV = FVector2f::ZeroVector) {
        const FVertexID ID = Mesh.CreateVertex();
        Attributes.GetVertexPositions()[ID] = Position;
        const FVertexInstanceID Instance = Mesh.CreateVertexInstance(ID);
        Attributes.GetVertexInstanceNormals()[Instance] = Normal;
        Attributes.GetVertexInstanceTangents()[Instance] =
            FVector3f::CrossProduct(FVector3f(0, 1, 0), Normal).GetSafeNormal();
        Attributes.GetVertexInstanceBinormalSigns()[Instance] = 1;
        Attributes.GetVertexInstanceUVs().Set(Instance, 0, UV);
        // The fast static-mesh builder encodes this attribute as sRGB. These
        // channels carry height, shade and species tags, so preserve their bytes.
        const FColor Data(FMath::RoundToInt(FMath::Clamp(Height,0.f,1.f)*255),
            FMath::RoundToInt(FMath::Clamp(Light,0.f,1.f)*255),
            FMath::RoundToInt(FMath::Clamp(Leaf,0.f,1.f)*255),255);
        Attributes.GetVertexInstanceColors()[Instance] = FVector4f(FLinearColor::FromSRGBColor(Data));
        return Instance;
    }

    void Triangle(FVertexInstanceID A, FVertexInstanceID B, FVertexInstanceID C) {
        const FVertexInstanceID Corners[] = {A, C, B};
        Mesh.CreatePolygon(Group, Corners);
    }
};

// Curved blades retain open spaces within each tuft, so the real meadow's
// clover, flowers and seed heads stay visible. Preserve the footprint at LODs.
void Flower(FPlantGeometry& Geometry,FVector3f Center,float Size,float Height,float Tag);
bool KeepFoliagePart(int32 Index,int32 SourceCount,int32 LODCount) {
    return (Index+1)*LODCount/SourceCount!=Index*LODCount/SourceCount;
}

void IncludeFoliageLODBounds(UStaticMesh* Mesh) {
    const FBox LODZero=Mesh->GetRenderData()->Bounds.GetBox();
    FBox AllLODs=Mesh->GetBoundingBox();
    for(const auto& LOD:Mesh->GetRenderData()->LODResources) {
        const auto& Positions=LOD.VertexBuffers.PositionVertexBuffer;
        for(uint32 Vertex=0;Vertex<Positions.GetNumVertices();++Vertex)
            AllLODs+=FVector(Positions.VertexPosition(Vertex));
    }
    Mesh->SetNegativeBoundsExtension(LODZero.Min-AllLODs.Min);
    Mesh->SetPositiveBoundsExtension(AllLODs.Max-LODZero.Max);
    Mesh->CalculateExtendedBounds();
}

void GrassMesh(FPlantGeometry& Geometry, FRandomStream& Random, uint8 Plant, int32 LOD) {
    const bool Tall = Plant == Fescue || Plant == SeedGrass;
    const bool Meadow = Plant == DryGrass;
    const bool Turf = Plant == MeadowTurf;
    const bool Lawn = Plant != SeedGrass;
    constexpr int32 Count[]={42,34,25};
    constexpr int32 TurfCount[]={108,86,68};
    constexpr float BladeWidth[]={.93f,1.05f,1.50f};
    // Broaden distant blades to keep the tuft visible at tactical zoom.
    constexpr float TurfWidth[]={1.40f,1.68f,2.52f};
    const float SpreadRadius = Turf ? 43.f : Tall ? 39.f : Meadow ? 40.f : 33.f;
    const int32 SourceCount = Turf ? TurfCount[0] : Count[0];
    const int32 RenderCount = Turf ? TurfCount[LOD] : Count[LOD];
    FRandomStream Blades(Random.GetUnsignedInt());
    for (int32 I = 0; I < SourceCount; ++I) {
        const float Angle = Blades.FRandRange(0, 2 * PI);
        const FVector3f Along(FMath::Cos(Angle), FMath::Sin(Angle), 0);
        const FVector3f Across(-Along.Y, Along.X, 0);
        const float Spread = FMath::Sqrt(Blades.FRand())*SpreadRadius;
        const float RootAngle=Blades.FRandRange(0,2*PI);
        const FVector3f Root(FMath::Cos(RootAngle)*Spread,FMath::Sin(RootAngle)*Spread,0);
        const float Z = Turf?Blades.FRandRange(19.f,37.f):Blades.FRandRange(19.f, 39.f) - Spread * .42f + (Tall ? 8.f : Meadow ? -3.f : 0.f);
        const float Width = Turf ? Blades.FRandRange(.75f,1.25f)*TurfWidth[LOD] :
            Blades.FRandRange(1.0f,1.65f)*BladeWidth[LOD];
        const float Lean=Blades.FRandRange(.58f,.94f)*(Tall?.56f:1.f);
        const FVector3f Mid = Root + Along * (Z * Lean * .16f) + FVector3f(0, 0, Z * .55f);
        const FVector3f Crown = Root + Along * (Z * Lean * .49f) + FVector3f(0,0,Z*.89f);
        const FVector3f Tip = Root + Along * (Z * Lean)
            + FVector3f(0, 0, Z*(Tall?1.f:Blades.FRandRange(.78f,.91f)));
        // Light the lawn with the slope of the tuft. Facing each blade toward
        // its own light direction puts dark streaks through the cover.
        const FVector3f RootNormal = Lawn ? FVector3f::UpVector : (FVector3f::UpVector*.65f+Along*.76f).GetSafeNormal();
        const FVector3f MidNormal = Lawn ? FVector3f::UpVector : (FVector3f::UpVector*.84f+Along*.54f).GetSafeNormal();
        const FVector3f TipNormal = Lawn ? FVector3f::UpVector : (FVector3f::UpVector*.96f+Along*.28f).GetSafeNormal();
        const float Light = Blades.FRandRange(.62f, .90f);
        // Every LOD samples the same rooted blades, so the tuft holds together
        // when the geometry and its temporal coverage change.
        if (!KeepFoliagePart(I, SourceCount, RenderCount)) continue;
        const auto A = Geometry.Vertex(Root - Across * Width, RootNormal, 0, Light, 1);
        const auto B = Geometry.Vertex(Root + Across * Width, RootNormal, 0, Light, 1);
        const float HeightScale=Turf?40.f:30.f;
        const auto C = Geometry.Vertex(Mid - Across * Width * .64f, MidNormal, Z * .55f / HeightScale, Light, 1);
        const auto D = Geometry.Vertex(Mid + Across * Width * .64f, MidNormal, Z * .55f / HeightScale, Light, 1);
        const auto E = Geometry.Vertex(Tip, TipNormal, Z / HeightScale, Light, 1);
        if(LOD<2) {
            const auto F=Geometry.Vertex(Crown-Across*Width*.32f,TipNormal,Z*.89f/HeightScale,Light,1);
            const auto G=Geometry.Vertex(Crown+Across*Width*.32f,TipNormal,Z*.89f/HeightScale,Light,1);
            Geometry.Triangle(A,B,C);Geometry.Triangle(B,D,C);
            Geometry.Triangle(C,D,F);Geometry.Triangle(D,G,F);Geometry.Triangle(F,G,E);
        } else {
            Geometry.Triangle(A, B, C); Geometry.Triangle(B, D, C); Geometry.Triangle(C, D, E);
        }
    }
}

void LowGrassVolumeMesh(FMeshDescription& Description,int32 LOD) {
    FPlantGeometry Geometry(Description);
    FRandomStream Random(319071);
    const int32 Count=LOD==0?40:LOD==1?24:16;
    for(int32 I=0;I<Count;++I) {
        const float RootAngle=Random.FRandRange(0,2*PI),Radius=FMath::Sqrt(Random.FRand())*17;
        const FVector3f Root(FMath::Cos(RootAngle)*Radius,FMath::Sin(RootAngle)*Radius,.25f);
        const float Angle=Random.FRandRange(0,2*PI),Height=Random.FRandRange(8.f,14.f);
        // The distant LOD retains a broad bent tip, so a top view sees the
        // blade's length instead of only a subpixel upright edge.
        const float Reach=LOD==2?Random.FRandRange(12.f,21.f):Random.FRandRange(8.f,15.f);
        const float Width=Random.FRandRange(.65f,1.05f)*(LOD==2?1.65f:1.f);
        const FVector3f Along(FMath::Cos(Angle),FMath::Sin(Angle),0),Across(-Along.Y,Along.X,0);
        const FVector3f Mid=Root+Along*(Reach*.30f)+FVector3f(0,0,Height*.66f);
        const FVector3f Tip=Root+Along*Reach+FVector3f(0,0,Height*Random.FRandRange(.78f,.96f));
        const float Tone=Random.FRandRange(.80f,1.f);
        auto V=[&](FVector3f P){return Geometry.Vertex(P,FVector3f::UpVector,P.Z/15.f,Tone,.5f);};
        const auto A=V(Root-Across*Width),B=V(Root+Across*Width);
        const auto C=V(Mid-Across*(Width*.60f)),D=V(Mid+Across*(Width*.60f)),E=V(Tip);
        Geometry.Triangle(A,B,C);Geometry.Triangle(B,D,C);Geometry.Triangle(C,D,E);
    }
}

// A bent leaf is opaque geometry. Several leaves on a twig create a dense
// spray. The gaps between sprays give the shrub an irregular outline.
void ShrubLeaf(FPlantGeometry& Geometry, FVector3f Root, FVector3f Tip, float Width,
               float PlantHeight, float Tone, float Twist, bool Folded) {
    const FVector3f Along = (Tip - Root).GetSafeNormal2D();
    const FVector3f Across(-Along.Y, Along.X, 0);
    const FVector3f Normal = (FVector3f::UpVector - Along * .31f + Across * Twist).GetSafeNormal();
    auto LeafVertex = [&](FVector3f Position, float Light) {
        return Geometry.Vertex(Position, Normal, Position.Z / PlantHeight, Light, 1);
    };
    const auto Ridge=LeafVertex(FMath::Lerp(Root,Tip,.48f)+FVector3f(0,0,Width*(Folded?.25f:.10f)),Tone);
    TArray<FVertexInstanceID,TInlineAllocator<10>> Outline;
    Outline.Add(LeafVertex(Root,Tone*.77f));
    const int32 Steps=Folded?4:3;
    for(int32 I=1;I<Steps;++I) {
        const float T=I/float(Steps),Bulge=FMath::Sin(T*PI);
        Outline.Add(LeafVertex(FMath::Lerp(Root,Tip,T)+Across*(Width*Bulge)
            +FVector3f(0,0,-Twist*Width*Bulge),Tone*.88f));
    }
    Outline.Add(LeafVertex(Tip,Tone));
    for(int32 I=Steps-1;I>0;--I) {
        const float T=I/float(Steps),Bulge=FMath::Sin(T*PI);
        Outline.Add(LeafVertex(FMath::Lerp(Root,Tip,T)-Across*(Width*Bulge)
            +FVector3f(0,0,Twist*Width*Bulge),Tone*.93f));
    }
    for(int32 I=0;I<Outline.Num();++I) Geometry.Triangle(Outline[I],Outline[(I+1)%Outline.Num()],Ridge);
}

void ShrubTwig(FPlantGeometry& Geometry, FVector3f Root, FVector3f Tip, float Width, float PlantHeight) {
    const FVector3f Along = (Tip - Root).GetSafeNormal2D();
    const FVector3f Across(-Along.Y, Along.X, 0);
    const FVector3f Normal = (FVector3f::UpVector - Along * .38f).GetSafeNormal();
    const auto A = Geometry.Vertex(Root - Across * Width, Normal, Root.Z / PlantHeight, .54f, 0);
    const auto B = Geometry.Vertex(Root + Across * Width, Normal, Root.Z / PlantHeight, .64f, 0);
    const auto C = Geometry.Vertex(Tip + Across * Width * .27f, Normal, Tip.Z / PlantHeight, .67f, 0);
    const auto D = Geometry.Vertex(Tip - Across * Width * .27f, Normal, Tip.Z / PlantHeight, .52f, 0);
    Geometry.Triangle(A, B, C);
    Geometry.Triangle(A, C, D);
}

void Flower(FPlantGeometry& Geometry, FVector3f Center, float Size, float Height, float Tag=.60f) {
    for (int32 Petal=0; Petal<5; ++Petal) {
        const float Angle=Petal*2*PI/5;
        const FVector3f Along(FMath::Cos(Angle),FMath::Sin(Angle),0);
        const FVector3f Across(-Along.Y,Along.X,0);
        const auto A=Geometry.Vertex(Center,FVector3f::UpVector,Center.Z/Height,.83f,Tag);
        const auto B=Geometry.Vertex(Center+Along*Size+Across*(Size*.44f),FVector3f::UpVector,Center.Z/Height,1,Tag);
        const auto C=Geometry.Vertex(Center+Along*(Size*1.36f),FVector3f::UpVector,Center.Z/Height,1,Tag);
        const auto D=Geometry.Vertex(Center+Along*Size-Across*(Size*.44f),FVector3f::UpVector,Center.Z/Height,.9f,Tag);
        Geometry.Triangle(A,B,C);Geometry.Triangle(A,C,D);
    }
}

// A low, fine-grained mat rather than another tall grass clump. Trifoliate
// leaves and tiny ivory flowers remain visible from the strategy camera.
void CloverMesh(FPlantGeometry& Geometry, FRandomStream& Random, int32 LOD) {
    constexpr int32 Sprigs[]={49,33,25};
    constexpr float BloomSize[]={1.4f,1.65f,1.95f};
    constexpr float LeafWidths[]={1.f,1.12f,1.22f};
    for(int32 I=0;I<Sprigs[0];++I) {
        const bool HasBloom=I%8==0;
        const float Angle=Random.FRandRange(0,2*PI),Radius=FMath::Sqrt(Random.FRand())*34;
        const FVector3f Root(FMath::Cos(Angle)*Radius,FMath::Sin(Angle)*Radius,-.8f);
        const FVector3f Joint=Root+FVector3f(Random.FRandRange(-3.f,3.f),Random.FRandRange(-3.f,3.f),Random.FRandRange(5.f,13.f));
        for(int32 Leaf=0;Leaf<3;++Leaf) {
            const float Fan=Angle+Leaf*2*PI/3;
            const FVector3f Along(FMath::Cos(Fan),FMath::Sin(Fan),.18f);
            const float Twist=Random.FRandRange(-.35f,.35f),Tone=Random.FRandRange(.67f,1.f);
            const float Width=Random.FRandRange(2.1f,3.9f),Length=Random.FRandRange(4.2f,8.f);
            if(HasBloom||KeepFoliagePart(I,Sprigs[0],Sprigs[LOD]))
                ShrubLeaf(Geometry,Joint,Joint+Along*Length,Width*LeafWidths[LOD],18,Tone,Twist,LOD==0);
        }
        if(HasBloom) Flower(Geometry,Joint+FVector3f(0,0,4.f),BloomSize[LOD],18);
    }
}

void ForbMesh(FPlantGeometry& Geometry, FRandomStream& Random, int32 LOD) {
    constexpr int32 Fronds[]={9,7,5},Pairs[]={7,6,5};
    constexpr float LeafWidths[]={1.f,1.08f,1.20f};
    for(int32 I=0;I<Fronds[0];++I) {
        const bool KeepFrond=KeepFoliagePart(I,Fronds[0],Fronds[LOD]);
        const float Angle=I*2.399963f+Random.FRandRange(-.4f,.4f);
        const FVector3f Along(FMath::Cos(Angle),FMath::Sin(Angle),0),Across(-Along.Y,Along.X,0);
        const FVector3f Root=Along*Random.FRandRange(1.f,13.f);
        const float Height=Random.FRandRange(53.f,82.f),Reach=Random.FRandRange(36.f,58.f);
        FVector3f Previous=Root;
        for(int32 Pair=0;Pair<Pairs[0];++Pair) {
            const float T=(Pair+1.f)/(Pairs[0]+1);
            const FVector3f Joint=Root+Along*(Reach*T*T)+FVector3f(0,0,Height*FMath::Sin(T*PI*.72f));
            const bool KeepPair=KeepFrond&&KeepFoliagePart(Pair,Pairs[0],Pairs[LOD]);
            if(KeepPair) {
                ShrubTwig(Geometry,Previous,Joint,.40f,85);
                Previous=Joint;
            }
            for(float Side:{-1.f,1.f}) {
                const float Length=(1-T*.72f)*Random.FRandRange(13.f,22.f);
                const FVector3f Tip=Joint+Across*(Side*Length)+Along*(Length*.45f)+FVector3f(0,0,2.5f);
                const float Tone=Random.FRandRange(.64f,.95f);
                if(KeepPair) ShrubLeaf(Geometry,Joint,Tip,Length*.18f*LeafWidths[LOD],85,Tone,Side*.35f,LOD==0);
            }
        }
        if(KeepFrond) ShrubLeaf(Geometry,Previous,Root+Along*Reach+FVector3f(0,0,Height*.77f),3.3f,85,.9f,0,false);
    }
}

void WildflowerMesh(FPlantGeometry& Geometry,FRandomStream& Random,int32 LOD) {
    // Keep every bloom through the LOD transition. Wider petals hold their
    // color over several pixels when the camera is fully zoomed out.
    constexpr float PetalSize[]={4.5f,5.5f,7.2f};
    constexpr float CenterSize[]={2.1f,2.35f,2.7f};
    for(int32 Stem=0;Stem<3;++Stem) {
        const float Angle=Stem*2.399963f;
        const FVector3f Along(FMath::Cos(Angle),FMath::Sin(Angle),0);
        const FVector3f Root=Along*Random.FRandRange(1.f,9.f);
        const float Height=Random.FRandRange(43.f,66.f);
        const FVector3f Tip=Root+Along*8.f+FVector3f(0,0,Height);
        ShrubTwig(Geometry,Root,Tip,.58f,70);
        for(int32 Leaf=0;Leaf<4;++Leaf) {
            const float T=.17f+Leaf*.17f,Side=Leaf%2?-1.f:1.f;
            const FVector3f Joint=FMath::Lerp(Root,Tip,T);
            const FVector3f End=Joint+FVector3f(-Along.Y,Along.X,.21f)*(Side*Random.FRandRange(12.f,20.f));
            if(LOD==2&&Leaf%2!=0) continue;
            ShrubLeaf(Geometry,Joint,End,3.6f,70,.88f,Side*.31f,LOD==0);
        }
        Flower(Geometry,Tip,PetalSize[LOD],70,.79f);
        Flower(Geometry,Tip+FVector3f(0,0,1.1f),CenterSize[LOD],70,.60f);
    }
}

void SeedHeads(FPlantGeometry& Geometry, FRandomStream& Random, int32 LOD) {
    for(int32 I=0;I<(LOD==0?9:6);++I) {
        const float Angle=I*2.399963f;
        const FVector3f Along(FMath::Cos(Angle),FMath::Sin(Angle),0),Across(-Along.Y,Along.X,0);
        const FVector3f Root=Along*Random.FRandRange(4.f,22.f),Tip=Root+Along*6.f+FVector3f(0,0,Random.FRandRange(45.f,66.f));
        ShrubTwig(Geometry,Root,Tip,.42f,68);
        for(int32 Grain=0;Grain<5;++Grain) {
            const FVector3f Center=Tip-FVector3f(0,0,Grain*1.8f);
            const float Side=Grain%2?-1.f:1.f;
            const auto A=Geometry.Vertex(Center-Along*.7f,FVector3f::UpVector,1,.87f,.36f);
            const auto B=Geometry.Vertex(Center+Across*(Side*2.8f)+FVector3f(0,0,2),FVector3f::UpVector,1,1,.36f);
            const auto C=Geometry.Vertex(Center+FVector3f(0,0,4),FVector3f::UpVector,1,.95f,.36f);
            Geometry.Triangle(A,B,C);
        }
    }
}

void TreeStem(FPlantGeometry& Geometry,FVector3f Root,FVector3f Tip,float Radius,float EndRadius,float Height,int32 LOD) {
    const FVector3f Axis=(Tip-Root).GetSafeNormal();
    const FVector3f Across=FVector3f::CrossProduct(Axis,FVector3f(0,1,0)).GetSafeNormal();
    const FVector3f Along=FVector3f::CrossProduct(Axis,Across).GetSafeNormal();
    const int32 Sides=LOD==0?7:5;
    for(int32 I=0;I<Sides;++I) {
        const float A=I*2*PI/Sides,B=(I+1)*2*PI/Sides;
        const FVector3f NA=Across*FMath::Cos(A)+Along*FMath::Sin(A),NB=Across*FMath::Cos(B)+Along*FMath::Sin(B);
        const auto V0=Geometry.Vertex(Root+NA*Radius,NA,Root.Z/Height,.78f,0);
        const auto V1=Geometry.Vertex(Root+NB*Radius,NB,Root.Z/Height,.90f,0);
        const auto V2=Geometry.Vertex(Tip+NA*EndRadius,NA,Tip.Z/Height,.83f,0);
        const auto V3=Geometry.Vertex(Tip+NB*EndRadius,NB,Tip.Z/Height,.94f,0);
        Geometry.Triangle(V0,V1,V2);Geometry.Triangle(V1,V3,V2);
    }
}

void YoungPineMesh(FMeshDescription& Description,int32 LOD) {
    FPlantGeometry Geometry(Description);FRandomStream Random(97431);
    constexpr float Height=290.f;
    constexpr int32 Sprays[]={12,10,8}, Needles[]={18,14,10};
    constexpr float NeedleHalfWidth[]={1.2f,1.65f,2.35f};
    TreeStem(Geometry,FVector3f(0,0,-5),FVector3f(4,-3,Height),7.f,.5f,Height,LOD);
    for(int32 Tier=0;Tier<7;++Tier) {
        const float Level=Tier/7.f;
        const float Z=Height*(.30f+Level*.65f),Reach=95.f*(1-Level)+12;
        const int32 Branches=Tier<4?6:5;
        for(int32 Branch=0;Branch<Branches;++Branch) {
            const float Angle=Branch*2*PI/Branches+Tier*1.73f+Random.FRandRange(-.12f,.12f);
            const FVector3f Along(FMath::Cos(Angle),FMath::Sin(Angle),0),Across(-Along.Y,Along.X,0);
            const FVector3f Root(0,0,Z),Tip=Root+Along*Reach+FVector3f(0,0,10-Tier);
            TreeStem(Geometry,Root,Tip,2.f-Level,.3f,Height,LOD);
            for(int32 Spray=0;Spray<Sprays[0];++Spray) {
                const float T=FMath::Lerp(.26f,1.f,Spray/float(Sprays[0]-1));
                const bool KeepSpray=KeepFoliagePart(Spray,Sprays[0],Sprays[LOD]);
                for(float Side:{-1.f,1.f}) {
                    const FVector3f Joint=FMath::Lerp(Root,Tip,T);
                    const FVector3f Fan=Joint+Across*(Side*(1-T*.7f)*21.f)+Along*10.f+FVector3f(0,0,4);
                    for(int32 Needle=0;Needle<Needles[0];++Needle) {
                        const float S=Needle/float(Needles[0]-1);
                        const FVector3f Base=FMath::Lerp(Joint,Fan,S);
                        const FVector3f Direction=(Along*.65f+Across*(Side*Random.FRandRange(.45f,1.f))
                            +FVector3f(0,0,Random.FRandRange(.12f,.65f))).GetSafeNormal();
                        const FVector3f End=Base+Direction*Random.FRandRange(14.f,23.f);
                        if(!KeepSpray||!KeepFoliagePart(Needle,Needles[0],Needles[LOD])) continue;
                        const auto A=Geometry.Vertex(Base-Along*NeedleHalfWidth[LOD],FVector3f::UpVector,Base.Z/Height,.66f,1);
                        const auto B=Geometry.Vertex(Base+Along*NeedleHalfWidth[LOD],FVector3f::UpVector,Base.Z/Height,.83f,1);
                        const auto C=Geometry.Vertex(End,FVector3f::UpVector,End.Z/Height,.94f,1);
                        Geometry.Triangle(A,B,C);
                    }
                }
            }
        }
    }
}

void MeadowTreeMesh(FMeshDescription& Description,int32 Variant,int32 LOD) {
    if(Variant==2) {YoungPineMesh(Description,LOD);return;}
    FPlantGeometry Geometry(Description);
    FRandomStream Random(85331+Variant*1709);
    const bool Birch=Variant==1;
    const float Height=Birch?310.f:270.f;
    const float CrownRadius=Birch?66.f:105.f;
    constexpr int32 Sprays[]={6,5,4}, Leaves[]={23,17,12};
    constexpr float LeafWidth[]={1.f,1.10f,1.36f};
    const FVector3f Lean(Variant==2?14.f:-9.f,Variant==1?11.f:4.f,0);
    FVector3f Previous(0,0,-5);
    for(int32 I=1;I<=5;++I) {
        const float T=I/5.f;
        const FVector3f Joint=Lean*(T*T)+FVector3f(0,0,Height*.90f*T);
        TreeStem(Geometry,Previous,Joint,FMath::Lerp(8.f,1.6f,(I-1)/5.f),FMath::Lerp(8.f,1.6f,T),Height,LOD);
        Previous=Joint;
    }
    const int32 Branches=Variant==1?10:12;
    for(int32 Branch=0;Branch<Branches;++Branch) {
        const float Angle=Branch*2.399963f+Random.FRandRange(-.38f,.38f);
        const FVector3f Along(FMath::Cos(Angle),FMath::Sin(Angle),0),Across(-Along.Y,Along.X,0);
        const float Level=Branch/float(Branches-1);
        const FVector3f Root=Lean*.5f+FVector3f(0,0,Height*(.37f+Level*.43f));
        const float Reach=CrownRadius*FMath::Lerp(1.f,.34f,Level)*Random.FRandRange(.86f,1.12f);
        const FVector3f Tip=Root+Along*Reach+FVector3f(0,0,Height*Random.FRandRange(.12f,.22f));
        const FVector3f Elbow=FMath::Lerp(Root,Tip,.52f)+FVector3f(0,0,-11);
        TreeStem(Geometry,Root,Elbow,3.8f-Level*1.9f,1.8f,Height,LOD);
        TreeStem(Geometry,Elbow,Tip,1.8f,.47f,Height,LOD);
        // Walk the same random sequence at every LOD to keep the branch and canopy layout.
        for(int32 Spray=0;Spray<Sprays[0];++Spray) {
            const bool KeepSpray=KeepFoliagePart(Spray,Sprays[0],Sprays[LOD]);
            const float T=FMath::Lerp(.43f,1.08f,Spray/float(Sprays[0]-1));
            const float Side=Spray%2?-1.f:1.f;
            const FVector3f Joint=FMath::Lerp(Elbow,Tip,T);
            const FVector3f Shoot=Joint+Across*(Side*Random.FRandRange(14.f,34.f))+Along*14.f
                +FVector3f(0,0,Birch?Random.FRandRange(-36.f,-15.f):Random.FRandRange(0.f,17.f));
            if(KeepSpray&&LOD<2) TreeStem(Geometry,Joint,Shoot,.84f,.22f,Height,LOD);
            for(int32 Leaf=0;Leaf<Leaves[0];++Leaf) {
                const float Fan=Random.FRandRange(0,2*PI);
                const FVector3f Direction(FMath::Cos(Fan),FMath::Sin(Fan),Random.FRandRange(-.5f,.6f));
                const FVector3f Base=Shoot+Along*Random.FRandRange(-19.f,19.f)+Across*Random.FRandRange(-19.f,19.f)
                    +FVector3f(0,0,Random.FRandRange(-14.f,16.f));
                const float Roll=Random.FRandRange(-.65f,.65f);
                const float Light=Random.FRandRange(.61f,1.f);
                const float Width=Random.FRandRange(Birch?3.f:4.f,Birch?5.5f:7.f);
                const float Length=Random.FRandRange(Birch?7.f:10.f,Birch?14.f:18.f);
                if(!KeepSpray||!KeepFoliagePart(Leaf,Leaves[0],Leaves[LOD])) continue;
                ShrubLeaf(Geometry,Base,Base+Direction*Length,Width*LeafWidth[LOD],Height,Light,Roll,LOD==0&&Leaf%4==0);
            }
        }
    }
}

struct FWoodlandTreeForm {
    const TCHAR* Name;
    float Height;
    float Spread;
    float CrownDepth;
    float Oval;
    float LeafSize;
};

constexpr FWoodlandTreeForm WoodlandForms[] = {
    {TEXT("SM_WoodlandOak"), 368.f, 128.f, .36f, .88f, 1.03f},
    {TEXT("SM_WoodlandLinden"), 425.f, 111.f, .47f, .97f, .92f},
    {TEXT("SM_WoodlandHazel"), 247.f, 114.f, .44f, .83f, .86f},
};

#if WITH_EDITOR
void WoodlandLeaf(FPlantGeometry& Geometry, FVector3f Base, FVector3f Direction, float Length,
    float Width, float Twist, float Height, float Tone, int32 Form, int32 LOD) {
    const FVector3f Along = Direction.GetSafeNormal();
    const FVector3f Across = FVector3f::CrossProduct(FVector3f::UpVector, Along).GetSafeNormal();
    const FVector3f Up = FVector3f::CrossProduct(Along, Across);
    const float Arch = Length * .13f;
    const auto RibPoint = [&](float T) {
        return Base + Along*(Length*T) + Up*(Arch*FMath::Sin(T*PI));
    };
    const auto LeafVertex = [&](float T, float U, float Band) {
        const FVector3f Point = RibPoint(T) + Across*(U*Width) + Up*(Width*(Twist*U - .29f*FMath::Abs(U)));
        const float Slope = Twist - Band*.29f;
        const FVector3f Normal = (Up - Along*(.13f*PI*FMath::Cos(T*PI)) - Across*Slope).GetSafeNormal();
        return Geometry.Vertex(Point, Normal, Point.Z/Height, Tone, 1.f, FVector2f(U*.5f+.5f, T));
    };
    constexpr float Profile[][5] = {
        {.53f,.91f,.78f,1.f,.66f},
        {.90f,1.f,.83f,.61f,.26f},
        {.51f,.88f,1.f,.81f,.43f}
    };
    constexpr float Stations[] = {.14f,.31f,.49f,.67f,.83f};
    const auto Root = LeafVertex(0.f, 0.f, 0.f);
    const auto Tip = LeafVertex(1.f, 0.f, 0.f);
    const auto Ridge = LeafVertex(.48f, 0.f, 0.f);
    TArray<FVertexInstanceID,TInlineAllocator<12>> Outline;
    Outline.Add(Root);
    const int32 Start = LOD==2 ? 1 : 0;
    const int32 Stop = LOD==2 ? 4 : 5;
    const int32 Step = LOD==0 ? 1 : 2;
    for (int32 I = Start; I < Stop; I += Step) {
        Outline.Add(LeafVertex(Stations[I], Profile[Form][I], 1.f));
    }
    Outline.Add(Tip);
    for (int32 I = Start + ((Stop-1-Start)/Step)*Step; I >= Start; I -= Step) {
        Outline.Add(LeafVertex(Stations[I], -Profile[Form][I], -1.f));
    }
    for (int32 I = 0; I < Outline.Num(); ++I) {
        Geometry.Triangle(Outline[I], Outline[(I+1)%Outline.Num()], Ridge);
    }
}

void WoodlandTreeMesh(FMeshDescription& Description, int32 Variant, int32 LOD) {
    const FWoodlandTreeForm& Form = WoodlandForms[Variant];
    FRandomStream Layout(78193 + Variant * 9109);
    FPlantGeometry Geometry(Description);
    const float Height = Form.Height;
    const FVector3f Lean(Layout.FRandRange(-24.f, 24.f), Layout.FRandRange(-20.f, 20.f), 0.f);
    FVector3f Last(0, 0, -12.f);
    for (int32 Segment = 1; Segment <= 5; ++Segment) {
        const float T = Segment / 5.f;
        const FVector3f End = Lean * (T*T) + FVector3f(0, 0, Height * .82f * T);
        const float BaseRadius = Variant == 2 ? 7.f : 12.f;
        TreeStem(Geometry, Last, End, FMath::Lerp(BaseRadius, 1.3f, T-.2f),
            FMath::Lerp(BaseRadius, 1.3f, T), Height, LOD);
        Last = End;
    }

    constexpr int32 Leaves[] = {10, 7, 5};
    constexpr float LeafScale[] = {1.f, 1.045f, 1.09f};
    for (int32 Cluster = 0; Cluster < 23; ++Cluster) {
        const bool Core = Cluster >= 14;
        const float Angle = Cluster * 2.399963f + Layout.FRandRange(-.39f, .39f);
        const FVector3f Along(FMath::Cos(Angle), FMath::Sin(Angle), 0);
        const FVector3f Across(-Along.Y, Along.X, 0);
        const float Reach = Form.Spread * (Core ? Layout.FRandRange(.03f,.56f) : Layout.FRandRange(.55f,1.02f));
        const float Top = Core ? Layout.FRandRange(.77f,.96f) : Layout.FRandRange(.50f,.82f);
        const float Depth = Form.CrownDepth * Height;
        const FVector3f Center = Lean * .66f + FVector3f(Along.X*Reach, Along.Y*Reach*Form.Oval, Height*Top);
        const float LongRadius = Layout.FRandRange(Core?37.f:33.f,Core?65.f:57.f);
        const float ShortRadius = LongRadius * Layout.FRandRange(.62f,.98f);
        const float VerticalRadius = Depth * Layout.FRandRange(.13f,.28f);
        const float Tone = Layout.FRandRange(.71f,.98f);
        const FVector3f Start = Lean * .28f + FVector3f(0,0,Height*(Top-.24f));
        const FVector3f Elbow = FMath::Lerp(Start, Center, .49f) - FVector3f(0,0,Depth*.06f);
        if (!Core) {
            TreeStem(Geometry, Start, Elbow, 3.8f, 1.7f, Height, LOD);
            TreeStem(Geometry, Elbow, Center, 1.7f, .5f, Height, LOD);
        }
        FRandomStream Sprays(Layout.GetUnsignedInt());
        for (int32 Spray = 0; Spray < 17; ++Spray) {
            const FVector3f Offset = FVector3f(Sprays.VRand()) * (FMath::Pow(Sprays.FRand(), 1.f/3.f)*.91f);
            const FVector3f CenterOfSpray = Center + Along*(Offset.X*LongRadius) + Across*(Offset.Y*ShortRadius)
                + FVector3f(0,0,Offset.Z*VerticalRadius-Offset.X*VerticalRadius*.28f);
            const float Bearing = Angle+Sprays.FRandRange(-1.70f,1.70f);
            const FVector3f Shoot(FMath::Cos(Bearing), FMath::Sin(Bearing), Sprays.FRandRange(-.38f,.38f));
            const FVector3f Side(-Shoot.Y, Shoot.X, 0);
            const float ReachOfSpray = Sprays.FRandRange(20.f,42.f);
            const float ShadeOfSpray = Tone * Sprays.FRandRange(.74f,1.08f)
                * FMath::Lerp(.81f,1.04f,Offset.Z*.5f+.5f);
            if (LOD<2 && Spray%3==0) {
                TreeStem(Geometry, FMath::Lerp(CenterOfSpray, Center, .54f), CenterOfSpray+Shoot*12.f,
                    .65f, .18f, Height, 1);
            }
            for (int32 Leaf = 0; Leaf < Leaves[0]; ++Leaf) {
                const float T = Leaf/float(Leaves[0]-1);
                const float Wing = Leaf%2 ? -1.f : 1.f;
                const FVector3f Base = CenterOfSpray + Shoot*((T-.55f)*ReachOfSpray)
                    + Side*Sprays.FRandRange(-6.f,6.f) + FVector3f(0,0,Sprays.FRandRange(-5.f,5.f));
                const float LeafBearing = Bearing + Wing*Sprays.FRandRange(.42f,1.46f);
                const float Length = Sprays.FRandRange(7.5f,17.f) * Form.LeafSize * (1.03f-.16f*T);
                const float Width = Length * Sprays.FRandRange(.26f,.40f);
                const float Twist = Sprays.FRandRange(-.52f,.52f);
                const float Light = ShadeOfSpray * Sprays.FRandRange(.77f,1.10f);
                const FVector3f Direction(FMath::Cos(LeafBearing),FMath::Sin(LeafBearing),
                    Sprays.FRandRange(-.65f,.55f));
                if (!KeepFoliagePart(Leaf, Leaves[0], Leaves[LOD])) continue;
                WoodlandLeaf(Geometry, Base, Direction, Length*LeafScale[LOD],
                    Width*LeafScale[LOD], Twist, Height, Light, Variant, LOD);
            }
        }
    }
}
#endif

UStaticMesh* WoodlandTreeAsset(int32 Variant, UMaterialInterface* Material) {
    const FString Name = WoodlandForms[Variant].Name;
    const FString PackageName = TEXT("/Game/Vegetation/") + Name;
    constexpr float ScreenSizes[] = {1.f, .116f, .052f};
    auto* Mesh = LoadObject<UStaticMesh>(nullptr, *(PackageName + TEXT(".") + Name), nullptr, LOAD_NoWarn);
#if WITH_EDITOR
    if (!Mesh || Mesh->GetMaterial(0) != Material) {
        auto* Package = Mesh ? Mesh->GetOutermost() : CreatePackage(*PackageName);
        if (!Mesh) Mesh = NewObject<UStaticMesh>(Package, *Name, RF_Public | RF_Standalone);
        Mesh->GetStaticMaterials() = {FStaticMaterial(Material)};
        Mesh->bAllowCPUAccess = true;
        Mesh->SetAutoComputeLODScreenSize(false);
        FMeshDescription Near, Play, Far;
        WoodlandTreeMesh(Near, Variant, 0);
        WoodlandTreeMesh(Play, Variant, 1);
        WoodlandTreeMesh(Far, Variant, 2);
        UStaticMesh::FBuildMeshDescriptionsParams Params;
        Params.bFastBuild = true;
        Params.bUseHashAsGuid = true;
        Params.bAllowCpuAccess = true;
        if (!Mesh->BuildFromMeshDescriptions({&Near, &Play, &Far}, Params)) return nullptr;
        for (int32 LOD = 0; LOD < UE_ARRAY_COUNT(ScreenSizes); ++LOD) {
            Mesh->GetSourceModel(LOD).ScreenSize.Default = ScreenSizes[LOD];
            Mesh->GetSourceModel(LOD).BuildSettings.bRecomputeNormals = false;
            Mesh->GetSourceModel(LOD).BuildSettings.bRecomputeTangents = false;
            Mesh->GetSourceModel(LOD).BuildSettings.bGenerateLightmapUVs = false;
        }
        const FString File = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
        FSavePackageArgs Save;
        Save.TopLevelFlags = RF_Public | RF_Standalone;
        if (!UPackage::SavePackage(Package, Mesh, *File, Save)) {
            UE_LOG(LogTemp, Error, TEXT("Could not save woodland mesh %s."), *File);
            return nullptr;
        }
    } else {
        // Use the same mesh build for authored geometry after a reload as on
        // its first run. The asset keeps the source data and material; only
        // the mesh sent to the renderer is rebuilt.
        TArray<const FMeshDescription*> Descriptions;
        for (int32 LOD = 0; LOD < UE_ARRAY_COUNT(ScreenSizes); ++LOD) {
            const FMeshDescription* Description = Mesh->GetMeshDescription(LOD);
            if (!Description || Description->Triangles().Num() == 0) return nullptr;
            Descriptions.Add(Description);
        }
        auto* RenderMesh = NewObject<UStaticMesh>(GetTransientPackage());
        RenderMesh->GetStaticMaterials().Add(FStaticMaterial(Material));
        UStaticMesh::FBuildMeshDescriptionsParams Params;
        Params.bFastBuild = true;
        Params.bCommitMeshDescription = false;
        Params.bMarkPackageDirty = false;
        Params.bAllowCpuAccess = true;
        if (!RenderMesh->BuildFromMeshDescriptions(Descriptions, Params)) return nullptr;
        Mesh = RenderMesh;
    }
#endif
    if (!Mesh || !Mesh->GetRenderData() || Mesh->GetNumLODs() != UE_ARRAY_COUNT(ScreenSizes)) return nullptr;
    for (int32 LOD = 0; LOD < UE_ARRAY_COUNT(ScreenSizes); ++LOD) {
        Mesh->GetRenderData()->ScreenSize[LOD].Default = ScreenSizes[LOD];
    }
    IncludeFoliageLODBounds(Mesh);
    return Mesh;
}

void ShrubMesh(FPlantGeometry& Geometry, FRandomStream& Random, uint8 Plant, int32 LOD) {
    const bool Sprawling = Plant == SpreadingShrub;
    const bool Layered = Plant == LayeredShrub;
    const bool Flowering=Plant==FloweringShrub,Compact=Plant==RoundShrub;
    const float PlantHeight = Sprawling ? 34.f : Layered ? 49.f : Compact ? 43.f : Flowering ? 58.f : 65.f;
    const float WidthScale = Compact ? .92f : Sprawling ? .57f : Layered ? .74f : .68f;
    const float Lean = Sprawling ? 15.f : Layered ? 9.f : 13.f;
    const int32 BranchCount = Compact ? 11 : Flowering ? 10 : Sprawling ? 7 : Layered ? 8 : 7;
    constexpr int32 Sprays[]={6,5,4},Leaves[]={5,5,4};
    constexpr float LeafWidths[]={1.f,1.08f,1.19f};

    for (int32 Branch = 0; Branch < BranchCount; ++Branch) {
        // Each branch keeps its main curve across LOD swaps.
        FRandomStream BranchRandom(Random.GetUnsignedInt());
        const float Angle = Branch * 2.399963f + BranchRandom.FRandRange(-.47f, .47f);
        const FVector3f Along(FMath::Cos(Angle), FMath::Sin(Angle) * WidthScale, 0);
        const FVector3f Cross(-FMath::Sin(Angle), FMath::Cos(Angle), 0);
        const float Reach = BranchRandom.FRandRange(27.f, Sprawling ? 52.f : 42.f);
        const float Rise = PlantHeight * BranchRandom.FRandRange(.48f, .92f);
        const float Sweep = BranchRandom.FRandRange(-13.f, 13.f);
        const float Tone = BranchRandom.FRandRange(.62f, .96f);
        const auto BranchAt = [&](float T) {
            const float Height = Rise * (T * (1.83f - .83f * T));
            return Along * (Reach * T) + Cross * (Sweep * T * T) + FVector3f(Lean * T, 0, Height - 2);
        };

        FVector3f Previous = BranchAt(0);
        for (int32 Spray = 0; Spray < Sprays[0]; ++Spray) {
            const bool HasBloom=Flowering&&Spray>1;
            const bool KeepSpray=HasBloom||KeepFoliagePart(Spray,Sprays[0],Sprays[LOD]);
            const float T = FMath::Lerp(.25f, .95f, (Spray + BranchRandom.FRandRange(.22f, .79f)) / Sprays[0]);
            const FVector3f Joint = BranchAt(T);
            const float Side = (Branch + Spray) % 2 ? -1.f : 1.f;
            const FVector3f Shoot = (Cross * (Side * BranchRandom.FRandRange(.56f, .99f)) + Along * .68f).GetSafeNormal();
            const FVector3f Lateral(-Shoot.Y, Shoot.X, 0);
            const FVector3f Fork = Joint + Shoot * BranchRandom.FRandRange(5.f, 14.f)
                + FVector3f(0, 0, BranchRandom.FRandRange(-4.f, 7.f));
            if (KeepSpray) {
                ShrubTwig(Geometry, Previous, Joint, FMath::Lerp(1.53f, .45f, T), PlantHeight);
                Previous = Joint;
            }
            if (LOD == 0) {
                ShrubTwig(Geometry, Joint, Fork, .67f, PlantHeight);
            }
            for (int32 Leaf = 0; Leaf < Leaves[0]; ++Leaf) {
                const float Fan = BranchRandom.FRandRange(-1.30f, 1.30f);
                const float Length = BranchRandom.FRandRange(10.f, 20.f);
                const float Width = BranchRandom.FRandRange(3.1f, 5.8f);
                const FVector3f Root = FMath::Lerp(Joint, Fork, BranchRandom.FRandRange(.28f, 1.f))
                    + Lateral * BranchRandom.FRandRange(-4.f, 4.f)
                    + FVector3f(0, 0, BranchRandom.FRandRange(-5.f, 5.f));
                const FVector3f Tip = Root + (Shoot * FMath::Cos(Fan) + Lateral * FMath::Sin(Fan)) * Length
                    + FVector3f(0, 0, BranchRandom.FRandRange(-6.f, 6.f));
                const bool Folded = LOD == 0 && (Leaf == 0 || Leaf == 2);
                const float Twist=BranchRandom.FRandRange(-.64f,.64f);
                const float Light=Tone*BranchRandom.FRandRange(.78f,1.04f);
                if(KeepSpray&&((HasBloom&&Leaf==0)||KeepFoliagePart(Leaf,Leaves[0],Leaves[LOD])))
                    ShrubLeaf(Geometry,Root,Tip,Width*LeafWidths[LOD],PlantHeight,Light,Twist,Folded);
                if(HasBloom&&Leaf==0) Flower(Geometry,Tip+FVector3f(0,0,2),2.f,PlantHeight,.45f);
            }
        }
    }
}
void PlantMesh(FMeshDescription& Description, uint8 Plant, int32 LOD) {
    FPlantGeometry Geometry(Description);
    FRandomStream Random(3713 + Plant * 719);
    if (Plant == Wildflower) WildflowerMesh(Geometry,Random,LOD);
    else if (Plant == Clover) CloverMesh(Geometry, Random, LOD);
    else if (Plant == MeadowForbs) ForbMesh(Geometry, Random, LOD);
    else if (Plant < SpreadingShrub) {
        GrassMesh(Geometry, Random, Plant, LOD);
        if(Plant == SeedGrass) SeedHeads(Geometry, Random, LOD);
    } else ShrubMesh(Geometry, Random, Plant, LOD);
}

// Closed, fractured silhouettes: flat slabs, upright chunks and low boulders.
// Each variant has different rings, lean and fracture heights, not just scale.
void MeadowStoneMesh(FMeshDescription& Description,int32 Variant) {
    FPlantGeometry Geometry(Description);
    FRandomStream Random(52771+Variant*1301);
    constexpr int32 Sides=12,Rings=5;
    FVector3f Points[Rings][Sides];
    const float Radii[]={.60f,.96f,1.f,.79f,.38f},Heights[]={-.62f,-.28f,.05f,.48f,.78f};
    const float Lean=Random.FRandRange(-.26f,.28f);
    for(int32 I=0;I<Sides;++I) {
        const float Angle=I*2*PI/Sides+Random.FRandRange(-.16f,.16f);
        const float Radius=Random.FRandRange(.77f,1.12f);
        for(int32 Ring=0;Ring<Rings;++Ring) {
            const float Z=Heights[Ring]+Random.FRandRange(-.14f,.14f);
            const float Cut=(Variant%3==0&&I<3&&Ring>1)?.73f:1.f;
            Points[Ring][I]=FVector3f(FMath::Cos(Angle)*Radius*Radii[Ring]*Cut+Lean*Z,
                FMath::Sin(Angle)*Radius*Radii[Ring]-.13f*Z,Z);
        }
    }
    auto Face=[&](FVector3f A,FVector3f B,FVector3f C) {
        const FVector3f Normal=FVector3f::CrossProduct(B-A,C-A).GetSafeNormal();
        auto Vertex=[&](FVector3f P) {
            const FVector3f Rounded=FVector3f(P.X,P.Y,P.Z*1.25f).GetSafeNormal();
            return Geometry.Vertex(P,FMath::Lerp(Normal,Rounded,.24f).GetSafeNormal(),0,1,0);
        };
        Geometry.Triangle(Vertex(A),Vertex(B),Vertex(C));
    };
    for(int32 I=0;I<Sides;++I) {
        const int32 Next=(I+1)%Sides;
        for(int32 Ring=0;Ring<Rings-1;++Ring) {
            Face(Points[Ring][I],Points[Ring][Next],Points[Ring+1][I]);
            Face(Points[Ring][Next],Points[Ring+1][Next],Points[Ring+1][I]);
        }
        Face(Points[Rings-1][I],Points[Rings-1][Next],FVector3f(Lean*.5f,-.07f,.83f));
        Face(Points[0][Next],Points[0][I],FVector3f(0,0,-.67f));
    }
}


}

void ASiegeGameMode::PrepareGroundCover() {
    struct FCandidate { int32 Cell; float Density; uint8 Plant; };
    TMap<FIntPoint,TArray<FCandidate>> Regions;
    GroundCoverCells.Init(Bare, VegetationColumns * VegetationRows);
    ExtendedGroundBiomes.Reset();
    GroundBiomes.SetNumUninitialized(CachedCoverColumns * CachedCoverRows);
    ParallelFor(CachedCoverRows, [](int32 Row) {
        for (int32 Col = 0; Col < CachedCoverColumns; ++Col) {
            GroundBiomes[Row * CachedCoverColumns + Col] =
                BiomeBlendAt(CoverCellCenter(Col - CoverPadding, Row - CoverPadding));
        }
    });
    const TArray<FTerraceStone> Rocks = TerraceStones(Pads);
    for (int32 Cell = 0; Cell < GroundCoverCells.Num(); ++Cell) {
        const FVector2f At = PlantPosition(Cell);
        if (Rocks.ContainsByPredicate([&](const FTerraceStone& Rock) {
            return FVector2f::DistSquared(Rock.Position, At) < FMath::Square(float(Rock.HalfSize.X) + 24.f);
        })) continue;

        const float CliffOffset = FMath::Abs(At.Y) - Edge(At.X, At.Y > 0 ? 1 : -1);
        const EMeadowBiome Biome = BiomeAt(At);
        const float FineGrowth = Fields(At, 280.f, FVector2D(-66.2, 24.9));
        FRandomStream Species(32719 + Cell * 733);
        const float Choice = Species.FRand();
        // The 60% coverage belongs to GRASS. Large shrubs are placed separately
        // with actual spacing, rather than replacing a quarter of all cells.
        uint8 Plant=MeadowTurf;
        if(HighlandFootprint(At,80.f)) {
            const bool RealGrassPatch=RealGrassPatchAt(At);
            Plant=RealGrassPatch?MeadowTurf:ShaderMeadow;
            if(RealGrassPatch&&FineGrowth>.16f&&Choice<.30f) Plant=FineGrowth>.32f?SeedGrass:Fescue;
            else if(RealGrassPatch&&Choice>.78f) Plant=ShortGrass;
        }
        if (!HighlandFootprint(At,PlantRadius(Plant))||!CanGrowAt(At, PlantRadius(Plant))) continue;
        const float Density = .73f * Fields(At, 705.f, FVector2D(29.1, -20.2))
            + .20f * Fields(At, 265.f, FVector2D(-21.4, 36.7))
            + .07f * Fields(At, 126.f, FVector2D(9.8, 87.4))
            + (CliffOffset > -165 && CliffOffset < 60 ? .045f : 0.f);
        // Select within each 3.6m square, rather than globally ranking a whole
        // mountain. Every green slope and summit receives its own 60% cover.
        const FIntPoint Region((Cell%VegetationColumns)/6,(Cell/VegetationColumns)/6);
        Regions.FindOrAdd(Region).Add({Cell,Density*.35f+Species.FRand()*.65f,Plant});
    }

    int32 Total=0, Planted=0;
    int32 BiomeSizes[BiomeCount] = {};
    for(auto& Entry:Regions) {
            TArray<FCandidate>& Region = Entry.Value;
            Region.Sort([](const auto& A, const auto& B) { return A.Density > B.Density; });
            const int32 Count = FMath::RoundToInt(Region.Num() * .60f);
            for (int32 I = 0; I < Count; ++I) {
                const uint8 Biome=BiomeAt(PlantPosition(Region[I].Cell));
                GroundCoverCells[Region[I].Cell] = (Biome << PlantBits) | Region[I].Plant;
                ++BiomeSizes[Biome];
            }
            Total += Region.Num();
            Planted += Count;
    }
    EligibleCoverCells=Total;DenseCoverCells=Planted;
    UE_LOG(LogTemp, Display, TEXT("Ground cover design: %d of %d grass cells, meadow %d, dry meadow %d, scrub %d."),
        Planted, Total, BiomeSizes[FreshMeadow], BiomeSizes[DryMeadow], BiomeSizes[Scrub]);
}

bool ASiegeGameMode::CanGrowAt(FVector2f At, float Radius, float HighlandSlopeLimit) const {
    if (FMath::Abs(At.Y-RoadCenter(At.X)) < 205.f+Radius ||
        (At.X > 4380-Radius && FMath::Abs(At.Y) < 340+Radius)) return false;
    if (Pads.ContainsByPredicate([&](const FSiegePad& Pad) {
        return FMath::Abs(At.X-Pad.Position.X) < 109.f+Radius &&
            FMath::Abs(At.Y-Pad.Position.Y) < 109.f+Radius;
    })) return false;
    const float CliffOffset=FMath::Abs(At.Y)-Edge(At.X,At.Y>0?1:-1);
    const float DX=Height(At.X-20,At.Y)-Height(At.X+20,At.Y);
    const float DY=Height(At.X,At.Y-20)-Height(At.X,At.Y+20);
    const float Limit=CliffOffset>55&&CliffOffset<475?10.f:HighlandSlopeLimit;
    if(DX*DX+DY*DY>Limit*Limit) return false;
    if(Radius<=0) return GroundCoverAt(At.X,At.Y).A<.28f;
    // The terrain's existing painted mask is authoritative. Test the entire
    // footprint for every species, including ordinary flat grass blades.
    for(int32 Y=-4;Y<=4;++Y) for(int32 X=-4;X<=4;++X) {
        if(X*X+Y*Y>17) continue;
        const FVector2f Sample=At+FVector2f(X,Y)*(Radius/4.f);
        if(GroundCoverAt(Sample.X,Sample.Y).A>=.28f) return false;
    }
    return true;
}

FLinearColor ASiegeGameMode::GroundCoverAt(float X, float Y) const {
    const float U = (X - CoverMinX) / CoverCell - .5f;
    const float V = (Y - CoverMinY) / CoverCell - .5f;
    const int32 Col = FMath::FloorToInt(U), Row = FMath::FloorToInt(V);
    const auto At = [&](int32 CX, int32 CY) {
        // Continue the exact same field outside the vegetation grid. A zero
        // mask here would expose a rectangular seam at maximum camera zoom.
        const int32 CachedCol = CX + CoverPadding, CachedRow = CY + CoverPadding;
        if (CachedCol >= 0 && CachedRow >= 0 && CachedCol < CachedCoverColumns && CachedRow < CachedCoverRows) {
            return GroundBiomes[CachedRow * CachedCoverColumns + CachedCol];
        }
        // Only the game thread uses the cache for the distant background.
        if (!IsInGameThread()) return BiomeBlendAt(CoverCellCenter(CX, CY));
        const FIntPoint Key(CX, CY);
        if (const FLinearColor* Existing = ExtendedGroundBiomes.Find(Key)) return *Existing;
        const FLinearColor Blend = BiomeBlendAt(CoverCellCenter(CX, CY));
        ExtendedGroundBiomes.Add(Key, Blend);
        return Blend;
    };
    // Bilinear on the CPU, then baked into the terrain's existing vertex
    // color stream. There is no mask texture to sample during rendering.
    FLinearColor Cover = FMath::Lerp(FMath::Lerp(At(Col, Row), At(Col + 1, Row), U - Col),
                                    FMath::Lerp(At(Col, Row + 1), At(Col + 1, Row + 1), U - Col), V - Row);
    Cover.A = SandCoverageAt(X, Y, Cover);
    return Cover;
}

void ASiegeGameMode::RenderMeadowPlants(TArray<FTransform>* Plants,TArray<float>* PlantShade) {
    auto* LawnMaterial = UMaterialInstanceDynamic::Create(CoverGrassMaterial->Parent,this);
    LawnMaterial->CopyInterpParameters(CoverGrassMaterial);
    LawnMaterial->SetScalarParameterValue(TEXT("Tree"), -5.f);
    Resources.Add(LawnMaterial);
    for (uint8 Plant = ShortGrass; Plant < PlantCount; ++Plant) {
        if(Plant==ShaderMeadow||Plants[Plant].IsEmpty()) continue;
        FMeshDescription Near, Play, Far;
        PlantMesh(Near, Plant, 0);
        PlantMesh(Play, Plant, 1);
        PlantMesh(Far, Plant, 2);
        auto* Mesh = NewObject<UStaticMesh>(this);
        Resources.Add(Mesh);
        auto* Material = Plant < SpreadingShrub ? CoverGrassMaterial.Get() : CoverShrubMaterial.Get();
        const bool Lawn = Plant==ShortGrass||Plant==Fescue||Plant==DryGrass||Plant==MeadowTurf;
        if (Lawn) {
            Material = LawnMaterial;
        } else if(Plant==SpreadingShrub||Plant==RoundShrub||Plant==FloweringShrub||Plant==MeadowForbs) {
            auto* SpeciesMaterial=UMaterialInstanceDynamic::Create(Material->Parent,this);
            SpeciesMaterial->CopyInterpParameters(Material);
            SpeciesMaterial->SetScalarParameterValue(TEXT("Tree"),Plant==SpreadingShrub?-1.f:Plant==RoundShrub?-2.f:Plant==FloweringShrub?-3.f:-4.f);
            Resources.Add(SpeciesMaterial);Material=SpeciesMaterial;
        }
        Mesh->GetStaticMaterials().Add(FStaticMaterial(Material));
        UStaticMesh::FBuildMeshDescriptionsParams Params;
        Params.bFastBuild = true;
        Params.bBuildSimpleCollision = false;
        Params.bAllowCpuAccess = true;
        if (!Mesh->BuildFromMeshDescriptions({&Near, &Play, &Far}, Params)) continue;
        IncludeFoliageLODBounds(Mesh);
        Mesh->GetRenderData()->ScreenSize[0].Default = 1.f;
        Mesh->GetRenderData()->ScreenSize[1].Default = Plant==MeadowTurf ? .076f : .043f;
        Mesh->GetRenderData()->ScreenSize[2].Default = Plant==MeadowTurf ? .034f : .019f;

        // Summer Pass mixes very different plant sizes in each accent batch.
        // HISM can drop a LOD at the cluster level while an instance still needs
        // it for its dither transition. Select the LOD on the GPU per instance.
        const bool UseInstanceLOD = IsPassMission() && !Lawn;
        auto* Batch = UseInstanceLOD ? NewObject<UInstancedStaticMeshComponent>(this)
            : NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
        auto* Hierarchical = Cast<UHierarchicalInstancedStaticMeshComponent>(Batch);
        Batch->ComponentTags.Add(TEXT("MeadowPlant"));
        Batch->SetStaticMesh(Mesh);
        Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Batch->SetCanEverAffectNavigation(false);
        Batch->SetCastShadow(!Lawn);
        Batch->SetReceivesDecals(false);
        Batch->NumCustomDataFloats = 1;
        Batch->SetWorldPositionOffsetDisableDistance(8200);
        if (Hierarchical) Hierarchical->bAutoRebuildTreeOnInstanceChanges = false;
        Batch->RegisterComponent();
        Batch->AddInstances(Plants[Plant], false, true, false);
        for (int32 I = 0; I < Plants[Plant].Num(); ++I) {
            Batch->SetCustomDataValue(I, 0, PlantShade[Plant][I], false);
        }
        if (Hierarchical) Hierarchical->BuildTreeIfOutdated(false, true);
        Batch->MarkRenderStateDirty();
        UE_LOG(LogTemp, Display, TEXT("Ground cover plant %d: %d instances, %d/%d/%d triangles per mesh LOD."),
            Plant, Plants[Plant].Num(), Near.Triangles().Num(), Play.Triangles().Num(), Far.Triangles().Num());
    }
}

void ASiegeGameMode::CreateSummerVegetation() {
    TArray<FTransform> Plants[PlantCount];
    TArray<float> Shades[PlantCount];
    FRandomStream Random(115231);
    auto ClearOfPads=[&](FVector2f Site,float PadRadius) {
        return !Pads.ContainsByPredicate([&](const FSiegePad& Pad) {
            return FVector2f::DistSquared(Site,FVector2f(Pad.Position.X,Pad.Position.Y))<FMath::Square(PadRadius);
        });
    };
    auto Clear=[&](FVector2f Site,float PadRadius) {
        const FVector2D Point(Site);
        return ClearOfPads(Site,PadRadius)&&
            !SummerRockFootprints.ContainsByPredicate([&](const FBox2D& Box){return Box.IsInside(Point);});
    };
    const FVegetationPatch RoadsideMeadows[] = {
        {{1600,2050},{610,360},-.16f}, {{3540,1695},{590,255},-.18f}
    };
    constexpr float Shift=SummerRoadWidening;
    // SummerGroundHeight ends the roadside bank at 985 cm, with two noise offsets.
    constexpr float RoadBankTop=Shift+985.f+47.f+20.f;
    auto GroundSlope=[&](FVector2f At) {
        constexpr float Sample=35.f;
        const FVector2f Rise(Height(At.X+Sample,At.Y)-Height(At.X-Sample,At.Y),
            Height(At.X,At.Y+Sample)-Height(At.X,At.Y-Sample));
        return Rise.Size()/(2.f*Sample);
    };
    auto SteepFootprint=[&](FVector2f At,float Radius) {
        const float Ground=Height(At.X,At.Y);
        const float MaxRise=.28f*Radius;
        return FMath::Abs(Height(At.X-Radius,At.Y)-Ground)>MaxRise||
            FMath::Abs(Height(At.X+Radius,At.Y)-Ground)>MaxRise||
            FMath::Abs(Height(At.X,At.Y-Radius)-Ground)>MaxRise||
            FMath::Abs(Height(At.X,At.Y+Radius)-Ground)>MaxRise;
    };
    auto OverlapsRoadBank=[&](FVector2f At,float Radius) {
        const float NearEdge=FMath::Abs(At.Y-RoadCenter(At.X))-Radius;
        return NearEdge<RoadBankTop||
            (NearEdge<RoadBankTop+410.f&&SteepFootprint(At,Radius));
    };

    struct FGroundCoverPlacement {
        FVector2f Origin;
        FRotator Rotation;
        float Scale, Shade, PadClearance;
        uint8 Species;
    };
    TArray<FGroundCoverPlacement> BankPlants;
    TSet<FIntPoint> PlantedCells;
    auto PlantCell=[](FVector2f At) {
        constexpr float Spacing=53.f;
        return FIntPoint(FMath::FloorToInt(At.X/Spacing),FMath::FloorToInt(At.Y/Spacing));
    };
    auto PlacePlant=[&](const FGroundCoverPlacement& Plant,FVector2f At) {
        uint8 Species=Plant.Species;
        if(Species==Wildflower||Species==Clover) {
            const float Slope=FMath::SmoothStep(.13f,.43f,GroundSlope(At));
            const float Meadow=FMath::Max(VegetationPatchWeight(At,RoadsideMeadows[0]),
                VegetationPatchWeight(At,RoadsideMeadows[1]));
            const uint32 Seed=HashCombineFast(GetTypeHash(At.X),GetTypeHash(At.Y));
            if(FRandomStream(static_cast<int32>(Seed)).FRand()<FMath::Max(.34f*Slope,.60f*Meadow))
                Species=MeadowTurf;
        }
        Plants[Species].Emplace(Plant.Rotation,WorldAt(At.X,At.Y,-2),FVector(Plant.Scale));
        Shades[Species].Add(Plant.Shade);
        PlantedCells.Add(PlantCell(At));
    };
    auto AddPlant=[&](uint8 Species,FVector2f At,float Scale,float PadClearance) {
        const FGroundCoverPlacement Plant{At,FRotator(0,Random.FRandRange(0.f,360.f),0),
            Scale,Random.FRandRange(.04f,.59f),PadClearance,Species};
        if(OverlapsRoadBank(At,PlantRadius(Species)*Scale)) BankPlants.Add(Plant);
        else PlacePlant(Plant,At);
    };
    const float MeadowExtent=3680.f+Shift;
    for(float X=-1430.f;X<7650.f;X+=62.f)for(float Y=-MeadowExtent;Y<MeadowExtent;Y+=62.f) {
        const FVector2f At(X+Random.FRandRange(-25.f,25.f),Y+Random.FRandRange(-25.f,25.f));
        const float Across=FMath::Abs(At.Y-RoadCenter(At.X));
        const float Patch=Fields(At,310.f,FVector2D(63.3,14.4));
        if(Across<SummerAsphaltHalfWidth+92.f+48.f*Patch||Random.FRand()>FMath::Clamp(.59f+.91f*Patch,.09f,.89f)||!Clear(At,122.f))continue;
        const float Form=Random.FRand();
        const bool Ridge=Across>1420.f+Shift;
        const uint8 Species=Form<.048f&&Ridge?LayeredShrub:Form<.095f&&Ridge?SpreadingShrub:
            Form<.133f&&Patch>.06f?Wildflower:Form<.23f?MeadowForbs:Form<.36f?Fescue:MeadowTurf;
        const float Scale=Species>=SpreadingShrub?Random.FRandRange(.65f,1.52f):Random.FRandRange(.61f,1.17f);
        AddPlant(Species,At,Scale,122.f);
    }
    // Preserve the varied clumps along the road above the bare banks.
    for(const FVector2f Site:{FVector2f(535,754),FVector2f(1530,-860),FVector2f(2900,845),
            FVector2f(3850,-760),FVector2f(4860,855),FVector2f(5610,-785)}) {
        for(int32 I=0;I<70;++I) {
            const float X=Site.X+Random.FRandRange(-180.f,180.f);
            const FVector2f At(X,RoadCenter(X)+Site.Y+FMath::Sign(Site.Y)*Shift+Random.FRandRange(-70.f,108.f));
            if(FMath::Abs(At.Y-RoadCenter(X))<SummerAsphaltHalfWidth+75.f||!Clear(At,130.f))continue;
            AddPlant(I%5==0?Wildflower:I%4==0?Clover:MeadowTurf,At,Random.FRandRange(.65f,1.03f),130.f);
        }
    }
    struct FPlacedShrub { FVector2f At; uint8 Species; float Yaw,Scale; };
    const FPlacedShrub FoothillShrubs[] = {
        {{-2650,1970},SpreadingShrub, 37,.80f}, {{-2520,2130},LayeredShrub,112,.93f},
        {{-2140,2205},SpreadingShrub,177,.73f}, {{-2100,2310},LayeredShrub, 69,.95f},
        {{-1870,2665},SpreadingShrub, 39,1.1f}, {{-2680,2780},LayeredShrub,135,.79f},
        {{-2850,2970},SpreadingShrub,212,.97f}, {{-2660,3155},LayeredShrub, 81,.67f},
        {{-2295,2995},SpreadingShrub, 37,.91f}, {{-1970,3400},LayeredShrub,193,.87f},
        {{-2520,3910},LayeredShrub,131,.99f}, {{-2240,4080},SpreadingShrub,277,.74f},
        {{-1930,3710},SpreadingShrub,247,.76f}, {{-1805,3870},LayeredShrub, 14,.82f}
    };
    for(const FPlacedShrub& Site:FoothillShrubs) {
        if(!Clear(Site.At,122.f))continue;
        Plants[Site.Species].Emplace(FRotator(0,Site.Yaw,0),WorldAt(Site.At.X,Site.At.Y,-2),FVector(Site.Scale));
        Shades[Site.Species].Add(.30f);
        PlantedCells.Add(PlantCell(Site.At));
    }

    FRandomStream Relocation(631829);
    int32 Relocated=0;
    for(const FGroundCoverPlacement& Plant:BankPlants) {
        const float Across=Plant.Origin.Y-RoadCenter(Plant.Origin.X);
        const float Side=FMath::Sign(Across);
        const float Radius=PlantRadius(Plant.Species)*Plant.Scale;
        const float Start=FMath::Max(RoadBankTop+Radius,FMath::Abs(Across));
        // Meadow patches approach the bank in some places and recede towards
        // the woods in others. Scatter individual plants around those depths.
        const float PatchDepth=FMath::SmoothStep(-.47f,.46f,
            Fields(Plant.Origin,470.f,FVector2D(59.3,18.1)));
        const float PreferredDepth=FMath::Max(20.f,
            FMath::Lerp(70.f,575.f,PatchDepth)+static_cast<float>(Relocation.FRandRange(-130.f,175.f)));
        for(int32 Attempt=0;Attempt<90;++Attempt) {
            // Look farther along the bank if cliffs interrupt the nearest meadow.
            const float AlongReach=86.f+Attempt*9.f;
            const float X=Plant.Origin.X+Relocation.FRandRange(-AlongReach,AlongReach);
            const float Spread=72.f+FMath::Min(Attempt,60)*8.f;
            const float Depth=Relocation.FRandRange(FMath::Max(12.f,PreferredDepth-Spread),PreferredDepth+Spread);
            const FVector2f At(X,RoadCenter(X)+Side*(Start+Depth));
            if(Attempt<42&&Fields(At,225.f,FVector2D(31.8,42.6))<-.16f)continue;
            if(PlantedCells.Contains(PlantCell(At))||!Clear(At,Plant.PadClearance)||SteepFootprint(At,Radius))continue;
            PlacePlant(Plant,At);
            ++Relocated;
            break;
        }
    }
    UE_LOG(LogTemp,Display,TEXT("Summer Pass roadside ground cover: moved %d of %d plants onto nearby gentle ground."),
        Relocated,BankPlants.Num());

    // Three small groups on the eastern apron leave grass visible between
    // individual flowers and shrubs and above the bare road bank.
    const FPlacedShrub ApronPlants[] = {
        {{8355,-2605},MeadowTurf,17,.83f}, {{8420,-2633},Fescue,124,.77f},
        {{8452,-2580},MeadowTurf,78,.75f}, {{8376,-2567},Wildflower,111,.76f},
        {{8437,-2568},SpreadingShrub,199,.69f}, {{8488,-2610},MeadowForbs,51,.67f},
        {{8609,-2072},MeadowTurf,34,.86f}, {{8655,-2010},RoundShrub,73,.71f},
        {{8624,-1962},Fescue,158,.74f}, {{8685,-2062},Wildflower,232,.72f},
        {{8701,-1981},MeadowTurf,65,.82f}, {{8663,-1930},Clover,150,.74f},
        {{9009,-2979},MeadowTurf,56,.82f}, {{9046,-2935},MeadowForbs,156,.72f},
        {{8994,-2908},LayeredShrub,84,.72f}, {{9054,-2885},Wildflower,219,.75f},
        {{9090,-2934},Fescue,92,.79f}, {{9022,-2860},MeadowTurf,239,.73f}
    };
    for(const FPlacedShrub& Site:ApronPlants) {
        if(!Clear(Site.At,122.f)||OverlapsRoadBank(Site.At,PlantRadius(Site.Species)*Site.Scale))continue;
        const FRotator Rotation(0,Site.Yaw,0);
        PlacePlant({Site.At,Rotation,Site.Scale,.38f,122.f,Site.Species},Site.At);
    }

    // Flowering glades fill the open ground between the rock shelves and groves.
    const FVegetationPatch FoothillLawns[] = {
        {{-3190,-2330},{995,475},-.11f}, {{-2230,-2640},{685,565},.24f},
        {{-3500,-3400},{620,590},.12f}, {{-4210,-2550},{675,620},.15f},
        {{-3980,-3980},{710,610},-.17f},
        {{8150,-2520},{850,630},-.18f}, {{9220,-2630},{1120,630},.17f},
        {{9750,-3500},{735,720},.33f}, {{10430,-2770},{640,730},.19f},
        {{10350,-4245},{735,683},-.21f},
        {{-5180,-3170},{890,680},-.21f}, {{-3680,-4910},{1100,850},.22f},
        {{-490,-4750},{1110,820},-.18f}, {{2550,-5680},{1220,930},.24f},
        {{5600,-5340},{1120,920},-.15f}, {{7850,-5380},{1230,870},.28f},
        {{11180,-3510},{1070,920},.18f}, {{10080,-5330},{1050,930},-.29f},
        {{-4400,2395},{1040,480},.20f}, {{-4410,4020},{1160,880},-.28f},
        {{-2060,4640},{1160,825},.25f}, {{1110,3650},{940,830},.21f},
        {{2170,4710},{1120,850},-.23f}, {{5330,5140},{1000,910},.35f},
        {{6410,4470},{1230,910},-.24f}, {{7760,2310},{1080,430},.18f},
        {{9130,2360},{1260,485},.23f}, {{10080,2910},{1040,785},.26f},
        {{11350,3800},{1100,940},-.18f}, {{9490,5100},{1340,1000},-.27f},
        {{7420,5610},{1130,890},.25f}
    };
    FRandomStream LawnRandom(451923);
    for(const FVegetationPatch& Lawn:FoothillLawns) {
        constexpr float Step=61.f;
        for(float DX=-Lawn.Extent.X;DX<=Lawn.Extent.X;DX+=Step) {
            for(float DY=-Lawn.Extent.Y;DY<=Lawn.Extent.Y;DY+=Step) {
                const FVector2f At=Lawn.Center+FVector2f(DX+LawnRandom.FRandRange(-23.f,23.f),
                    DY+Lawn.Slant*DX+LawnRandom.FRandRange(-23.f,23.f));
                const float Density=VegetationPatchWeight(At,Lawn);
                if(Density<.12f||LawnRandom.FRand()>.26f+.62f*Density||
                    PlantedCells.Contains(PlantCell(At))||!Clear(At,130.f))continue;
                const float Bloom=FMath::SmoothStep(-.24f,.27f,Fields(At,270.f,FVector2D(19,63)))*Density;
                const float Form=LawnRandom.FRand();
                const uint8 Species=Form<.06f+Bloom*.17f?Wildflower:Form<.13f+Bloom*.24f?Clover:
                    Form<.27f?MeadowForbs:Form<.40f?Fescue:MeadowTurf;
                const float Scale=LawnRandom.FRandRange(.65f,1.10f);
                const float Radius=PlantRadius(Species)*Scale;
                if(FMath::Abs(At.Y-RoadCenter(At.X))-Radius<RoadBankTop||SteepFootprint(At,Radius))continue;
                PlacePlant({At,FRotator(0,LawnRandom.FRandRange(0.f,360.f),0),
                    Scale,static_cast<float>(LawnRandom.FRandRange(.04f,.59f)),130.f,Species},At);
            }
        }
    }

    // Pick out three small flower groups on the southeast roadside glade.
    const FPlacedShrub GladeFlowers[] = {
        {{8336,1981},Wildflower, 18,1.06f}, {{8386,2009},Clover,   99,.95f},
        {{8419,1969},Wildflower,125,1.14f}, {{8458,2015},Wildflower,216,.94f},
        {{8680,2017},Wildflower, 51,1.10f}, {{8725,1997},Clover,  153,1.02f},
        {{8765,2045},Wildflower,197,1.08f}, {{8739,2098},Wildflower,264,.96f},
        {{8988,2085},Clover,     33,.97f},  {{9029,2142},Wildflower,91,1.16f},
        {{9062,2089},Wildflower,172,1.02f}, {{9090,2170},Clover,  247,1.04f}
    };
    for(const FPlacedShrub& Site:GladeFlowers) {
        const float Radius=PlantRadius(Site.Species)*Site.Scale;
        if(!Clear(Site.At,130.f)||OverlapsRoadBank(Site.At,Radius)||SteepFootprint(Site.At,Radius))continue;
        Plants[Site.Species].Emplace(FRotator(0,Site.Yaw,0),WorldAt(Site.At.X,Site.At.Y,-2),FVector(Site.Scale));
        Shades[Site.Species].Add(.31f);
    }

    // Break up the band of flowers between the guardrail and the east terrace.
    const FBox2D VergeBounds({3320,1750},{6070,2600});
    const FVegetationPatch VergePatches[] = {
        {{3430,2100},{185,126},.45f}, {{3770,1968},{150,92},-.12f},
        {{4175,2350},{205,196},.41f}, {{4530,2160},{125,140},-.50f},
        {{4920,2400},{228,178},.33f}, {{5270,1985},{145,105},-.65f},
        {{5640,2280},{250,145},.22f}
    };
    FRandomStream VergeRandom(683209);
    TSet<FIntPoint> VergeCells;
    int32 VergeMoved=0,VergeCount=0;
    for(uint8 Species:{Wildflower,Clover,MeadowForbs}) {
        for(FTransform& Plant:Plants[Species]) {
            const FVector& Origin=Plant.GetLocation();
            if(!VergeBounds.IsInside(FVector2D(Origin.X,Origin.Y)))continue;
            ++VergeCount;
            const float Radius=PlantRadius(Species)*Plant.GetScale3D().X;
            for(int32 Attempt=0;Attempt<48;++Attempt) {
                const FVegetationPatch& Patch=VergePatches[VergeRandom.RandRange(0,UE_ARRAY_COUNT(VergePatches)-1)];
                const float Angle=VergeRandom.FRandRange(0.f,2.f*PI);
                const float ScatterRadius=FMath::Sqrt(VergeRandom.FRand());
                const float X=FMath::Cos(Angle)*Patch.Extent.X*ScatterRadius;
                const float Y=FMath::Sin(Angle)*Patch.Extent.Y*ScatterRadius+Patch.Slant*X;
                const FVector2f At=Patch.Center+FVector2f(X,Y);
                const FIntPoint Cell=PlantCell(At);
                if(!VergeBounds.IsInside(FVector2D(At))||VergeCells.Contains(Cell)||!Clear(At,130.f)||
                    At.Y-Radius<RoadBankTop||GroundSlope(At)>.50f)continue;
                Plant.SetLocation(WorldAt(At.X,At.Y,-2));
                VergeCells.Add(Cell);
                ++VergeMoved;
                break;
            }
        }
    }
    UE_LOG(LogTemp,Display,TEXT("Summer Pass verge: regrouped %d of %d flowers and forbs."),VergeMoved,VergeCount);
    if(!IsSnowMission())RenderMeadowPlants(Plants,Shades);

    constexpr int32 Pine=UE_ARRAY_COUNT(WoodlandForms);
    TArray<FTransform> Trees[Pine+1];
    TArray<FVector2f> Occupied;
    struct FCliffBounds { FTransform ToWorld; FBox Local,World; };
    TArray<FCliffBounds> CliffBounds;
    TInlineComponentArray<UHierarchicalInstancedStaticMeshComponent*> Batches(this);
    for(const auto* Batch:Batches) {
        if(!Batch->ComponentHasTag(TEXT("SummerCliff")))continue;
        const FBox Local=Batch->GetStaticMesh()->GetBoundingBox();
        for(int32 I=0;I<Batch->GetInstanceCount();++I) {
            FTransform ToWorld;
            if(Batch->GetInstanceTransform(I,ToWorld,true))
                CliffBounds.Add({ToWorld,Local,Local.TransformBy(ToWorld)});
        }
    }
    // The projected rectangles overlap in narrow clefts. Check the upright
    // tree trunk against each rotated cliff so the saddles can still fill in.
    auto RockBlocksTrunk=[&](const FVector& Root) {
        for(const FCliffBounds& Rock:CliffBounds) {
            if(!Rock.World.IsInsideXY(Root))continue;
            for(double Height:{0.,90.,180.,270.}) {
                const FVector Trunk=Root+FVector(0,0,Height);
                if(Rock.Local.IsInside(Rock.ToWorld.InverseTransformPosition(Trunk)))return true;
            }
        }
        return false;
    };
    const FVegetationPatch SnowSaddleClearing{{1740,-3390},{515,665},-.06f};
    const auto InSnowSaddleClearing=[&](FVector2f At) {
        return IsSnowMission()&&VegetationPatchWeight(At,SnowSaddleClearing)>0.f;
    };
    const FVegetationPatch Groves[] = {
        {{-420,-2250},{650,540},.3f}, {{1600,-2380},{770,480},-.22f},
        {{2750,-2680},{910,580},.37f}, {{4320,-1910},{565,410},-.24f},
        {{5880,-2770},{1170,670},.15f}, {{490,1770},{610,505},.39f},
        {{2230,2380},{740,590},-.21f}, {{3430,1610},{495,320},.24f},
        {{4750,2450},{780,550},.38f}, {{5920,1630},{520,445},-.19f},
        {{5360,3130},{780,535},-.26f}, {{6690,2850},{545,690},.29f}
    };
    auto PlantGrove=[&](const FVegetationPatch& Grove,bool Dense,FRandomStream& GroveRandom) {
        const float Grid=Dense?124.f:148.f;
        const float Scatter=Dense?41.f:47.f;
        const float TreeSpacing=Dense?112.f:133.f;
        const float ForestEdge=(Dense?1040.f:1420.f)+Shift;
        for(float DX=-Grove.Extent.X;DX<=Grove.Extent.X;DX+=Grid) {
            for(float DY=-Grove.Extent.Y;DY<=Grove.Extent.Y;DY+=Grid) {
                FVector2f At=Grove.Center+FVector2f(DX+GroveRandom.FRandRange(-Scatter,Scatter),
                    DY+Grove.Slant*DX+GroveRandom.FRandRange(-Scatter,Scatter));
                const float Density=VegetationPatchWeight(At,Grove);
                At.Y+=FMath::Sign(Grove.Center.Y)*Shift;
                if(Density<(Dense?.15f:.20f)||GroveRandom.FRand()>(Dense?.45f:.16f)+Density*.85f||
                    FMath::Abs(At.Y-RoadCenter(At.X))<ForestEdge)continue;
                if(InSnowSaddleClearing(At)||!(Dense?ClearOfPads(At,290.f):Clear(At,290.f)))continue;
                if(Occupied.ContainsByPredicate([&](FVector2f Other){return FVector2f::DistSquared(At,Other)<FMath::Square(TreeSpacing);}))continue;
                const FVector Root=WorldAt(At.X,At.Y,-3);
                if(Dense&&RockBlocksTrunk(Root))continue;
                const int32 Species=GroveRandom.FRand()<.24f?Pine:GroveRandom.RandRange(0,Pine-1);
                const float Scale=GroveRandom.FRandRange(.76f,1.35f);
                Trees[Species].Emplace(FRotator(0,GroveRandom.FRandRange(0.f,360.f),0),
                    Root,FVector(Scale,Scale,Scale*GroveRandom.FRandRange(.90f,1.16f)));
                Occupied.Add(At);
            }
        }
    };
    for(const FVegetationPatch& Grove:Groves)PlantGrove(Grove,false,Random);
    const FVegetationPatch SaddleGroves[] = {
        {{1605,-1600},{590,750},-.22f}, {{1780,-2760},{624,1110},.17f},
        {{4675,-1550},{585,750},.14f}, {{4750,-2060},{355,555},.08f}, {{4810,-2675},{592,1170},-.28f},
        {{6780,-1490},{970,815},.37f}, {{7320,-2660},{805,1220},-.18f},
        {{1820,-4050},{930,1030},-.14f}, {{5020,-4095},{802,980},.26f},
        {{2860,-4750},{1760,590},.12f}, {{6440,-4640},{1500,650},-.19f}
    };
    for(const FVegetationPatch& Grove:SaddleGroves)PlantGrove(Grove,true,Random);
    const FVegetationPatch FoothillGroves[] = {
        {{-3450,-2060},{465,560},-.18f}, {{-1745,-2185},{385,570},.38f},
        {{-2850,-3130},{805,660},-.29f}, {{-4235,-2325},{437,510},-.28f},
        {{-3900,-3170},{468,553},.12f},
        {{7900,-2500},{540,725},.24f}, {{8650,-3500},{875,640},-.22f},
        {{9470,-2450},{490,530},.28f}, {{9720,-3250},{565,670},-.11f},
        {{10370,-2340},{425,485},.34f}, {{10240,-3435},{620,580},.20f}
    };
    for(const FVegetationPatch& Grove:FoothillGroves)PlantGrove(Grove,true,Random);

    // Thin the marked hollow without shifting the surrounding groves.
    const FVegetationPatch OpenHollow{{4785,3515},{370,440},.16f};
    const auto ThinHollow=[&](FVector2f At) {
        const float Weight=VegetationPatchWeight(At,OpenHollow);
        if(Weight<=0.f)return false;
        const uint32 Seed=HashCombineFast(GetTypeHash(At.X),GetTypeHash(At.Y));
        return FRandomStream(static_cast<int32>(Seed)).FRand()<.68f*Weight;
    };
    Occupied.RemoveAll(ThinHollow);
    for(TArray<FTransform>& Species:Trees) {
        Species.RemoveAll([&](const FTransform& Tree){return ThinHollow(FVector2f(Tree.GetLocation().X,Tree.GetLocation().Y));});
    }

    struct FPlacedTree { FVector2f At; int32 Species; float Yaw,Scale; };
    const FPlacedTree TerraceTrees[] = {
        {{-2740,2190},1, 21,.83f}, {{-2405,2710},0,138,.89f},
        {{-1745,2375},2, 64,.94f}, {{-2805,3550},Pine,19,.86f},
        {{-2285,3935},1,205,.90f}, {{-1945,4060},0, 76,.81f},
        // Two separate crowns in the grassy cleft between the central shelves.
        {{3210,3330},2,142,.92f}, {{3580,3005},0, 68,.85f},
        // The crowns cover the joints just uphill from the two shelf groups.
        {{3450,3375},0, 90,.94f}, {{3605,3265},1,217,.89f}, {{3690,3430},2, 31,.83f},
        {{5500,2915},0,235,.90f}, {{5630,2818},1, 62,.86f}, {{5760,2950},2,159,.78f},
        // Uneven groups on the west saddle and the eastern apron.
        {{-2240,2830},2,133,.92f}, {{-1920,1925},0, 37,.79f},
        {{-2455,2965},1,186,.81f}, {{-2350,3120},0, 81,.76f}, {{-2140,3180},2,228,.86f},
        {{8802,-2590},1, 74,.86f}, {{8590,-2230},0,213,.83f},
        {{9085,-2480},2,163,.86f}, {{9360,-1940},0, 39,.79f}
    };
    auto PlaceTerraceTree=[&](const FPlacedTree& Site,float PadClearance=290.f) {
        const FVector Root=WorldAt(Site.At.X,Site.At.Y,-3);
        if(InSnowSaddleClearing(Site.At)||!ClearOfPads(Site.At,PadClearance)||RockBlocksTrunk(Root))return false;
        if(Occupied.ContainsByPredicate([&](FVector2f Other){return FVector2f::DistSquared(Site.At,Other)<FMath::Square(117.f);}))return false;
        Trees[Site.Species].Emplace(FRotator(0,Site.Yaw,0),Root,FVector(Site.Scale));
        Occupied.Add(Site.At);
        return true;
    };
    for(const FPlacedTree& Site:TerraceTrees)PlaceTerraceTree(Site);

    const FVegetationPatch FieldGroves[] = {
        {{-5430,-3390},{1020,760},-.30f}, {{-3940,-4720},{1190,710},.18f},
        {{-770,-4380},{1100,860},-.23f}, {{1860,-4840},{1140,840},.31f},
        {{4110,-5300},{1250,800},-.20f}, {{6750,-5110},{1190,870},.32f},
        {{8460,-4730},{1170,680},-.26f}, {{10340,-4710},{1100,760},.24f},
        {{11540,-3540},{880,740},-.18f},
        {{-4330,2080},{940,460},-.24f}, {{-4640,3250},{1050,830},.24f},
        {{-2930,4310},{1060,880},.35f}, {{-1320,4270},{960,810},-.21f},
        {{1370,3250},{778,820},.34f}, {{2270,4450},{1020,760},-.27f},
        {{5820,4380},{980,860},.21f}, {{7150,3770},{965,770},.29f},
        {{7700,2080},{780,590},.19f}, {{8170,3100},{715,840},-.41f},
        {{9170,3020},{805,805},.29f}, {{9900,2050},{900,680},.24f},
        {{10930,2540},{1000,720},-.23f}, {{10550,4190},{1080,890},.29f},
        {{8660,4730},{1080,790},-.25f}
    };
    int32 ExistingTrees[Pine+1]{};
    for(int32 Species=0;Species<=Pine;++Species)ExistingTrees[Species]=Trees[Species].Num();
    FRandomStream FieldRandom(379661);
    for(const FVegetationPatch& Grove:FieldGroves)PlantGrove(Grove,false,FieldRandom);

    int32 HandPlacedTreeStarts[Pine+1]{};
    for(int32 Species=0;Species<=Pine;++Species)HandPlacedTreeStarts[Species]=Trees[Species].Num();
    const FPlacedTree HandPlacedTrees[] = {
        {{8445,2180},2,64,.79f}, {{8820,2220},1,138,.83f}, {{9140,2040},0,216,.76f},
        {{-2980,-1915},2,143,.77f}, {{-3200,-2075},0,64,.85f}, {{-2340,-1970},1,202,.82f},
        {{-1615,-2015},2,118,.82f}, {{372,-2292},0,207,.80f},
        {{-510,-2405},1,161,.79f}, {{5765,1940},0,248,.81f}
    };
    for(const FPlacedTree& Site:HandPlacedTrees) {
        if(!OverlapsRoadBank(Site.At,95.f)&&!SteepFootprint(Site.At,95.f))PlaceTerraceTree(Site);
    }
    if(IsSnowMission()) {
        const FPlacedTree SnowFootTrees[] = {
            {{ 568,-1825},Pine, 19,.73f}, {{ 992,-1830},0,125,.65f},
            {{1690,-1548},1,    37,.79f}, {{1935,-1670},Pine, 63,.67f},
            {{3780,-1590},Pine,158,.76f}, {{4060,-1610},1,219,.71f},
            {{4415,-1660},2,    58,.75f}, {{4680,-1595},Pine,273,.69f}
        };
        const FVector2f RootAdjustments[]={{0,0},{-93,44},{91,44},{-147,98},{144,98}};
        int32 Planted=0;
        for(const FPlacedTree& Site:SnowFootTrees) {
            for(const FVector2f& Adjustment:RootAdjustments) {
                FPlacedTree Tree=Site;
                Tree.At+=Adjustment;
                if(FMath::Abs(Tree.At.Y-RoadCenter(Tree.At.X))<SummerAsphaltHalfWidth+115.f)continue;
                if(PlaceTerraceTree(Tree,225.f)){++Planted;break;}
            }
        }
        UE_LOG(LogTemp,Display,TEXT("Snow Pass: placed %d trees at the foot of the cliff."),Planted);
        // Clear only the village after placement so the other groves keep their seeded layout.
        for(TArray<FTransform>& Species:Trees) {
            Species.RemoveAll([](const FTransform& Tree) {
                const FVector At=Tree.GetLocation();
                return SnowVillage::Clearing(At.X,At.Y)>.20f||SnowVillage::NearBranch(At.X,At.Y,180.f)||
                    SnowVillage::HomeClearance(At.X,At.Y,96.f)||SnowVillage::UtilityFeedClearance(At.X,At.Y);
            });
        }
        const FPlacedTree StreetTrees[]={
            {{-2055,-1720},Pine, 31,1.08f}, {{-3045,-2990},0,126,.96f},
            {{-3140,-3530},Pine,95,1.06f}, {{-3860,-1850},1,212,.93f},
            {{-4535,-2200},Pine,62,1.09f}, {{-4620,-3830},0,247,.91f},
            {{-5515,-3815},Pine,17,1.03f}, {{-6340,-3425},1,173,.91f},
            {{-7030,-1955},Pine,88,1.05f}, {{-6710,-4770},0,34,.90f},
            {{-3310,-4730},Pine,218,1.07f}, {{-2185,-3200},Pine,117,.97f},
            {{-3450,1925},0,123,.91f}, {{-2730,2080},Pine,73,.96f},
            {{-2080,3150},1,80,.98f}, {{-1455,2020},Pine,42,1.01f},
            {{-1055,3060},0,247,.94f}, {{-215,3540},1,51,.93f},
            {{1535,3650},Pine,213,.96f}
        };
        for(const FPlacedTree& Tree:StreetTrees) {
            if(SnowVillage::NearBranch(Tree.At.X,Tree.At.Y,190.f)||
                SnowVillage::HomeClearance(Tree.At.X,Tree.At.Y,49.f))continue;
            Trees[Tree.Species].Emplace(FRotator(0,Tree.Yaw,0),
                WorldAt(Tree.At.X,Tree.At.Y,-3),FVector(Tree.Scale));
        }
    }

    auto* Woodland=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Materials/M_WoodlandLeaf_R1.M_WoodlandLeaf_R1"));
    check(Woodland);
    for(int32 Species=0;Species<=Pine;++Species) {
        if(Trees[Species].IsEmpty())continue;
        auto* Material=UMaterialInstanceDynamic::Create(Species==Pine?CoverShrubMaterial->Parent.Get():Woodland,this);
        Resources.Add(Material);
        UStaticMesh* Mesh=nullptr;
        if(Species==Pine) {
            Material->CopyInterpParameters(CoverShrubMaterial);
            Material->SetScalarParameterValue(TEXT("Tree"),3.f);
            FMeshDescription Near,Play,Far;
            MeadowTreeMesh(Near,2,0);MeadowTreeMesh(Play,2,1);MeadowTreeMesh(Far,2,2);
            Mesh=NewObject<UStaticMesh>(this);
            Mesh->GetStaticMaterials().Add(FStaticMaterial(Material));
            UStaticMesh::FBuildMeshDescriptionsParams Params;Params.bFastBuild=true;Params.bBuildSimpleCollision=false;Params.bAllowCpuAccess=true;
            if(!Mesh->BuildFromMeshDescriptions({&Near,&Play,&Far},Params))continue;
            IncludeFoliageLODBounds(Mesh);
            Mesh->GetRenderData()->ScreenSize[1].Default=.12f;
            Mesh->GetRenderData()->ScreenSize[2].Default=.054f;
        } else {
            Mesh=WoodlandTreeAsset(Species,Woodland);
        }
        check(Mesh);
        Material->SetScalarParameterValue(TEXT("SnowCoverage"),IsSnowMission()?1.f:0.f);
        Material->SetScalarParameterValue(TEXT("WindScale"),2.3f);
        Resources.Add(Mesh);
        // Use the same per-instance LOD selection for the mixed-scale groves.
        auto* Batch=NewObject<UInstancedStaticMeshComponent>(this);
        Batch->ComponentTags.Append({TEXT("MeadowPlant"),TEXT("MeadowTree")});
        Batch->SetStaticMesh(Mesh);Batch->SetMaterial(0,Material);
        Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);Batch->SetCanEverAffectNavigation(false);
        Batch->SetReceivesDecals(false);Batch->NumCustomDataFloats=1;
        Batch->SetWorldPositionOffsetDisableDistance(11000);
        Batch->RegisterComponent();
        Batch->AddInstances(Trees[Species],false,true,false);
        for(int32 I=0;I<Trees[Species].Num();++I) {
            float Shade=.42f;
            if(I<HandPlacedTreeStarts[Species]) {
                FRandomStream& ShadeRandom=I<ExistingTrees[Species]?Random:FieldRandom;
                Shade=ShadeRandom.FRandRange(.12f,.83f);
            }
            Batch->SetCustomDataValue(I,0,Shade+(Species==Pine?0.f:1.f),false);
        }
        Batch->MarkRenderStateDirty();
    }
    UE_LOG(LogTemp,Display,TEXT("Summer Pass vegetation: %d trees in mixed groves."),Occupied.Num());
}

void ASiegeGameMode::CreateVegetation() {
    if(IsPassMission()) {
        CreateSummerVegetation();
        return;
    }
    TArray<FTransform> Plants[PlantCount];
    TArray<float> PlantShade[PlantCount];
    const TArray<FTerraceStone> LargeRocks = TerraceStones(Pads);
    TArray<FTerraceStone> SmallRocks;
    TArray<FVector2f> TreePositions;
    TArray<float> WoodlandRadii;
    const int32 FirstWoodlandTree = CreateMeadowTrees(TreePositions, WoodlandRadii);
    const TConstArrayView<FVector2f> WoodlandTrees = MakeArrayView(TreePositions).RightChop(FirstWoodlandTree);
    const auto WoodlandCover = [&](FVector2f At, float Margin = 0.f) {
        float Cover = 0.f;
        for (int32 I = 0; I < WoodlandTrees.Num(); ++I) {
            const float Radius = WoodlandRadii[I] + Margin;
            const float DistanceSquared = FVector2f::DistSquared(At, WoodlandTrees[I]);
            Cover += 1.f - FMath::SmoothStep(FMath::Square(Radius*.80f), FMath::Square(Radius+90.f), DistanceSquared);
            if (Cover >= 1.f) return 1.f;
        }
        return Cover;
    };
    const auto UnderWoodland = [&](FVector2f At) { return WoodlandCover(At, 48.f) >= .60f; };
    int32 GrassOmitted = 0;
    FRandomStream Random(619731);
    for (int32 Cell = 0; Cell < GroundCoverCells.Num(); ++Cell) {
        const uint8 Packed = GroundCoverCells[Cell];
        if (!Packed) continue;
        const uint8 PlannedPlant = Packed & PlantMask;
        const uint8 Biome = Packed >> PlantBits;
        const FVector2f At = PlantPosition(Cell);
        if(!HighlandFootprint(At,PlantRadius(PlannedPlant))) continue;
        const uint8 Plant=PlannedPlant;
        const bool DenseStand=RealGrassPatchAt(At);

        const float DX = Height(At.X - 18, At.Y) - Height(At.X + 18, At.Y);
        const float DY = Height(At.X, At.Y - 18) - Height(At.X, At.Y + 18);
        const FVector Up = FVector(DX * .71, DY * .71, 36).GetSafeNormal();
        const float Yaw = Random.FRandRange(0, 2 * PI);
        const FQuat Rotation = FRotationMatrix::MakeFromZX(Up, FVector(FMath::Cos(Yaw), FMath::Sin(Yaw), 0)).ToQuat();
        const float Scale = Random.FRandRange(.80f, 1.17f);
        FVector PlantScale(Scale * Random.FRandRange(.87f, 1.15f), Scale, Scale * Random.FRandRange(.80f, 1.12f));
        if(Plant==ShortGrass||Plant==DryGrass) PlantScale.Z*=.55f;
        if(Plant==Clover||Plant==MeadowForbs) PlantScale*=.72f;
        const float Shade = (Biome + Random.FRandRange(.02f, .98f)) / float(BiomeCount);
        if (!DenseStand&&Plant!=ShaderMeadow&&CanGrowAt(At,PlantRadius(PlannedPlant))) {
            if (UnderWoodland(At)) {
                ++GrassOmitted;
            } else {
                Plants[Plant].Emplace(Rotation, WorldAt(At.X, At.Y, -1.8f), PlantScale);
                PlantShade[Plant].Add(Shade);
            }
        }

        // Fine turf under a rare tall tuft, never a broad-leaf clover rosette
        // piled onto every grass cell. Leave the low meadow silhouette readable.
        const int32 Understory=DenseStand||Plant==ShaderMeadow?0:Plant==MeadowTurf?(Random.FRand()<.28f?1:0):1;
        for(int32 I=0;I<Understory;++I) {
            const FVector2f LowAt=At+FVector2f(Random.FRandRange(-23.f,23.f),Random.FRandRange(-23.f,23.f));
            if(!HighlandFootprint(LowAt,80.f)||!CanGrowAt(LowAt,80.f)) continue;
            const uint8 LowPlant=MeadowTurf;
            const FQuat LowRotation=FRotationMatrix::MakeFromZX(Up,FVector(Random.FRandRange(-1.f,1.f),Random.FRandRange(-1.f,1.f),0)).ToQuat();
            if (UnderWoodland(LowAt)) {
                ++GrassOmitted;
                continue;
            }
            Plants[LowPlant].Emplace(LowRotation,WorldAt(LowAt.X,LowAt.Y,-1.4f),
                FVector(.88f,.88f,.84f));
            PlantShade[LowPlant].Add(Shade);
        }

        if (Random.FRand() < .012f && SmallRocks.Num() < 180) {
            const FVector2f RockAt = At + FVector2f(Random.FRandRange(-37.f, 37.f), Random.FRandRange(-37.f, 37.f));
            if (FMath::Abs(RockAt.Y - RoadCenter(RockAt.X)) > 239.f) {
                const float Size=Random.FRandRange(24.f,58.f);
                const FTerraceStone Rock{RockAt, FVector(Size,Size*Random.FRandRange(.61f,.91f),
                                                       Size*Random.FRandRange(.42f,.76f)), Random.FRandRange(0.f, 360.f)};
                if (CanGrowAt(RockAt,Size+12)) {
                    SmallRocks.Add(Rock);
                    if(Random.FRand()<.46f) SmallRocks.Add({RockAt+FVector2f(Size*.92f,Size*.47f),Rock.HalfSize*.38f,Rock.Yaw+41});
                }
            }
        }
    }

    // Place the distinctive plants first, with room for their silhouettes.
    // Grass then grows around them with a continuous edge-to-core density.
    auto StandDensityAt=[&](FVector2f At,float Radius) {
        const float Density=RealGrassDensityAt(At);
        if(Density<=0||!HighlandFootprint(At,Radius)||!CanGrowAt(At,Radius)) return 0.f;
        if (UnderWoodland(At)) {
            ++GrassOmitted;
            return 0.f;
        }
        // Feather the eligible footprint too: sand, pads and the mountain
        // foot must not clip an otherwise dense stand into a solid wall.
        float Clearance=FMath::Abs(At.Y-RoadCenter(At.X))-205.f-Radius;
        for(const FSiegePad& Pad:Pads) {
            Clearance=FMath::Min(Clearance,FMath::Max(FMath::Abs(At.X-Pad.Position.X),FMath::Abs(At.Y-Pad.Position.Y))-109.f-Radius);
        }
        for(float Offset:{-Radius,0.f,Radius}) {
            Clearance=FMath::Min(Clearance,FMath::Abs(At.Y)-Radius-Edge(At.X+Offset,At.Y>0?1:-1)-12.f);
        }
        float Sand=0.f;
        for(int32 Y=-2;Y<=2;++Y) for(int32 X=-2;X<=2;++X) {
            if(X*X+Y*Y>4) continue;
            Sand=FMath::Max(Sand,GroundCoverAt(At.X+X*Radius*.5f,At.Y+Y*Radius*.5f).A);
        }
        return Density*FMath::SmoothStep(0.f,100.f,Clearance)*(1.f-FMath::SmoothStep(.03f,.28f,Sand));
    };
    struct FStandAccent { FVector2f At; uint8 Plant=Bare; float Scale=1.f; };
    TArray<FStandAccent> Accents;
    Accents.SetNum(VegetationColumns*VegetationRows);
    // Keep a few distinct groups of pink flowers visible from the starting
    // camera, in the gaps between the far platforms and the tree crowns.
    for (const FVector2f At : {FVector2f(1640,-1490), FVector2f(1735,-1560), FVector2f(1910,-1520),
            FVector2f(2240,-1470), FVector2f(2350,-1550), FVector2f(2510,-1460),
            FVector2f(2720,-1580), FVector2f(2835,-1500)}) {
        if (StandDensityAt(At,90.f)<=0.f) continue;
        const int32 Col=FMath::FloorToInt((At.X-VegetationMinX)/CoverCell);
        const int32 Row=FMath::FloorToInt((At.Y-VegetationMinY)/CoverCell);
        Accents[Row*VegetationColumns+Col]={At,Wildflower,1.20f};
    }
    int32 StandClumps=0,StandAccents=0;
    ExpandedRealGrassClumps=0;OpenFormerShaderCells=0;
    int32 DensityCandidates[3]={},DensityClumps[3]={},AccentSpecies[PlantCount]={};
    for(int32 Cell=0;Cell<Accents.Num();++Cell) {
        if(Accents[Cell].Plant!=Bare) continue;
        FRandomStream Species(870113+Cell*733);
        const FVector2f At=VegetationCellCenter(Cell)+FVector2f(Species.FRandRange(-10.f,10.f),Species.FRandRange(-10.f,10.f));
        const float Density=StandDensityAt(At,90.f);
        if(Density<=0.f) continue;
        const float Flowers=PlatformMeadowWeight(At)*FMath::SmoothStep(-.28f,.22f,
            Fields(At,225.f,FVector2D(62.1,33.6)));
        if(Species.FRand()>FMath::Sqrt(Density)*FMath::Lerp(.16f,.42f,Density)+Flowers*.22f) continue;
        const float Choice=Species.FRand();
        const uint8 Plant=Choice<FMath::Lerp(.34f,.13f,Flowers)?MeadowForbs:
            Choice<FMath::Lerp(.59f,.23f,Flowers)?SeedGrass:Choice<.83f?Wildflower:Clover;
        if(!HighlandFootprint(At,PlantRadius(Plant))||!CanGrowAt(At,PlantRadius(Plant))) continue;
        const int32 Col=Cell%VegetationColumns,Row=Cell/VegetationColumns;
        bool Crowded=false;
        for(int32 Y=FMath::Max(0,Row-2);Y<=FMath::Min(VegetationRows-1,Row+2)&&!Crowded;++Y)
        for(int32 X=FMath::Max(0,Col-2);X<=FMath::Min(VegetationColumns-1,Col+2);++X) {
            const FStandAccent& Other=Accents[Y*VegetationColumns+X];
            const float Spacing=Plant==MeadowForbs||Other.Plant==MeadowForbs?110.f:90.f;
            if(Other.Plant!=Bare&&FVector2f::DistSquared(At,Other.At)<FMath::Square(Spacing)) {Crowded=true;break;}
        }
        if(!Crowded) {
            const float Scale=Species.FRandRange(.80f,1.02f);
            const float BloomScale=Plant==Wildflower||Plant==Clover?1.f+Flowers*.22f:1.f;
            Accents[Cell]={At,Plant,Scale*BloomScale};
        }
    }
    float BestReview=MAX_flt;
    for(int32 Cell=0;Cell<VegetationColumns*VegetationRows;++Cell) {
        const FVector2f At=VegetationCellCenter(Cell);
        if(!RealGrassPatchAt(At)&&HighlandFootprint(At,90.f)&&CanGrowAt(At,90.f)) ++OpenFormerShaderCells;
        // Sample at each root: a cell center outside a stand must not cut off
        // the sparse tufts that fall just inside its feathered edge.
        FRandomStream Stands(702319+Cell*397);
        const uint8 Biome=BiomeAt(At);
        const float Shade=(float(Biome)+Stands.FRandRange(.15f,.85f))/float(BiomeCount);
        bool Planted=false;
        const int32 Col=Cell%VegetationColumns,Row=Cell/VegetationColumns;
        for(int32 Clump=0;Clump<4;++Clump) {
            const FVector2f Root=At+FVector2f(Clump%2?16.f:-16.f,Clump/2?16.f:-16.f)
                +FVector2f(Stands.FRandRange(-7.f,7.f),Stands.FRandRange(-7.f,7.f));
            const float Density=StandDensityAt(Root,90.f);
            if(Density<=0) continue;
            float AccentSpace=1.f;
            for(int32 Y=FMath::Max(0,Row-2);Y<=FMath::Min(VegetationRows-1,Row+2);++Y)
            for(int32 X=FMath::Max(0,Col-2);X<=FMath::Min(VegetationColumns-1,Col+2);++X) {
                const FStandAccent& Accent=Accents[Y*VegetationColumns+X];
                if(Accent.Plant==Bare) continue;
                const float Radius=Accent.Plant==Clover?62.f:Accent.Plant==MeadowForbs?54.f:Accent.Plant==SeedGrass?38.f:32.f;
                AccentSpace=FMath::Min(AccentSpace,FMath::SmoothStep(Radius*.55f,Radius,FVector2f::Distance(Root,Accent.At)));
            }
            const int32 Band=Density<.33f?0:Density<.67f?1:2;
            ++DensityCandidates[Band];
            const float TuftWeight = FMath::Lerp(.49f, 1.f,
                FMath::SmoothStep(-.27f, .25f, Fields(Root, 132.f, FVector2D(29.4, 71.8))));
            if(Stands.FRand()>=Density*.70f*AccentSpace*TuftWeight) continue;
            const float DX=Height(Root.X-16,Root.Y)-Height(Root.X+16,Root.Y);
            const float DY=Height(Root.X,Root.Y-16)-Height(Root.X,Root.Y+16);
            const FVector Up=FVector(DX*.70,DY*.70,32).GetSafeNormal();
            const float Angle=Stands.FRandRange(0.f,2*PI);
            const FQuat Rotation=FRotationMatrix::MakeFromZX(Up,FVector(FMath::Cos(Angle),FMath::Sin(Angle),0)).ToQuat();
            const float Scale=Stands.FRandRange(.90f,1.10f)*FMath::Lerp(.70f,.98f,Density);
            const uint8 Grass=Clump==0&&Fields(At,230.f,FVector2D(32,51))>.24f?Fescue:MeadowTurf;
            const float MeadowHeight=1.f+PlatformMeadowWeight(Root)*.54f;
            const float HeightScale=FMath::Lerp(.51f,.94f,Density)*FMath::Lerp(.68f,1.f,AccentSpace)*MeadowHeight;
            Plants[Grass].Emplace(Rotation,WorldAt(Root.X,Root.Y,-1.6f),FVector(Scale,Scale,Scale*HeightScale*Stands.FRandRange(.90f,1.10f)));
            PlantShade[Grass].Add(Shade);++StandClumps;++DensityClumps[Band];Planted=true;
            if(Fields(Root,480.f,FVector2D(7.4,25.3))<=.13f) ++ExpandedRealGrassClumps;
        }
        const FStandAccent& Accent=Accents[Cell];
        if(Accent.Plant!=Bare) {
            Plants[Accent.Plant].Emplace(FRotator(0,Stands.FRandRange(0.f,360.f),0),WorldAt(Accent.At.X,Accent.At.Y,-1.7f),FVector(Accent.Scale));
            PlantShade[Accent.Plant].Add(Shade);++StandAccents;++AccentSpecies[Accent.Plant];Planted=true;
        }
        if(!Planted) continue;
        if(At.X>400&&At.X<4400&&FMath::Abs(At.Y)<2200&&Fields(At,480.f,FVector2D(7.4,25.3))>.24f) {
            const float Score=FVector2f::DistSquared(At,FVector2f(2500,1700));
            if(Score<BestReview) {BestReview=Score;DenseStandReviewFocus=WorldAt(At.X,At.Y,25);}
        }
    }
    UE_LOG(LogTemp,Display,TEXT("Real vegetation stands: %d grass clumps, %d spaced accents; sparse edges and fuller cores."),StandClumps,StandAccents);
    UE_LOG(LogTemp,Display,TEXT("Woodland grass exclusion: %d planting candidates omitted in the forest."),GrassOmitted);
    UE_LOG(LogTemp,Display,TEXT("Real meadow expansion: %d tufts in former shader areas, %d eligible cells remain open; shader canopy disabled."),ExpandedRealGrassClumps,OpenFormerShaderCells);
    UE_LOG(LogTemp,Display,TEXT("Real grass density edge/middle/core: %d/%d, %d/%d, %d/%d roots; accents forb/seed/flower/clover: %d/%d/%d/%d."),
        DensityClumps[0],DensityCandidates[0],DensityClumps[1],DensityCandidates[1],DensityClumps[2],DensityCandidates[2],
        AccentSpecies[MeadowForbs],AccentSpecies[SeedGrass],AccentSpecies[Wildflower],AccentSpecies[Clover]);

    // Low shrubs gather on the woodland margins. The open terraces keep a
    // wider distance between crowns so they still read as clearings.
    TArray<FVector2f> ShrubPositions;
    FRandomStream Shrubs(490631);
    for(int32 Row=3;Row<VegetationRows-2;Row+=5) for(int32 Col=3;Col<VegetationColumns-2;Col+=6) {
        FVector2f At=VegetationCellCenter(Row*VegetationColumns+Col);
        At+=FVector2f(Shrubs.FRandRange(-110.f,110.f),Shrubs.FRandRange(-110.f,110.f));
        const float Wood = WoodlandCover(At);
        const float Fringe = FMath::SmoothStep(.01f, .36f, Wood) * (1.f - FMath::SmoothStep(.52f, 1.f, Wood));
        if(Shrubs.FRand()>FMath::Lerp(.26f,.83f,Fringe)||!HighlandFootprint(At,120.f)||!CanGrowAt(At,120.f)) continue;
        const float TreeSpacing = FMath::Square(FMath::Lerp(285.f, 145.f, Fringe));
        const float ShrubSpacing = FMath::Square(FMath::Lerp(315.f, 185.f, Fringe));
        if(TreePositions.ContainsByPredicate([&](FVector2f Tree){return FVector2f::DistSquared(Tree,At)<TreeSpacing;})||
            ShrubPositions.ContainsByPredicate([&](FVector2f Other){return FVector2f::DistSquared(Other,At)<ShrubSpacing;})) continue;
        const float Patch=Fields(At,780.f,FVector2D(41.7,-19.2));
        const uint8 Plant=Patch<-.20f?SpreadingShrub:Patch<-.045f?LayeredShrub:
            Patch<.10f?RoundShrub:Patch<.24f?TallShrub:FloweringShrub;
        const float Scale=Shrubs.FRandRange(.76f,1.06f);
        Plants[Plant].Emplace(FRotator(0,Shrubs.FRandRange(0.f,360.f),0),WorldAt(At.X,At.Y,-2),FVector(Scale,Scale,Scale));
        PlantShade[Plant].Add((float(BiomeAt(At))+Shrubs.FRandRange(.15f,.70f))/float(BiomeCount));
        ShrubPositions.Add(At);
    }
    UE_LOG(LogTemp,Display,TEXT("Meadow structure: %d shrubs, %d trees in woodland and open areas."),ShrubPositions.Num(),TreePositions.Num());

    CreateMeadowCoverage();

    RenderMeadowPlants(Plants,PlantShade);

    constexpr int32 RockVariants=6;
    int32 RockCount=0;
    SmallRocks.Append(LargeRocks);
    // Loose fragments gather near the shoulders, with different sizes and
    // incomplete clusters. Keep the lower fractured ring buried in the turf.
    FRandomStream GroveRocks(742119);
    for(const FVector2f Site:{FVector2f(-500,1110),FVector2f(-200,1470),FVector2f(90,1810),FVector2f(-560,2070)}) {
        for(int32 I=0;I<3;++I) {
            const FVector2f At=Site+FVector2f(GroveRocks.FRandRange(-64.f,64.f),GroveRocks.FRandRange(-82.f,82.f));
            const float Size=GroveRocks.FRandRange(23.f,I==0?56.f:37.f);
            if(!HighlandFootprint(At,Size+12)||!CanGrowAt(At,Size+12))continue;
            SmallRocks.Add({At,FVector(Size,Size*GroveRocks.FRandRange(.57f,.87f),Size*GroveRocks.FRandRange(.38f,.62f)),
                GroveRocks.FRandRange(0.f,360.f)});
        }
    }
    // A few low fragments sit in the open turf between the new grass stands.
    FRandomStream TerraceFragments(537341);
    for (const FVector2f Site : {FVector2f(385,1510), FVector2f(870,1580),
            FVector2f(1560,-1610), FVector2f(2180,-1890), FVector2f(2760,-1690)}) {
        for (int32 I=0; I<3; ++I) {
            const FVector2f At=Site+FVector2f(TerraceFragments.FRandRange(-65.f,65.f), TerraceFragments.FRandRange(-60.f,60.f));
            const float Size=TerraceFragments.FRandRange(13.f,I==0?37.f:24.f);
            if(!HighlandFootprint(At,Size+14.f)||!CanGrowAt(At,Size+14.f)||UnderWoodland(At)) continue;
            if(SmallRocks.ContainsByPredicate([&](const FTerraceStone& Other) {
                return FVector2f::DistSquared(At,Other.Position)<FMath::Square(Size+Other.HalfSize.GetMax()+12.f);
            })) continue;
            SmallRocks.Add({At,FVector(Size,Size*TerraceFragments.FRandRange(.59f,.88f),Size*TerraceFragments.FRandRange(.37f,.61f)),
                TerraceFragments.FRandRange(0.f,360.f)});
        }
    }
    for(int32 Variant=0;Variant<RockVariants;++Variant) {
        FMeshDescription Description;
        MeadowStoneMesh(Description,Variant);
        auto* Stone=NewObject<UStaticMesh>(this);Resources.Add(Stone);
        Stone->GetStaticMaterials().Add(FStaticMaterial(MeadowRockMaterial.Get()));
        UStaticMesh::FBuildMeshDescriptionsParams Params;Params.bFastBuild=true;Params.bBuildSimpleCollision=false;
        if(!Stone->BuildFromMeshDescriptions({&Description},Params)) continue;
        auto* Batch = NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
        Batch->ComponentTags.Add(TEXT("MeadowStone"));
        Batch->SetStaticMesh(Stone);
        Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Batch->SetCanEverAffectNavigation(false);
        Batch->SetCastShadow(true);
        Batch->SetCullDistances(8500,12600);
        Batch->bAutoRebuildTreeOnInstanceChanges = false;
        Batch->RegisterComponent();

        TArray<FTransform> Instances;
        for (int32 I=Variant;I<SmallRocks.Num();I+=RockVariants) {
            const FTerraceStone& Rock=SmallRocks[I];
            if (GroundCoverAt(Rock.Position.X, Rock.Position.Y).A >= .46f) continue;
            const FRotator Rotation(0, Rock.Yaw, 0);
            // Sink the lower fractured ring into the soil; leave grass around
            // the edge rather than a bare circular clearing around each stone.
            Instances.Emplace(Rotation,WorldAt(Rock.Position.X,Rock.Position.Y,Rock.HalfSize.Z*.10f),Rock.HalfSize);
        }
        Batch->AddInstances(Instances, false, true, false);
        Batch->BuildTreeIfOutdated(false, true);
        RockCount+=Instances.Num();
    }
    UE_LOG(LogTemp, Display, TEXT("Meadow scenery: %d embedded rocks across %d fractured meshes."),RockCount,RockVariants);
    GroundCoverCells.Reset();
}

void ASiegeGameMode::CreateMeadowCoverage() {
    constexpr int32 Size=512;
    auto* Mask=UTexture2D::CreateTransient(Size,Size,PF_B8G8R8A8);
    check(Mask);Resources.Add(Mask);
    Mask->SRGB=false;Mask->NeverStream=true;Mask->Filter=TF_Bilinear;
    Mask->AddressX=Mask->AddressY=TA_Clamp;
    auto* Pixels=static_cast<FColor*>(Mask->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE));
    TArray<FColor> GroundColors;GroundColors.SetNumUninitialized(Size*Size);
    float BestReview=MAX_flt;
    for(int32 Y=0;Y<Size;++Y) for(int32 X=0;X<Size;++X) {
        const float WX=VegetationMinX+(X+.5f)*VegetationColumns*CoverCell/Size;
        const float WY=VegetationMinY+(Y+.5f)*VegetationRows*CoverCell/Size;
        const FVector2f At(WX,WY);
        const FLinearColor GroundColor=GroundCoverAt(WX,WY);
        GroundColors[Y*Size+X]=GroundColor.ToFColor(false);
        // R is the historical canopy weight. Keep it zero everywhere: only
        // the ordinary terrain and real plant meshes are rendered now.
        Pixels[Y*Size+X]=FColor(0,0,FMath::RoundToInt(GroundColor.A*255),0);
        if(RealGrassDensityAt(At)>.05f&&Fields(At,480.f,FVector2D(7.4,25.3))<=.13f
            &&At.Y>1000&&At.Y<2200&&At.X>1700&&At.X<3300&&CanGrowAt(At,180.f)) {
            const float Score=FVector2f::DistSquared(At,FVector2f(2450,1550));
            if(Score<BestReview){BestReview=Score;ShrubCanopyReviewFocus=WorldAt(WX,WY,8);}
        }
    }
    // Painted stones belong only to ordinary grass on elevated terraces.
    // Keep a full footprint above the valley rim and preserve the canopy RGB.
    TArray<int32> PlainGrass;
    TArray<float> StoneScores;StoneScores.Init(0,Size*Size);
    for(int32 Y=0;Y<Size;++Y) for(int32 X=0;X<Size;++X) {
        const int32 I=Y*Size+X;
        if(Pixels[I].R>1||GroundColors[I].A>8) continue;
        const FVector2f At(VegetationMinX+(X+.5f)*VegetationColumns*CoverCell/Size,
            VegetationMinY+(Y+.5f)*VegetationRows*CoverCell/Size);
        if(!HighlandFootprint(At,160.f)||Height(At.X,At.Y)<180.f||RealGrassDensityAt(At)>.01f||!CanGrowAt(At,0)) continue;
        const FVector Up(Height(At.X-20,At.Y)-Height(At.X+20,At.Y),Height(At.X,At.Y-20)-Height(At.X,At.Y+20),40);
        if(Up.GetSafeNormal().Z<.97f) continue;
        PlainGrass.Add(I);
        StoneScores[I]=Fields(At,560.f,FVector2D(19.7,-43.2))+.23f*Fields(At,175.f,FVector2D(3.2,88.1));
    }
    PlainGrassSamples=PlainGrass.Num();
    float StoneLow=-1.5f,StoneHigh=1.5f;
    constexpr float StoneFeather=.065f;
    for(int32 Iteration=0;Iteration<23;++Iteration) {
        const float Cut=(StoneLow+StoneHigh)*.5f;
        double Area=0;
        for(int32 I:PlainGrass) Area+=FMath::SmoothStep(Cut-StoneFeather,Cut+StoneFeather,StoneScores[I]);
        if(Area>PlainGrassSamples*.20) StoneLow=Cut;else StoneHigh=Cut;
    }
    const float StoneCut=(StoneLow+StoneHigh)*.5f;
    double StoneArea=0;float StoneReviewScore=MAX_flt;
    for(int32 I:PlainGrass) {
        Pixels[I].A=FMath::RoundToInt(255*FMath::SmoothStep(StoneCut-StoneFeather,StoneCut+StoneFeather,StoneScores[I]));
        StoneArea+=Pixels[I].A/255.0;
        const FVector2f At(VegetationMinX+(I%Size+.5f)*VegetationColumns*CoverCell/Size,
            VegetationMinY+(I/Size+.5f)*VegetationRows*CoverCell/Size);
        if(Pixels[I].A>250&&At.X>500&&At.X<4200&&FMath::Abs(At.Y)<2300) {
            const float Score=FVector2f::DistSquared(At,FVector2f(2400,1550));
            if(Score<StoneReviewScore){StoneReviewScore=Score;StonyGrassReviewFocus=WorldAt(At.X,At.Y,8);}
        }
    }
    StonyGrassCoverage=StoneArea/FMath::Max(1,PlainGrassSamples);
    UE_LOG(LogTemp,Display,TEXT("Painted grass stones: %.3f percent of %d ordinary highland grass samples; lowlands, canopy, real grass, sand, roads and foundations excluded."),
        StonyGrassCoverage*100,PlainGrassSamples);
    Mask->GetPlatformData()->Mips[0].BulkData.Unlock();Mask->UpdateResource();
    GroundMaterial->SetTextureParameterValue(TEXT("CanopyMask"),Mask);
    UE_LOG(LogTemp,Display,TEXT("Shader meadow disabled: zero canopy mask, no volume mesh or generated canopy maps; ordinary terrain retained."));
}

void ASiegeGameMode::CreateGrassVolume(TConstArrayView<FColor> Coverage) {
    constexpr int32 MaskSize=512;
    constexpr float Step=28.f;
    auto Covered=[&](float X,float Y) {
        const int32 Col=FMath::Clamp(FMath::FloorToInt((X-VegetationMinX)/(VegetationColumns*CoverCell)*MaskSize),0,MaskSize-1);
        const int32 Row=FMath::Clamp(FMath::FloorToInt((Y-VegetationMinY)/(VegetationRows*CoverCell)*MaskSize),0,MaskSize-1);
        return Coverage[Row*MaskSize+Col].R>8;
    };
    TArray<FTransform> Instances;
    FRandomStream VolumePattern(692371);
    for(float Y=VegetationMinY+Step*.5f;Y<VegetationMinY+VegetationRows*CoverCell;Y+=Step)
    for(float X=VegetationMinX+Step*.5f;X<VegetationMinX+VegetationColumns*CoverCell;X+=Step) {
        bool Visible=false;
        for(float DY:{-16.f,0.f,16.f}) for(float DX:{-16.f,0.f,16.f}) Visible|=Covered(X+DX,Y+DY);
        if(!Visible||!CanGrowAt(FVector2f(X,Y),0)||!HighlandFootprint(FVector2f(X,Y),85.f)) continue;
        const float DX=Height(X-12,Y)-Height(X+12,Y),DY=Height(X,Y-12)-Height(X,Y+12);
        const FVector Up=FVector(DX,DY,24).GetSafeNormal();
        const float Yaw=VolumePattern.FRandRange(0,2*PI);
        const FQuat Rotation=FRotationMatrix::MakeFromZX(Up,FVector(FMath::Cos(Yaw),FMath::Sin(Yaw),0)).ToQuat();
        Instances.Emplace(Rotation,WorldAt(X,Y,.35f),FVector::OneVector);
    }
    FMeshDescription Near,Play,Far;
    LowGrassVolumeMesh(Near,0);LowGrassVolumeMesh(Play,1);LowGrassVolumeMesh(Far,2);
    auto* Mesh=NewObject<UStaticMesh>(this);Resources.Add(Mesh);
    Mesh->GetStaticMaterials().Add(FStaticMaterial(GrassVolumeMaterial));
    UStaticMesh::FBuildMeshDescriptionsParams Params;
    Params.bFastBuild=true;Params.bBuildSimpleCollision=false;Params.bAllowCpuAccess=true;
    if(!Mesh->BuildFromMeshDescriptions({&Near,&Play,&Far},Params)) return;
    Mesh->GetRenderData()->ScreenSize[0].Default=1.f;
    Mesh->GetRenderData()->ScreenSize[1].Default=.022f;
    Mesh->GetRenderData()->ScreenSize[2].Default=.0085f;
    auto* Batch=NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
    Batch->ComponentTags.Add(TEXT("LowGrassVolume"));Batch->SetStaticMesh(Mesh);
    Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);Batch->SetCanEverAffectNavigation(false);
    Batch->SetCastShadow(true);Batch->SetReceivesDecals(false);
    Batch->SetCullDistances(13500,15500);Batch->SetWorldPositionOffsetDisableDistance(13800);
    Batch->bAutoRebuildTreeOnInstanceChanges=false;Batch->RegisterComponent();
    Batch->AddInstances(Instances,false,true,false);Batch->BuildTreeIfOutdated(false,true);Batch->MarkRenderStateDirty();
    UE_LOG(LogTemp,Display,TEXT("Low grass volume: %d terrain-aligned low curved tufts, %d/%d/%d triangles per tuft LOD; terrain unchanged."),
        Instances.Num(),Near.Triangles().Num(),Play.Triangles().Num(),Far.Triangles().Num());
}
int32 ASiegeGameMode::CreateMeadowTrees(TArray<FVector2f>& Occupied, TArray<float>& WoodlandRadii) {
    constexpr int32 Variants=3;
    constexpr int32 ModelCount = Variants + UE_ARRAY_COUNT(WoodlandForms);
    TArray<FTransform> Trees[ModelCount];
    FRandomStream Random(621409);
    auto PlaceTree=[&](FVector2f At,float LocalSpacing=0.f) {
        if(!HighlandFootprint(At,230.f)||!CanGrowAt(At,230.f)) return false;
        const float Spacing=LocalSpacing>0?LocalSpacing:FMath::Abs(At.Y)-Edge(At.X,At.Y>0?1:-1)>1100?440.f:710.f;
        if(Occupied.ContainsByPredicate([&](FVector2f Other){return FVector2f::DistSquared(Other,At)<FMath::Square(Spacing);})) return false;
        const float Scale=Random.FRandRange(.84f,1.06f);
        const int32 Species=Occupied.Num()%Variants;
        Trees[Species].Emplace(FRotator(0,Random.FRandRange(0.f,360.f),0),
            WorldAt(At.X,At.Y,-3),FVector(Scale,Scale,Scale*Random.FRandRange(.94f,1.10f)));
        Occupied.Add(At);
        return true;
    };
    // Anchor scattered trees on the actual playable terraces first; an even
    // scatter across distant terrain can leave the whole main view treeless.
    for(int32 Side:{-1,1}) for(int32 Site=0;Site<6;++Site) {
        const float AnchorX=440+Site*855.f;
        for(int32 Attempt=0;Attempt<12;++Attempt) {
            const float X=AnchorX+Random.FRandRange(-180.f,180.f);
            const float Y=Side*(Edge(X,Side)+Random.FRandRange(990.f,1360.f));
            if(PlaceTree(FVector2f(X,Y))) break;
        }
    }
    for(int32 Row=5;Row<VegetationRows-4;Row+=8) for(int32 Col=5;Col<VegetationColumns-4;Col+=8) {
        FVector2f At=VegetationCellCenter(Row*VegetationColumns+Col);
        At+=FVector2f(Random.FRandRange(-255.f,255.f),Random.FRandRange(-255.f,255.f));
        if(FMath::Abs(At.Y)-Edge(At.X,At.Y>0?1:-1)<1050)continue;
        if(Random.FRand()>.88f) continue;
        PlaceTree(At);
    }
    // A few staggered trees join the existing crowns at the entrance. Test
    // each footprint and existing trunk spacing instead of planting a row.
    int32 GroveTrees=0;
    for(const FVector2f At:{FVector2f(-430,1280),FVector2f(-190,1860),FVector2f(100,1450),
        FVector2f(-580,1730),FVector2f(-300,2110)}) {
        if(PlaceTree(At,470.f)&&++GroveTrees>=3)break;
    }
    // Find remaining pockets of level, sand-free turf between existing crowns.
    // Independent randomness leaves the rest of the map's tree layout intact.
    FRandomStream GroveScatter(482719);
    for(int32 Attempt=0;Attempt<100&&GroveTrees<3;++Attempt) {
        const FVector2f At(-220+GroveScatter.FRandRange(-480.f,480.f),1510+GroveScatter.FRandRange(-620.f,620.f));
        if(SiegeEntranceGrove::Weight(At)<.18f)continue;
        if(PlaceTree(At,440.f))++GroveTrees;
    }
    UE_LOG(LogTemp,Display,TEXT("Entrance grove: %d additional spaced trees on the near-side green terrace."),GroveTrees);

    // Fill the outer woodland after placing the original trees, so the
    // scattered trees around the central lanes keep their positions.
    const int32 OriginalCount = Occupied.Num();
    auto* WoodlandMaterial = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/Materials/M_WoodlandLeaf_R1.M_WoodlandLeaf_R1"));
    check(WoodlandMaterial);
    UStaticMesh* WoodlandMeshes[UE_ARRAY_COUNT(WoodlandForms)] = {};
    float ModelRadii[UE_ARRAY_COUNT(WoodlandForms)] = {};
    for (int32 Model = 0; Model < UE_ARRAY_COUNT(WoodlandForms); ++Model) {
        auto* Mesh = WoodlandTreeAsset(Model, WoodlandMaterial);
        if (!Mesh) UE_LOG(LogTemp, Fatal, TEXT("Missing woodland mesh %s."), WoodlandForms[Model].Name);
        WoodlandMeshes[Model] = Mesh;
        const auto& LODs = Mesh->GetRenderData()->LODResources;
        UE_LOG(LogTemp, Display, TEXT("Woodland mesh %s has %u/%u/%u triangles."),
            WoodlandForms[Model].Name, LODs[0].GetNumTriangles(), LODs[1].GetNumTriangles(), LODs[2].GetNumTriangles());
        float RadiusSquared = 0.f;
        for (const auto& LOD : LODs) {
            const auto& Positions = LOD.VertexBuffers.PositionVertexBuffer;
            for (uint32 V = 0; V < Positions.GetNumVertices(); ++V) {
                RadiusSquared = FMath::Max(RadiusSquared, Positions.VertexPosition(V).SizeSquared2D());
            }
        }
        ModelRadii[Model] = FMath::Sqrt(RadiusSquared);
    }
    FRandomStream Woodland(914993);
    int32 WoodlandCounts[UE_ARRAY_COUNT(WoodlandSites)] = {};
    struct FWoodlandTree { FVector2f Position; float Density; int32 Site; };
    TArray<FWoodlandTree> Candidates;
    FVegetationPatch PlantedSites[UE_ARRAY_COUNT(WoodlandSites)];
    const auto FitsWoodland = [&](FVector2f At, float Footprint) {
        const int32 Side = At.Y > 0 ? 1 : -1;
        return FMath::Abs(At.Y) - Edge(At.X, Side) > 1040.f && HighlandFootprint(At, Footprint)
            && CanGrowAt(At, Footprint, 37.f);
    };
    const auto PlantWoodlandTree = [&](FVector2f At, int32 Model, float Radius, float HeightScale, int32 Site) {
        const float Breadth = Radius / ModelRadii[Model];
        Trees[Variants + Model].Emplace(FRotator(0, Woodland.FRandRange(0.f, 360.f), 0),
            WorldAt(At.X, At.Y, -9), FVector(Breadth, Breadth, HeightScale));
        Occupied.Add(At);
        WoodlandRadii.Add(Radius);
        ++WoodlandCounts[Site];
    };
    constexpr float Step = 142.f;
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(WoodlandSites); ++Index) {
        FVegetationPatch Site = WoodlandSites[Index];
        float BestSuitability = -1.f;
        // The nominal location picks a sector of the map. Center each stand
        // on a usable stretch of its green turf rather than clipping it into
        // scattered fragments where sand or steep ground divides the sector.
        for (int32 Y = -2; Y <= 2; ++Y) for (int32 X = -3; X <= 3; ++X) {
            const FVector2f Center = WoodlandSites[Index].Center + FVector2f(X * 185.f, Y * 200.f);
            float Suitability = -.23f * float(FMath::Abs(X) + FMath::Abs(Y));
            for (int32 Row = -2; Row <= 2; ++Row) for (int32 Col = -2; Col <= 2; ++Col) {
                if (Col*Col+Row*Row > 7) continue;
                const FVector2f At = Center + FVector2f(Col*.35f, Row*.35f) * Site.Extent;
                if (FitsWoodland(At, 200.f)) Suitability += Col*Col+Row*Row <= 2 ? 1.45f : 1.f;
            }
            if (Suitability > BestSuitability) {
                BestSuitability = Suitability;
                Site.Center = Center;
            }
        }
        PlantedSites[Index] = Site;
        const FVector2f Bounds = Site.Extent * 1.27f + FVector2f(0.f, FMath::Abs(Site.Slant) * Site.Extent.X);
        for (float Y = -Bounds.Y; Y <= Bounds.Y; Y += Step) {
            for (float X = -Bounds.X; X <= Bounds.X; X += Step) {
                const FVector2f At = Site.Center + FVector2f(X + Woodland.FRandRange(-43.f, 43.f),
                    Y + Woodland.FRandRange(-43.f, 43.f));
                const float Density = VegetationPatchWeight(At, Site);
                if (Density > .27f && Woodland.FRand() < FMath::Lerp(.52f, 1.f, Density)) {
                    Candidates.Add({At, Density, Index});
                }
            }
        }
    }
    Candidates.StableSort([](const FWoodlandTree& A, const FWoodlandTree& B) { return A.Density > B.Density; });
    for (const FWoodlandTree& Candidate : Candidates) {
        const FVector2f At = Candidate.Position;
        const float Spacing = FMath::Lerp(242.f, 132.f, Candidate.Density);
        if (Occupied.ContainsByPredicate([&](FVector2f Other) {
            return FVector2f::DistSquared(Other, At) < FMath::Square(Spacing);
        })) continue;

        const float Type = Woodland.FRand();
        const int32 Species = Type < .68f ? 0 : 1;
        const float Breadth = Woodland.FRandRange(.96f, 1.29f) * FMath::Lerp(.96f, 1.12f, Candidate.Density);
        const float Footprint = 185.f * Breadth;
        if (!FitsWoodland(At, Footprint)) continue;
        const float HeightScale = Woodland.FRandRange(.82f, 1.19f);
        PlantWoodlandTree(At, Species, Footprint, HeightScale, Candidate.Site);
    }
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(WoodlandSites); ++Index) {
        const FVegetationPatch& Site = PlantedSites[Index];
        int32 Infill = 0;
        constexpr float FillStep = 104.f;
        for (float Y = -Site.Extent.Y; Y <= Site.Extent.Y; Y += FillStep) {
            for (float X = -Site.Extent.X; X <= Site.Extent.X; X += FillStep) {
                const FVector2f At = Site.Center + FVector2f(X + Woodland.FRandRange(-30.f,30.f),
                    Y + Woodland.FRandRange(-30.f,30.f));
                if (VegetationPatchWeight(At, Site) < .56f) continue;
                if (Occupied.ContainsByPredicate([&](FVector2f Other) {
                    return FVector2f::DistSquared(At, Other) < FMath::Square(111.f);
                })) continue;
                int32 Neighbors = 0;
                float Coverage = 0.f;
                for (int32 I = OriginalCount; I < Occupied.Num(); ++I) {
                    const float CrownDistance = FVector2f::Distance(At, Occupied[I]);
                    const float Radius = WoodlandRadii[I - OriginalCount];
                    Neighbors += CrownDistance < Radius + 87.f ? 1 : 0;
                    Coverage += 1.f - FMath::SmoothStep(Radius*.56f, Radius, CrownDistance);
                }
                if (Neighbors < 2 || Coverage >= .79f) continue;
                const float Radius = Woodland.FRandRange(120.f, 151.f);
                if (!FitsWoodland(At, Radius)) continue;
                PlantWoodlandTree(At, 2, Radius, Woodland.FRandRange(.94f, 1.27f), Index);
                ++Infill;
            }
        }
        UE_LOG(LogTemp, Display, TEXT("Woodland stand %d: %d trees, including %d lower crowns."),
            Index + 1, WoodlandCounts[Index], Infill);
    }
    for(int32 Variant=0;Variant<ModelCount;++Variant) {
        if (Trees[Variant].IsEmpty()) continue;
        const bool InWoodland = Variant >= Variants;
        auto* Material=UMaterialInstanceDynamic::Create(InWoodland ? WoodlandMaterial : CoverShrubMaterial->Parent.Get(),this);
        if (!InWoodland) Material->CopyInterpParameters(CoverShrubMaterial);
        Material->SetScalarParameterValue(TEXT("WindScale"),InWoodland ? 2.3f : Variant==2 ? 2.1f : 3.f);
        Material->SetScalarParameterValue(TEXT("Tree"),Variant+1.f);
        Resources.Add(Material);
        UStaticMesh* Mesh = nullptr;
        if (InWoodland) {
            Mesh = WoodlandMeshes[Variant - Variants];
        } else {
            FMeshDescription Near,Play,Far;
            MeadowTreeMesh(Near,Variant,0);MeadowTreeMesh(Play,Variant,1);MeadowTreeMesh(Far,Variant,2);
            Mesh=NewObject<UStaticMesh>(this);
            Mesh->GetStaticMaterials().Add(FStaticMaterial(Material));
            UStaticMesh::FBuildMeshDescriptionsParams Params;Params.bFastBuild=true;Params.bBuildSimpleCollision=false;Params.bAllowCpuAccess=true;
            if(!Mesh->BuildFromMeshDescriptions({&Near,&Play,&Far},Params)) continue;
            IncludeFoliageLODBounds(Mesh);
            Mesh->GetRenderData()->ScreenSize[0].Default=1.f;
            Mesh->GetRenderData()->ScreenSize[1].Default=.12f;
            Mesh->GetRenderData()->ScreenSize[2].Default=.054f;
        }
        Resources.Add(Mesh);
        auto* Batch=NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
        Batch->ComponentTags.Add(TEXT("MeadowPlant"));Batch->ComponentTags.Add(TEXT("MeadowTree"));
        Batch->SetStaticMesh(Mesh);Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        if (InWoodland) Batch->SetMaterial(0,Material);
        Batch->SetCanEverAffectNavigation(false);Batch->SetCastShadow(true);Batch->SetReceivesDecals(false);
        Batch->NumCustomDataFloats=1;
        Batch->SetWorldPositionOffsetDisableDistance(11000);Batch->bAutoRebuildTreeOnInstanceChanges=false;
        Batch->RegisterComponent();Batch->AddInstances(Trees[Variant],false,true,false);
        for(int32 I=0;I<Trees[Variant].Num();++I) {
            FRandomStream& ColorRandom = InWoodland ? Woodland : Random;
            const float Shade = (Variant % Variants + ColorRandom.FRandRange(.1f,.9f)) / 3.f;
            Batch->SetCustomDataValue(I, 0, InWoodland ? 1.f + Shade : Shade, false);
        }
        Batch->BuildTreeIfOutdated(false,true);Batch->MarkRenderStateDirty();
    }
    UE_LOG(LogTemp,Display,TEXT("Meadow trees: %d wind-animated trees, %d crown shapes."),Occupied.Num(),ModelCount);
    return OriginalCount;
}

void ASiegeGameMode::CheckVegetation(int32& SandOverlaps,int32& BlockedOverlaps,int32& LowlandOverlaps,int32& Trees,int32& RockVariants) const {
    SandOverlaps=0;BlockedOverlaps=0;LowlandOverlaps=0;Trees=0;RockVariants=0;
    TInlineComponentArray<UInstancedStaticMeshComponent*> Batches(this);
    for(const auto* Batch:Batches) {
        if(Batch->ComponentHasTag(TEXT("MeadowStone"))&&Batch->GetInstanceCount()>0) ++RockVariants;
        if(!Batch->ComponentHasTag(TEXT("MeadowPlant"))) continue;
        if(Batch->ComponentHasTag(TEXT("MeadowTree"))) Trees+=Batch->GetInstanceCount();
        const auto& Vertices=Batch->GetStaticMesh()->GetRenderData()->LODResources[0].VertexBuffers.PositionVertexBuffer;
        for(int32 I=0;I<Batch->GetInstanceCount();++I) {
            FTransform Transform;Batch->GetInstanceTransform(I,Transform,true);
            bool Sand=false,BlockedSite=false,Lowland=false;
            // Validate actual transformed mesh vertices, including foliage
            // leaning down a slope, independently of the placement radius.
            for(uint32 V=0;V<Vertices.GetNumVertices();++V) {
                const FVector At=Transform.TransformPosition(FVector(Vertices.VertexPosition(V)));
                Sand|=GroundCoverAt(At.X,At.Y).A>=.45f;
                Lowland|=!HighlandFootprint(FVector2f(At.X,At.Y),0);
                BlockedSite|=FMath::Abs(At.Y-RoadCenter(At.X))<200.f || Pads.ContainsByPredicate([&](const FSiegePad& Pad) {
                    return FMath::Abs(At.X-Pad.Position.X)<105 && FMath::Abs(At.Y-Pad.Position.Y)<105;
                });
                if(Sand&&BlockedSite&&Lowland) break;
            }
            SandOverlaps+=Sand?1:0;BlockedOverlaps+=BlockedSite?1:0;LowlandOverlaps+=Lowland?1:0;
        }
    }
}
