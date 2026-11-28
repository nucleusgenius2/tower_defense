#include "SiegeWorld.h"

#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RotationMatrix.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"

namespace {
enum EGroundPlant : uint8 { Bare, ShortGrass, Fescue, DryGrass, SpreadingShrub, LayeredShrub, TallShrub, PlantCount };
enum EMeadowBiome : uint8 { FreshMeadow, DryMeadow, Scrub, BiomeCount };

constexpr int32 CoverColumns = 104;
constexpr int32 CoverRows = 76;
constexpr float CoverCell = 60.f;
constexpr float CoverMinX = -720.f;
constexpr float CoverMinY = -2280.f;
TArray<FLinearColor> GroundBiomes;
TMap<FIntPoint, FLinearColor> ExtendedGroundBiomes;

FVector2f CoverCellCenter(int32 Cell) {
    return FVector2f(CoverMinX + (Cell % CoverColumns + .5f) * CoverCell,
                     CoverMinY + (Cell / CoverColumns + .5f) * CoverCell);
}

float Fields(FVector2f At, float Period, FVector2D Offset) {
    return FMath::PerlinNoise2D(FVector2D(At) / Period + Offset);
}

FLinearColor CoverTint(uint8 Cell) {
    if (!Cell) return FLinearColor(0, 0, 0, 1);
    switch (Cell >> 3) {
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
        Blend += CoverTint((Biome << 3) | ShortGrass) * Weight;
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

    FVertexInstanceID Vertex(FVector3f Position, FVector3f Normal, float Height, float Light, float Leaf) {
        const FVertexID ID = Mesh.CreateVertex();
        Attributes.GetVertexPositions()[ID] = Position;
        const FVertexInstanceID Instance = Mesh.CreateVertexInstance(ID);
        Attributes.GetVertexInstanceNormals()[Instance] = Normal;
        Attributes.GetVertexInstanceTangents()[Instance] =
            FVector3f::CrossProduct(FVector3f(0, 1, 0), Normal).GetSafeNormal();
        Attributes.GetVertexInstanceBinormalSigns()[Instance] = 1;
        Attributes.GetVertexInstanceUVs().Set(Instance, 0, FVector2f::ZeroVector);
        Attributes.GetVertexInstanceColors()[Instance] = FVector4f(FMath::Clamp(Height, 0.f, 1.f), Light, Leaf, 1);
        return Instance;
    }

    void Triangle(FVertexInstanceID A, FVertexInstanceID B, FVertexInstanceID C) {
        const FVertexInstanceID Corners[] = {A, C, B};
        Mesh.CreatePolygon(Group, Corners);
    }
};

// The dense, curved blades give the meadow a continuous-looking volume at
// gameplay scale. Keep most of the footprint when swapping to the cheap LOD.
void GrassMesh(FPlantGeometry& Geometry, FRandomStream& Random, uint8 Plant, int32 LOD) {
    const bool Tall = Plant == Fescue;
    const bool Meadow = Plant == DryGrass;
    const int32 Count[] = {43, 32, 22};
    const float SpreadRadius = Tall ? 39.f : Meadow ? 40.f : 33.f;
    for (int32 I = 0; I < Count[LOD]; ++I) {
        const float Angle = Random.FRandRange(0, 2 * PI);
        const FVector3f Along(FMath::Cos(Angle), FMath::Sin(Angle), 0);
        const FVector3f Across(-Along.Y, Along.X, 0);
        const float Spread = Random.FRandRange(2.f, SpreadRadius);
        const FVector3f Root = Along * Spread;
        const float Z = Random.FRandRange(23.f, 42.f) - Spread * .42f + (Tall ? 8.f : Meadow ? -3.f : 0.f);
        const float Width = Random.FRandRange(1.8f, 3.1f) * (LOD == 2 ? 1.32f : 1.f);
        const FVector3f Mid = Root + Along * (Z * .20f) + FVector3f(0, 0, Z * .61f);
        const FVector3f Tip = Root + Along * (Z * (Meadow ? .66f : .47f)) + FVector3f(0, 0, Z);
        const FVector3f Normal = (FVector3f::UpVector + Along * .48f).GetSafeNormal();
        const float Light = Random.FRandRange(.52f, 1.f);
        const auto A = Geometry.Vertex(Root - Across * Width, Normal, 0, Light, 1);
        const auto B = Geometry.Vertex(Root + Across * Width, Normal, 0, Light, 1);
        const auto C = Geometry.Vertex(Mid - Across * Width * .64f, Normal, Z * .61f / 30.f, Light, 1);
        const auto D = Geometry.Vertex(Mid + Across * Width * .64f, Normal, Z * .61f / 30.f, Light, 1);
        const auto E = Geometry.Vertex(Tip, Normal, Z / 30.f, Light, 1);
        if (LOD == 2) {
            Geometry.Triangle(A, B, D);
            Geometry.Triangle(A, D, E);
        } else {
            Geometry.Triangle(A, B, C); Geometry.Triangle(B, D, C); Geometry.Triangle(C, D, E);
        }
    }
}

// A bent leaf is opaque geometry. Several leaves on a twig create a dense
// spray. The gaps between sprays give the shrub an irregular outline.
void ShrubLeaf(FPlantGeometry& Geometry, FVector3f Root, FVector3f Tip, float Width,
               float PlantHeight, float Tone, float Twist, bool Folded) {
    const FVector3f Along = (Tip - Root).GetSafeNormal2D();
    const FVector3f Across(-Along.Y, Along.X, 0);
    const FVector3f Normal = (FVector3f::UpVector - Along * .31f + Across * Twist).GetSafeNormal();
    const FVector3f Left = FMath::Lerp(Root, Tip, .39f) + Across * Width + FVector3f(0, 0, -Twist * Width);
    const FVector3f Right = FMath::Lerp(Root, Tip, .57f) - Across * Width + FVector3f(0, 0, Twist * Width);
    auto LeafVertex = [&](FVector3f Position, float Light) {
        return Geometry.Vertex(Position, Normal, Position.Z / PlantHeight, Light, 1);
    };
    const auto A = LeafVertex(Root, Tone * .77f);
    const auto B = LeafVertex(Left, Tone * .87f);
    const auto C = LeafVertex(Tip, Tone);
    const auto D = LeafVertex(Right, Tone * .92f);
    if (Folded) {
        const FVector3f Crease = FMath::Lerp(Root, Tip, .48f) + FVector3f(0, 0, Width * .42f);
        const auto Ridge = LeafVertex(Crease, Tone);
        Geometry.Triangle(A, D, Ridge); Geometry.Triangle(D, C, Ridge);
        Geometry.Triangle(C, B, Ridge); Geometry.Triangle(B, A, Ridge);
    } else {
        Geometry.Triangle(A, D, B);
        Geometry.Triangle(D, C, B);
    }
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

void ShrubMesh(FPlantGeometry& Geometry, FRandomStream& Random, uint8 Plant, int32 LOD) {
    const bool Sprawling = Plant == SpreadingShrub;
    const bool Layered = Plant == LayeredShrub;
    const float PlantHeight = Sprawling ? 34.f : Layered ? 49.f : 65.f;
    const float WidthScale = Sprawling ? .57f : Layered ? .74f : .68f;
    const float Lean = Sprawling ? 15.f : Layered ? 9.f : 13.f;
    const int32 BranchCount = Sprawling ? 7 : Layered ? 8 : 7;
    const int32 Sprays = LOD == 0 ? 6 : LOD == 1 ? 5 : 4;
    const int32 Leaves = LOD == 0 ? 5 : LOD == 1 ? 5 : 4;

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
        for (int32 Spray = 0; Spray < Sprays; ++Spray) {
            const float T = FMath::Lerp(.25f, .95f, (Spray + BranchRandom.FRandRange(.22f, .79f)) / Sprays);
            const FVector3f Joint = BranchAt(T);
            const float Side = (Branch + Spray) % 2 ? -1.f : 1.f;
            const FVector3f Shoot = (Cross * (Side * BranchRandom.FRandRange(.56f, .99f)) + Along * .68f).GetSafeNormal();
            const FVector3f Lateral(-Shoot.Y, Shoot.X, 0);
            const FVector3f Fork = Joint + Shoot * BranchRandom.FRandRange(5.f, 14.f)
                + FVector3f(0, 0, BranchRandom.FRandRange(-4.f, 7.f));
            if (LOD < 2) {
                ShrubTwig(Geometry, Previous, Joint, FMath::Lerp(1.53f, .45f, T), PlantHeight);
            }
            if (LOD == 0) {
                ShrubTwig(Geometry, Joint, Fork, .67f, PlantHeight);
            }
            Previous = Joint;

            for (int32 Leaf = 0; Leaf < Leaves; ++Leaf) {
                const float Fan = BranchRandom.FRandRange(-1.30f, 1.30f);
                const float Length = BranchRandom.FRandRange(10.f, 20.f) * (LOD == 2 ? 1.12f : 1.f);
                const float Width = BranchRandom.FRandRange(3.1f, 5.8f) * (LOD == 2 ? 1.10f : 1.f);
                const FVector3f Root = FMath::Lerp(Joint, Fork, BranchRandom.FRandRange(.28f, 1.f))
                    + Lateral * BranchRandom.FRandRange(-4.f, 4.f)
                    + FVector3f(0, 0, BranchRandom.FRandRange(-5.f, 5.f));
                const FVector3f Tip = Root + (Shoot * FMath::Cos(Fan) + Lateral * FMath::Sin(Fan)) * Length
                    + FVector3f(0, 0, BranchRandom.FRandRange(-6.f, 6.f));
                const bool Folded = LOD == 0 && (Leaf == 0 || Leaf == 2);
                ShrubLeaf(Geometry, Root, Tip, Width, PlantHeight, Tone * BranchRandom.FRandRange(.78f, 1.04f),
                          BranchRandom.FRandRange(-.64f, .64f), Folded);
            }
        }
    }
}
void PlantMesh(FMeshDescription& Description, uint8 Plant, int32 LOD) {
    FPlantGeometry Geometry(Description);
    FRandomStream Random(3713 + Plant * 719);
    if (Plant <= DryGrass) GrassMesh(Geometry, Random, Plant, LOD);
    else ShrubMesh(Geometry, Random, Plant, LOD);
}

void PebbleMesh(FMeshDescription& Description, int32 Variant) {
    constexpr int32 Sides = 7;
    FPlantGeometry Geometry(Description);
    FRandomStream Random(5813 + Variant * 1709);
    FVertexInstanceID Rings[3][Sides];
    const float Radii[] = {.67f, 1.f, .57f};
    const float Heights[] = {-.52f, .07f, .62f};
    for (int32 I = 0; I < Sides; ++I) {
        const float Angle = 2 * PI * I / Sides + Random.FRandRange(-.14f, .14f);
        const FVector3f Along(FMath::Cos(Angle), FMath::Sin(Angle), 0);
        const float Radius = Random.FRandRange(.78f, 1.16f);
        for (int32 J = 0; J < 3; ++J) {
            const float Z = Heights[J] + Random.FRandRange(-.17f, .17f);
            const FVector3f P = Along * (Radius * Radii[J]) + FVector3f(.17f * Z, -.11f * Z, Z);
            const FVector3f Normal = FVector3f(P.X, P.Y, Z * 1.35f).GetSafeNormal();
            Rings[J][I] = Geometry.Vertex(P, Normal, 0, 1, 0);
        }
    }
    const auto Top = Geometry.Vertex(FVector3f(.17f,-.11f,.79f), FVector3f::UpVector, 0, 1, 0);
    const auto Bottom = Geometry.Vertex(FVector3f(0,0,-.62f), -FVector3f::UpVector, 0, 1, 0);
    for (int32 I = 0; I < Sides; ++I) {
        const int32 Next = (I + 1) % Sides;
        for (int32 J = 0; J < 2; ++J) {
            Geometry.Triangle(Rings[J][I], Rings[J][Next], Rings[J+1][I]);
            Geometry.Triangle(Rings[J][Next], Rings[J+1][Next], Rings[J+1][I]);
        }
        Geometry.Triangle(Rings[2][I], Rings[2][Next], Top);
        Geometry.Triangle(Rings[0][Next], Rings[0][I], Bottom);
    }
}
}

void ASiegeGameMode::PrepareGroundCover() {
    struct FCandidate { int32 Cell; float Density; uint8 Plant; };
    TArray<FCandidate> Regions[2][BiomeCount];
    GroundCoverCells.Init(Bare, CoverColumns * CoverRows);
    ExtendedGroundBiomes.Reset();
    GroundBiomes.SetNum(CoverColumns * CoverRows);
    for (int32 Cell = 0; Cell < GroundBiomes.Num(); ++Cell) {
        // An organic 2m transition around complete biome regions, independent
        // of where individual clumps of vegetation happen to grow.
        GroundBiomes[Cell] = BiomeBlendAt(CoverCellCenter(Cell));
    }
    const TArray<FTerraceStone> Rocks = TerraceStones(Pads);
    for (int32 Cell = 0; Cell < GroundCoverCells.Num(); ++Cell) {
        const FVector2f At = CoverCellCenter(Cell);
        if (FMath::Abs(At.Y - RoadCenter(At.X)) < 240.f ||
            (At.X > 4380 && FMath::Abs(At.Y) < 340)) continue;
        if (Pads.ContainsByPredicate([&](const FSiegePad& Pad) {
            return FMath::Abs(At.X - Pad.Position.X) < 158.f && FMath::Abs(At.Y - Pad.Position.Y) < 158.f;
        })) continue;
        if (Rocks.ContainsByPredicate([&](const FTerraceStone& Rock) {
            return FVector2f::DistSquared(Rock.Position, At) < FMath::Square(float(Rock.HalfSize.X) + 24.f);
        })) continue;

        const float CliffOffset = FMath::Abs(At.Y) - Edge(At.X, At.Y > 0 ? 1 : -1);
        const float DX = Height(At.X - 20, At.Y) - Height(At.X + 20, At.Y);
        const float DY = Height(At.X, At.Y - 20) - Height(At.X, At.Y + 20);
        const float SlopeLimit = CliffOffset > 55 && CliffOffset < 475 ? 10.f : 25.f;
        if (DX * DX + DY * DY > FMath::Square(SlopeLimit)) continue;

        const EMeadowBiome Biome = BiomeAt(At);
        const float FineGrowth = Fields(At, 280.f, FVector2D(-66.2, 24.9));
        const float Accent = Fields(At, 195.f, FVector2D(80.3, -30.1));
        uint8 Plant;
        if (Biome == DryMeadow) {
            Plant = Accent > .20f ? SpreadingShrub : FineGrowth < -.19f ? ShortGrass : DryGrass;
        } else if (Biome == Scrub) {
            Plant = Accent > .08f ? TallShrub : FineGrowth > .20f ? LayeredShrub : Fescue;
        } else {
            Plant = Accent > .19f ? LayeredShrub : FineGrowth > -.055f ? Fescue : ShortGrass;
        }
        const float Density = .73f * Fields(At, 705.f, FVector2D(29.1, -20.2))
            + .20f * Fields(At, 265.f, FVector2D(-21.4, 36.7))
            + .07f * Fields(At, 126.f, FVector2D(9.8, 87.4))
            + (CliffOffset > -165 && CliffOffset < 60 ? .045f : 0.f);
        Regions[CliffOffset > 110 ? 1 : 0][Biome].Add({Cell, Density, Plant});
    }

    int32 Total=0, Planted=0;
    int32 BiomeSizes[BiomeCount] = {};
    for (int32 Shelf = 0; Shelf < 2; ++Shelf) {
        for (uint8 Biome = FreshMeadow; Biome < BiomeCount; ++Biome) {
            TArray<FCandidate>& Region = Regions[Shelf][Biome];
            Region.Sort([](const auto& A, const auto& B) { return A.Density > B.Density; });
            const int32 Count = FMath::RoundToInt(Region.Num() * .40f);
            for (int32 I = 0; I < Count; ++I) GroundCoverCells[Region[I].Cell] = (Biome << 3) | Region[I].Plant;
            Total += Region.Num();
            Planted += Count;
            BiomeSizes[Biome] += Count;
        }
    }
    UE_LOG(LogTemp, Display, TEXT("Ground cover design: %d of %d grass cells, meadow %d, dry meadow %d, scrub %d."),
        Planted, Total, BiomeSizes[FreshMeadow], BiomeSizes[DryMeadow], BiomeSizes[Scrub]);
}

FLinearColor ASiegeGameMode::GroundCoverAt(float X, float Y) const {
    const float U = (X - CoverMinX) / CoverCell - .5f;
    const float V = (Y - CoverMinY) / CoverCell - .5f;
    const int32 Col = FMath::FloorToInt(U), Row = FMath::FloorToInt(V);
    const auto At = [&](int32 CX, int32 CY) {
        // Continue the exact same field outside the vegetation grid. A zero
        // mask here would expose a rectangular seam at maximum camera zoom.
        if (CX < 0 || CY < 0 || CX >= CoverColumns || CY >= CoverRows) {
            const FIntPoint Key(CX, CY);
            if (const FLinearColor* Existing = ExtendedGroundBiomes.Find(Key)) return *Existing;
            const FLinearColor Blend = BiomeBlendAt(FVector2f(CoverMinX + (CX + .5f) * CoverCell,
                                                             CoverMinY + (CY + .5f) * CoverCell));
            ExtendedGroundBiomes.Add(Key, Blend);
            return Blend;
        }
        return GroundBiomes[CY * CoverColumns + CX];
    };
    // Bilinear on the CPU, then baked into the terrain's existing vertex
    // color stream. There is no mask texture to sample during rendering.
    FLinearColor Cover = FMath::Lerp(FMath::Lerp(At(Col, Row), At(Col + 1, Row), U - Col),
                                    FMath::Lerp(At(Col, Row + 1), At(Col + 1, Row + 1), U - Col), V - Row);
    Cover.A = SandCoverageAt(X, Y, Cover);
    return Cover;
}

void ASiegeGameMode::CreateVegetation() {
    TArray<FTransform> Plants[PlantCount];
    TArray<float> PlantShade[PlantCount];
    const TArray<FTerraceStone> LargeRocks = TerraceStones(Pads);
    TArray<FTerraceStone> SmallRocks;
    FRandomStream Random(619731);
    for (int32 Cell = 0; Cell < GroundCoverCells.Num(); ++Cell) {
        const uint8 Packed = GroundCoverCells[Cell];
        if (!Packed) continue;
        const uint8 Plant = Packed & 7;
        const uint8 Biome = Packed >> 3;

        FVector2f At = CoverCellCenter(Cell);
        At.X += Random.FRandRange(-21.f, 21.f);
        At.Y += Random.FRandRange(-21.f, 21.f);
        const float Radius = Plant <= DryGrass ? 46.f : Plant == SpreadingShrub ? 51.f : 65.f;
        if (FMath::Abs(At.Y - RoadCenter(At.X)) < 205.f + Radius ||
            Pads.ContainsByPredicate([&](const FSiegePad& Pad) {
                return FMath::Abs(At.X - Pad.Position.X) < 109.f + Radius &&
                    FMath::Abs(At.Y - Pad.Position.Y) < 109.f + Radius;
            })) continue;

        const float DX = Height(At.X - 18, At.Y) - Height(At.X + 18, At.Y);
        const float DY = Height(At.X, At.Y - 18) - Height(At.X, At.Y + 18);
        const FVector Up = FVector(DX * .71, DY * .71, 36).GetSafeNormal();
        const float Yaw = Random.FRandRange(0, 2 * PI);
        const FQuat Rotation = FRotationMatrix::MakeFromZX(Up, FVector(FMath::Cos(Yaw), FMath::Sin(Yaw), 0)).ToQuat();
        const float Scale = Random.FRandRange(.80f, 1.17f);
        const FVector PlantScale(Scale * Random.FRandRange(.87f, 1.15f), Scale, Scale * Random.FRandRange(.80f, 1.12f));
        const float Shade = (Biome + Random.FRandRange(.02f, .98f)) / float(BiomeCount);
        bool OnSand = false;
        if (Plant > DryGrass) {
            for (const FVector2f Offset : {FVector2f(0,0), FVector2f(Radius*.7f,0),
                    FVector2f(-Radius*.7f,0), FVector2f(0,Radius*.7f), FVector2f(0,-Radius*.7f)}) {
                OnSand |= GroundCoverAt(At.X+Offset.X, At.Y+Offset.Y).A >= .54f;
            }
        }
        if (!OnSand) {
            Plants[Plant].Emplace(Rotation, WorldAt(At.X, At.Y, -1.8f), PlantScale);
            PlantShade[Plant].Add(Shade);
        }

        if (Random.FRand() < .028f && SmallRocks.Num() < 64) {
            const FVector2f RockAt = At + FVector2f(Random.FRandRange(-37.f, 37.f), Random.FRandRange(-37.f, 37.f));
            if (FMath::Abs(RockAt.Y - RoadCenter(RockAt.X)) > 239.f) {
                const FTerraceStone Rock{RockAt, FVector(Random.FRandRange(10.f, 24.f), Random.FRandRange(9.f, 16.f),
                                                       Random.FRandRange(7.f, 15.f)), Random.FRandRange(0.f, 360.f)};
                if (GroundCoverAt(RockAt.X, RockAt.Y).A < .46f) SmallRocks.Add(Rock);
            }
        }
    }

    for (uint8 Plant = ShortGrass; Plant < PlantCount; ++Plant) {
        FMeshDescription Near, Play, Far;
        PlantMesh(Near, Plant, 0);
        PlantMesh(Play, Plant, 1);
        PlantMesh(Far, Plant, 2);
        auto* Mesh = NewObject<UStaticMesh>(this);
        Resources.Add(Mesh);
        auto* Material = Plant <= DryGrass ? CoverGrassMaterial.Get() : CoverShrubMaterial.Get();
        Mesh->GetStaticMaterials().Add(FStaticMaterial(Material));
        UStaticMesh::FBuildMeshDescriptionsParams Params;
        Params.bFastBuild = true;
        Params.bBuildSimpleCollision = false;
        if (!Mesh->BuildFromMeshDescriptions({&Near, &Play, &Far}, Params)) continue;
        Mesh->GetRenderData()->ScreenSize[0].Default = 1.f;
        Mesh->GetRenderData()->ScreenSize[1].Default = .043f;
        Mesh->GetRenderData()->ScreenSize[2].Default = .019f;

        auto* Batch = NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
        Batch->SetStaticMesh(Mesh);
        Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Batch->SetCanEverAffectNavigation(false);
        Batch->SetCastShadow(Plant == TallShrub);
        Batch->SetReceivesDecals(false);
        Batch->NumCustomDataFloats = 1;
        Batch->SetCullDistances(8600, 11100);
        Batch->SetWorldPositionOffsetDisableDistance(8200);
        Batch->bAutoRebuildTreeOnInstanceChanges = false;
        Batch->RegisterComponent();
        Batch->AddInstances(Plants[Plant], false, true, false);
        for (int32 I = 0; I < Plants[Plant].Num(); ++I) {
            Batch->SetCustomDataValue(I, 0, PlantShade[Plant][I], false);
        }
        Batch->BuildTreeIfOutdated(false, true);
        Batch->MarkRenderStateDirty();
        UE_LOG(LogTemp, Display, TEXT("Ground cover plant %d: %d instances, %d/%d/%d triangles per mesh LOD."),
            Plant, Plants[Plant].Num(), Near.Triangles().Num(), Play.Triangles().Num(), Far.Triangles().Num());
    }

    CreateSandPebbles();

    auto* Stone = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Art/Rocks/Rock.Rock"));
    if (!Stone) return;
    const FBoxSphereBounds Bounds = Stone->GetBounds();
    const auto AddRocks = [&](TConstArrayView<FTerraceStone> Rocks, bool Boulders) {
        auto* Batch = NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
        Batch->SetStaticMesh(Stone);
        Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Batch->SetCanEverAffectNavigation(false);
        Batch->SetCastShadow(Boulders);
        Batch->SetCullDistances(8500, Boulders ? 12600 : 10500);
        Batch->bAutoRebuildTreeOnInstanceChanges = false;
        for (int32 I = 0; I < Stone->GetStaticMaterials().Num(); ++I) Batch->SetMaterial(I, RockMaterial);
        Batch->RegisterComponent();

        TArray<FTransform> Instances;
        Instances.Reserve(Rocks.Num());
        for (const FTerraceStone& Rock : Rocks) {
            if (GroundCoverAt(Rock.Position.X, Rock.Position.Y).A >= .46f) continue;
            const FVector Scaling = Rock.HalfSize / Bounds.BoxExtent;
            const FRotator Rotation(0, Rock.Yaw, 0);
            const FVector At = WorldAt(Rock.Position.X, Rock.Position.Y, Rock.HalfSize.Z * .43f);
            Instances.Emplace(Rotation, At - Rotation.RotateVector(Bounds.Origin * Scaling), Scaling);
        }
        Batch->AddInstances(Instances, false, true, false);
        Batch->BuildTreeIfOutdated(false, true);
        return Instances.Num();
    };
    const int32 SmallCount = AddRocks(SmallRocks, false);
    const int32 LargeCount = AddRocks(LargeRocks, true);
    UE_LOG(LogTemp, Display, TEXT("Scenery rocks: %d small in grass, %d boulders behind tower rows."),
        SmallCount, LargeCount);
    GroundCoverCells.Reset();
}

void ASiegeGameMode::CreateSandPebbles() {
    constexpr int32 Variants = 3;
    TArray<FTransform> Pebbles[Variants];
    FRandomStream Random(247119);
    for (int32 Cell = 0; Cell < GroundCoverCells.Num(); ++Cell) {
        const FVector2f At = CoverCellCenter(Cell) + FVector2f(Random.FRandRange(-27.f,27.f), Random.FRandRange(-27.f,27.f));
        const float Sand = GroundCoverAt(At.X, At.Y).A;
        if (Sand < .70f || FMath::Abs(At.Y - RoadCenter(At.X)) < 220.f ||
            ((At.X > 4380 || FMath::Abs(At.X-95) < 55.f) && FMath::Abs(At.Y) < 430.f)) continue;
        const float Density = FMath::Clamp(.27f + Fields(At, 260.f, FVector2D(42,71)), 0.f, .65f);
        if (Random.FRand() >= Density) continue;
        if (Pads.ContainsByPredicate([&](const FSiegePad& Pad) {
            return FMath::Abs(At.X-Pad.Position.X) < 121.f && FMath::Abs(At.Y-Pad.Position.Y) < 121.f;
        })) continue;

        const float DX = Height(At.X-12,At.Y)-Height(At.X+12,At.Y);
        const float DY = Height(At.X,At.Y-12)-Height(At.X,At.Y+12);
        if (DX*DX + DY*DY > FMath::Square(11.f)) continue;
        const float Size = 3.1f + FMath::Square(Random.FRand()) * 8.4f;
        const float Thickness = Size * Random.FRandRange(.5f,.76f);
        const float Yaw = Random.FRandRange(0,2*PI);
        const FVector Up = FVector(DX,DY,24).GetSafeNormal();
        const FQuat Rotation = FRotationMatrix::MakeFromZX(Up, FVector(FMath::Cos(Yaw),FMath::Sin(Yaw),0)).ToQuat();
        Pebbles[Random.RandRange(0,Variants-1)].Emplace(Rotation, WorldAt(At.X,At.Y,Thickness*.23f),
            FVector(Size, Size*Random.FRandRange(.64f,.96f), Thickness));
    }

    int32 Total = 0;
    for (int32 Variant = 0; Variant < Variants; ++Variant) {
        if (Pebbles[Variant].IsEmpty()) continue;
        FMeshDescription Description;
        PebbleMesh(Description, Variant);
        auto* Mesh = NewObject<UStaticMesh>(this);
        Resources.Add(Mesh);
        Mesh->GetStaticMaterials().Add(FStaticMaterial(SandPebbleMaterial.Get()));
        UStaticMesh::FBuildMeshDescriptionsParams Params;
        Params.bFastBuild = true;
        Params.bBuildSimpleCollision = false;
        if (!Mesh->BuildFromMeshDescriptions({&Description}, Params)) continue;
        auto* Batch = NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
        Batch->SetStaticMesh(Mesh);
        Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Batch->SetCanEverAffectNavigation(false);
        Batch->SetCastShadow(true);
        Batch->SetCullDistances(8100, 10800);
        Batch->bAutoRebuildTreeOnInstanceChanges = false;
        Batch->RegisterComponent();
        Batch->AddInstances(Pebbles[Variant], false, true, false);
        Batch->BuildTreeIfOutdated(false, true);
        Total += Pebbles[Variant].Num();
    }
    UE_LOG(LogTemp, Display, TEXT("Sand cover: %d sandstone pebbles across %d meshes."), Total, Variants);
}
