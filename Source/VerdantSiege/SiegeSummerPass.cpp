#include "SiegeWorld.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RotationMatrix.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"

namespace {
struct FTerraceSite { float X, Y, Rise; };
constexpr FTerraceSite PadGroups[] = {
    {690,-1060,242}, {2220,-1050,276}, {5030,-1020,258},
    {1050,1030,224}, {2570,1055,251}, {5440,1010,235}
};
const FVector2f PadOffsets[] = {{-247,-39},{245,-35},{0,44}};

float RoadGrade(float X) {
    return -82.f+12.f*FMath::Sin(X*.00114f)+7.f*FMath::Sin(X*.0027f);
}

struct FHighlandMass {
    float X,Y,Along,Across,Rise;
};

constexpr FHighlandMass Highlands[] = {
    {465,-2480,1370,920,245}, {3160,-2510,1570,1050,430}, {5790,-2730,1630,1260,325},
    {690,-3890,1330,1060,295}, {3550,-3950,1590,1130,410}, {6270,-3990,1600,1220,355}
};

struct FCliffStratum {
    int32 Model;
    float X,Y,ToeZ;
    FVector CrownDelta;
    float Width,Depth,Yaw;
};

// Set the main masses first. The thinner faces key into their flanks at the
// same dip, and the low blocks sit inside the base of each outcrop.
const FCliffStratum CliffStrata[] = {
    // West spur. The taller crown stands back from the broken shoulder.
    {1,  130,-2160,-204,{181,-268,1205},1030,805, 18},
    {3,  544,-2200,-158,{280,-200,1430}, 564,466,-22},
    {2,  724,-2070,-143,{206,-164, 836}, 694,441, 47},
    {0,  409,-1915,-139,{160,-204, 820}, 388,357, 96},
    {4,  730,-1760,-108,{180,-166, 289}, 692,467,-34},
    {2, -285,-1980,-129,{168,-142, 590}, 672,527,-60},
    {5,  951,-1882, -83,{119,-141, 216}, 431,263,112},

    // Centre. A diagonal blade runs from a broad spur to the upper face.
    {1, 2660,-2285,-172,{176,-242, 955}, 984,765,-27},
    {2, 3020,-2460,-208,{262,-239,1184}, 876,762, 62},
    {0, 2710,-1980,-136,{168,-194, 751}, 485,423,110},
    {3, 2438,-2044,-139,{175,-189, 612}, 469,322,-65},
    {4, 2385,-2088,-153,{134,-114, 302}, 617,527,129},
    {5, 2580,-1770, -82,{187,-228, 283}, 575,342,-32},
    {3, 3870,-2380,-198,{247,-216,1510}, 829,651, 32},
    {1, 4055,-2135,-177,{242,-199,1190}, 825,670, 59},
    {0, 3800,-2097,-131,{165,-142, 869}, 438,422,-26},
    {2, 4410,-2330,-153,{157,-162, 712}, 613,495,109},
    {3, 2805,-1850,  36,{1190,-382,810}, 292,300,-25},
    {0, 2869,-1839,-113,{346,-145, 483}, 365,318, 44},
    {5, 3425,-2100,-156,{124,-155, 328}, 728,632, 26},
    {4, 3310,-1775,-128,{147,-103, 134}, 485,265, 59},
    {4, 4060,-1828,-119,{-101,-207,299}, 687,508, 54},
    {5, 4342,-1935, -82,{223,-154, 209}, 453,343,112},

    // East shoulder. The ridge bends into the woods and descends in steps.
    {2, 5465,-2190,-164,{-190,-219,1265},861,647,-45},
    {1, 5580,-1970,-176,{-132,-193, 747},741,639, 16},
    {0, 5910,-2230,-152,{-206,-201,1008},536,429, 84},
    {3, 6240,-2360,-163,{-142,-245,1146},733,611, 31},
    {4, 5195,-1805,-113,{-157,-155, 328},653,454,-58},
    {5, 5620,-1768, -82,{-221,-117, 230},530,369, 64},
    {2, 6590,-2470,-143,{-137,-126, 710},809,583, 94},

    // The backs of the three ridges step away from the playable valley.
    {1,  385,-2885,-204,{181,-298,1030},1160,935, 42},
    {2,  928,-3285,-220,{160,-292, 892},1030,900, 16},
    {4,  416,-3725,-159,{152,-206, 406},1100,715,204},
    {5, 1030,-3945,-148,{112,-236, 355}, 942,695, 36},
    {2, 3235,-3130,-231,{221,-238,1115},1140,926, 40},
    {1, 3845,-3260,-220,{193,-299,1080},1160,945, 62},
    {3, 3800,-3875,-207,{215,-272, 894}, 932,872, 18},
    {4, 3185,-4080,-185,{206,-176, 386},1060,840,171},
    {5, 4360,-3845,-162,{127,-204, 417}, 880,846, 52},
    {1, 5925,-3080,-190,{-131,-245,932},1110,876,-24},
    {3, 6490,-3230,-231,{-141,-229,975},1090,845, 40},
    {2, 6340,-3880,-229,{-157,-246,826},1050,830, 66},
    {4, 6865,-3840,-145,{-109,-207,350}, 945,715,104},

};

// Top elevations meet between adjoining slabs. The lower faces stay buried
// in the bedrock that continues beneath the exposed steps.
struct FShelfSlab {
    int32 Model;
    float X,Y,Top,Width,Depth,Thickness,Yaw,Pitch,Roll;
};

constexpr FShelfSlab NearShelves[] = {
    {4,   85,1240,185, 720,555,155,184, 2,-2},
    {5,  590,1195,201, 753,587,169,196,-3, 1},
    {4, 1095,1300,210, 778,566,173,170, 2, 2},
    {5,  320,1470,259, 913,655,225,184,-3,-1},
    {4,  970,1495,268, 927,637,218,156, 2, 1},
    {4,  210,1735,338, 820,680,265,195, 3,-2},
    {5,  825,1735,350, 978,687,276,175, 1, 3},
    {4,  680,1980,387,1000,645,253,193,-2,-1},

    {5, 2360,1290,184, 650,505,154,168, 1, 2},
    {4, 2795,1190,195, 770,570,162,183, 3,-1},
    {5, 3330,1185,205, 810,585,168,177,-1, 2},
    {4, 3890,1300,213, 703,539,177,154, 1, 2},
    {4, 2515,1475,247, 769,595,212,198, 2,-2},
    {5, 3010,1390,253, 890,607,222,168,-2,-1},
    {4, 3590,1420,262, 987,617,218,188, 1, 2},
    {5, 2680,1665,308, 791,632,235,174,-1,-2},
    {4, 3240,1610,319, 923,633,241,158, 2, 2},
    {5, 3770,1675,329, 879,617,251,189,-2, 0},
    {4, 2890,1930,408, 880,667,267,176, 1,-2},
    {5, 3480,1855,420,1040,686,289,195,-1, 3},
    {4, 3655,2100,450,1030,717,309,172, 2,-1},

    {4, 5005,1555,218, 750,536,177,198, 2, 2},
    {5, 5500,1435,217, 802,579,184,180,-2, 2},
    {4, 6060,1510,229, 778,570,202,162, 2,-1},
    {5, 5220,1770,295, 853,603,222,159,-2,-2},
    {4, 5785,1695,301, 961,621,234,189, 3, 1},
    {5, 6205,1800,311, 690,562,259,176,-1, 2},
    {4, 5375,2005,382, 935,620,267,196, 1, 2},
    {5, 5930,1985,398, 959,676,275,171,-1,-2}
};

// Hand-shaped limits of the exposed rock beneath the fitted slabs.
struct FBedSection { float X,Front,Back,Lift; };
constexpr FBedSection WestBed[]={
    {-215,1540,1660,0},{48,1108,1810,28},{490,1045,2075,44},
    {885,1112,2215,56},{1255,1160,1945,39},{1530,1530,1665,0}
};
constexpr FBedSection CentreBed[]={
    {2120,1540,1665,0},{2390,1207,1965,30},{2740,1095,2208,47},
    {3205,1020,2329,59},{3635,1098,2410,56},{3950,1218,2090,35},
    {4215,1500,1720,0}
};
constexpr FBedSection EastBed[]={
    {4660,1625,1735,0},{4950,1395,2020,34},{5390,1275,2255,50},
    {5780,1280,2350,58},{6145,1402,2170,39},{6470,1680,1880,0}
};

float FittedBedHeight(float X,float Y,float Ground) {
    if(Y<1020.f||Y>2410.f)return Ground;
    for(TConstArrayView<FBedSection> Bed:{TConstArrayView<FBedSection>(WestBed),
            TConstArrayView<FBedSection>(CentreBed),TConstArrayView<FBedSection>(EastBed)}) {
        if(X<=Bed[0].X||X>=Bed.Last().X)continue;
        for(int32 I=1;I<Bed.Num();++I) {
            const FBedSection& A=Bed[I-1];
            const FBedSection& B=Bed[I];
            if(X>B.X)continue;
            const float Along=(X-A.X)/(B.X-A.X);
            const float Front=FMath::Lerp(A.Front,B.Front,Along);
            const float Back=FMath::Lerp(A.Back,B.Back,Along);
            const float Across=(Y-Front)/(Back-Front);
            if(Across<=0.f||Across>=1.f)return Ground;
            const float Margin=FMath::Min(X-Bed[0].X,Bed.Last().X-X);
            const float Mask=FMath::SmoothStep(0.f,150.f,Margin)*FMath::SmoothStep(0.f,.10f,Across)*
                (1.f-FMath::SmoothStep(.86f,1.f,Across));
            const float Height=151.f+FMath::Lerp(A.Lift,B.Lift,Along)*.14f+
                58.f*FMath::SmoothStep(.17f,.26f,Across)+60.f*FMath::SmoothStep(.34f,.45f,Across)+
                93.f*FMath::SmoothStep(.55f,.70f,Across);
            return FMath::Lerp(Ground,Height,Mask);
        }
    }
    return Ground;
}

constexpr const TCHAR* RockMeshes[] = {
    TEXT("Cliffs/cliff_01"), TEXT("Cliffs/cliff_02"),
    TEXT("Cliffs/split_cliff_01"), TEXT("Cliffs/split_cliff_02"),
    TEXT("Ground_Cliffs/ground_cliff_01"), TEXT("Ground_Cliffs/ground_cliff_02"),
    TEXT("Medium_Rocks/rock_01"), TEXT("Medium_Rocks/rock_02"), TEXT("Medium_Rocks/rock_03"),
    TEXT("Small_Rocks/small_rock_01"), TEXT("Small_Rocks/small_rock_02"),
    TEXT("Small_Rocks/small_rock_03")
};
}

FVector2f ASiegeGameMode::SummerPadSite(int32 Index) const {
    static_assert(UE_ARRAY_COUNT(PadGroups)*UE_ARRAY_COUNT(PadOffsets)==MissionPadCount);
    const FTerraceSite& Group=PadGroups[Index/UE_ARRAY_COUNT(PadOffsets)];
    const int32 Slot=Index%UE_ARRAY_COUNT(PadOffsets);
    const FVector2f Offset=PadOffsets[Slot];
    const float X=Group.X+Offset.X;
    const float Side=FMath::Sign(Group.Y);
    const float Center=SummerAsphaltHalfWidth+188.f+(FMath::Abs(Group.Y)-1035.f)*.30f;
    return FVector2f(X,RoadCenter(X)+Side*(Center+Offset.Y));
}

float ASiegeGameMode::SummerGroundHeight(float X,float Y) const {
    const float AcrossDistance=FMath::Max(0.f,FMath::Abs(Y)-SummerRoadWidening);
    const float Across=FMath::Sign(Y)*AcrossDistance;
    const FVector2D World(X,Across);
    const float Hills=FMath::PerlinNoise2D(World/850.0+FVector2D(7.5,24.4));
    const float Details=FMath::PerlinNoise2D(World/174.0+FVector2D(31.5,12.7));
    const float Camber=3.f*(1.f-FMath::SmoothStep(0.f,SummerAsphaltHalfWidth,FMath::Abs(Y)));
    const float Bank=FMath::SmoothStep(612.f,985.f,AcrossDistance+47.f*Hills+20.f*Details);
    const float Upland=FMath::SmoothStep(1310.f,2280.f,AcrossDistance+98.f*Hills);
    float Z=RoadGrade(X)+Camber+Bank*(222.f+37.f*Hills+11.f*Details)+Upland*(201.f+113.f*Hills);

    const float ShelfFoot=SummerAsphaltHalfWidth-SummerRoadWidening+14.f;
    if(AcrossDistance>ShelfFoot&&AcrossDistance<1420.f) {
        const float AcrossShelf=FMath::SmoothStep(ShelfFoot,ShelfFoot+31.f,AcrossDistance)*
            (1.f-FMath::SmoothStep(1190.f,1420.f,AcrossDistance));
        for(const FTerraceSite& Site:PadGroups) {
            if(Across*Site.Y<=0.f)continue;
            const float AlongShelf=1.f-FMath::SmoothStep(370.f,590.f,FMath::Abs(X-Site.X));
            const float Elevation=RoadGrade(Site.X)+Site.Rise;
            Z=FMath::Lerp(Z,Elevation,AcrossShelf*AlongShelf);
        }
    }
    if(AcrossDistance>1380.f) {
        float BackSlope=0.f;
        for(const FHighlandMass& Mass:Highlands) {
            const float RadiusSq=FMath::Square((X-Mass.X)/Mass.Along)+FMath::Square((Across-Mass.Y)/Mass.Across);
            BackSlope=FMath::Max(BackSlope,Mass.Rise*(1.f-FMath::SmoothStep(0.f,1.f,RadiusSq)));
        }
        Z+=BackSlope*FMath::SmoothStep(1380.f,1860.f,AcrossDistance);
    }
    return Across>0.f?FittedBedHeight(X,Across,Z):Z;
}

void ASiegeGameMode::CreateSummerScenery() {
    UHierarchicalInstancedStaticMeshComponent* RockBatches[UE_ARRAY_COUNT(RockMeshes)]{};
    FRandomStream Random(611802);
    int32 RockCount=0,RockDetailOverrides=0;
    auto BatchFor=[&](int32 Variant) {
        auto*& Batch=RockBatches[Variant];
        if(!Batch) {
            const FString MeshPath=RockMeshes[Variant];
            const FString Asset=TEXT("/Game/Cliff_Rock_Pack01/Meshes/")+MeshPath+TEXT(".")+FPaths::GetCleanFilename(MeshPath);
            UStaticMesh* Mesh=LoadObject<UStaticMesh>(nullptr,*Asset);
            checkf(Mesh,TEXT("Missing Summer Pass rock %s"),*Asset);
            Batch=NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
            Batch->SetStaticMesh(Mesh);
            Batch->SetMobility(EComponentMobility::Static);
            Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Batch->SetCanEverAffectNavigation(false);
            Batch->ComponentTags.Add(TEXT("SummerPassRock"));
            Batch->bAutoRebuildTreeOnInstanceChanges=false;
            if(Variant<6) {
                Batch->ComponentTags.Add(TEXT("SummerCliff"));
                Batch->SetForcedLodModel(1);
                auto* Surface=UMaterialInstanceDynamic::Create(Mesh->GetMaterial(0),this);
                // Tighten the repeating layers while keeping the baked cracks on their own UVs.
                constexpr float DetailFrequency=1.75f;
                for(const TCHAR* Name:{TEXT("ZL_Tile_BC"),TEXT("ZL_Tile_N"),TEXT("ZL_Tile_ORM"),
                        TEXT("RL_Tile_BC"),TEXT("RL_Tile_N")}) {
                    float Tile=0.f;
                    if(Surface->GetScalarParameterValue(FMaterialParameterInfo(Name),Tile)) {
                        Surface->SetScalarParameterValue(Name,Tile*DetailFrequency);
                        ++RockDetailOverrides;
                    }
                }
                for(const auto& [Name,Multiplier]:{TPair<const TCHAR*,float>{TEXT("ZL_NormalIntensity"),1.55f},
                        {TEXT("RL_NormalIntensity"),1.55f},{TEXT("UL_NormalIntensity"),1.30f}}) {
                    float Strength=0.f;
                    if(Surface->GetScalarParameterValue(FMaterialParameterInfo(Name),Strength))
                        Surface->SetScalarParameterValue(Name,Strength*Multiplier);
                }
                Resources.Add(Surface);
                Batch->SetMaterial(0,Surface);
            }
            Batch->RegisterComponent();
            if(Variant<6)Batch->SetTextureForceResidentFlag(true);
        }
        return Batch;
    };

    auto PlaceRock=[&](int32 Variant,float X,float Y,FRotator Rotation,FVector Scale,float CrownFraction) {
        auto* Batch=BatchFor(Variant);
        const FBox Bounds=Batch->GetStaticMesh()->GetBoundingBox().TransformBy(FTransform(Rotation,FVector::ZeroVector,Scale));
        const float HeightOffset=FMath::Lerp<float>(-Bounds.Max.Z,-Bounds.Min.Z,CrownFraction);
        Batch->AddInstance(FTransform(Rotation,WorldAt(X,Y,HeightOffset),Scale),true);
        ++RockCount;
    };

    auto PlaceCliff=[&](UHierarchicalInstancedStaticMeshComponent* Batch,const FBox& Bounds,const FTransform& Placement) {
        const FBox Footprint=Bounds.TransformBy(Placement);
        SummerRockFootprints.Emplace(FVector2D(Footprint.Min),FVector2D(Footprint.Max));
        Batch->AddInstance(Placement,true);
        ++RockCount;
    };

    for(const FCliffStratum& Stratum:CliffStrata) {
        auto* Batch=BatchFor(Stratum.Model);
        const FBox Bounds=Batch->GetStaticMesh()->GetBoundingBox();
        const FVector Size=Bounds.GetSize();
        const FVector Scale(Stratum.Width/Size.X,Stratum.Depth/Size.Y,Stratum.CrownDelta.Size()/Size.Z);
        const float Y=Stratum.Y+FMath::Sign(Stratum.Y)*SummerRoadWidening;
        const FVector Bed=WorldAt(Stratum.X,Y,Stratum.ToeZ);
        const auto Rotation=FRotationMatrix::MakeFromZX(Stratum.CrownDelta.GetSafeNormal(),
            FRotator(0,Stratum.Yaw,0).Vector()).ToQuat();
        const FVector LocalToe(Bounds.GetCenter().X,Bounds.GetCenter().Y,Bounds.Min.Z);
        PlaceCliff(Batch,Bounds,FTransform(Rotation,Bed-Rotation.RotateVector(LocalToe*Scale),Scale));
    }

    for(const FShelfSlab& Slab:NearShelves) {
        auto* Batch=BatchFor(Slab.Model);
        const FBox Bounds=Batch->GetStaticMesh()->GetBoundingBox();
        const FVector Size=Bounds.GetSize();
        const FVector Scale(Slab.Width/Size.X,Slab.Depth/Size.Y,Slab.Thickness/Size.Z);
        const FQuat Rotation=FRotator(Slab.Pitch,Slab.Yaw,Slab.Roll).Quaternion();
        const FVector LocalTop(Bounds.GetCenter().X,Bounds.GetCenter().Y,Bounds.Max.Z);
        const FVector Top(Slab.X,Slab.Y+SummerRoadWidening,Slab.Top);
        PlaceCliff(Batch,Bounds,FTransform(Rotation,Top-Rotation.RotateVector(LocalTop*Scale),Scale));
    }

    auto* BedMaterial=UMaterialInstanceDynamic::Create(RockMaterial->Parent,this);
    BedMaterial->CopyInterpParameters(RockMaterial);
    BedMaterial->SetScalarParameterValue(TEXT("RockOnly"),1.f);
    for(const auto& [Target,Source]:{TPair<FName,FName>{TEXT("Rock"),TEXT("ForestRock")},
            {TEXT("RockNormal"),TEXT("ForestRockNormal")},{TEXT("RockARM"),TEXT("ForestRockARM")}}) {
        BedMaterial->SetTextureParameterValue(Target,RockMaterial->K2_GetTextureParameterValue(Source));
    }
    Resources.Add(BedMaterial);

    auto PlaceBed=[&](TConstArrayView<FBedSection> Bed) {
        constexpr int32 Rows=42;
        TArray<FVector> Vertices,Normals;
        TArray<int32> Indices;
        auto AddSection=[&](float X,float Front,float Back) {
            const float EndMargin=FMath::Min(X-Bed[0].X,Bed.Last().X-X);
            for(int32 Row=0;Row<Rows;++Row) {
                const float Across=float(Row)/(Rows-1);
                const float Y=FMath::Lerp(Front,Back,Across)+SummerRoadWidening;
                const float Edge=FMath::Min(EndMargin,FMath::Min(Y-Front-SummerRoadWidening,Back+SummerRoadWidening-Y));
                const float Z=FMath::Lerp(-13.f,6.f,FMath::SmoothStep(0.f,95.f,Edge));
                Vertices.Add(WorldAt(X,Y,Z));
            }
        };
        for(int32 I=1;I<Bed.Num();++I) {
            const FBedSection& A=Bed[I-1];
            const FBedSection& B=Bed[I];
            const int32 Segments=FMath::CeilToInt((B.X-A.X)/35.f);
            for(int32 J=0;J<Segments;++J) {
                const float T=float(J)/Segments;
                AddSection(FMath::Lerp(A.X,B.X,T),FMath::Lerp(A.Front,B.Front,T),
                    FMath::Lerp(A.Back,B.Back,T));
            }
        }
        const FBedSection& End=Bed.Last();
        AddSection(End.X,End.Front,End.Back);

        Normals.SetNumZeroed(Vertices.Num());
        auto Triangle=[&](int32 A,int32 B,int32 C) {
            const FVector Normal=FVector::CrossProduct(Vertices[B]-Vertices[A],Vertices[C]-Vertices[A]);
            Normals[A]+=Normal; Normals[B]+=Normal; Normals[C]+=Normal;
            Indices.Append({A,C,B});
        };
        for(int32 Column=0;Column+Rows<Vertices.Num();Column+=Rows) {
            for(int32 Row=0;Row<Rows-1;++Row) {
                const int32 A=Column+Row,B=A+Rows,C=A+1,D=B+1;
                Triangle(A,B,C);
                Triangle(B,D,C);
            }
        }
        for(FVector& Normal:Normals)Normal.Normalize();
        auto* Mesh=NewObject<UProceduralMeshComponent>(this);
        Mesh->SetMobility(EComponentMobility::Static);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetCanEverAffectNavigation(false);
        Mesh->CreateMeshSection_LinearColor(0,Vertices,Indices,Normals,{},{},{},false);
        Mesh->SetMaterial(0,BedMaterial);
        Mesh->RegisterComponent();
    };

    PlaceBed(WestBed);
    PlaceBed(CentreBed);
    PlaceBed(EastBed);

    // Scree follows the breaks in the rock face and thins down each apron.
    const FVector2f Aprons[]={{-125,-1710},{776,-1625},{2440,-1700},{2860,-1590},
        {4030,-1650},{5175,-1620},{5680,-1705}};
    for(int32 Group=0;Group<UE_ARRAY_COUNT(Aprons);++Group) {
        const FVector2f Site=Aprons[Group];
        const float Side=FMath::Sign(Site.Y);
        for(int32 I=0;I<16;++I) {
            const float Run=Random.FRandRange(-65.f,260.f);
            const float X=Site.X+Random.FRandRange(-142.f,142.f)+Run*.29f;
            const float Y=Site.Y+Side*(SummerRoadWidening-Run);
            if(Pads.ContainsByPredicate([&](const FSiegePad& Pad) {
                return FVector::DistSquared2D(Pad.Position,FVector(X,Y,0.f))<FMath::Square(155.f);
            }))continue;
            const float Size=FMath::Lerp(1.15f,.46f,FMath::SmoothStep(-65.f,260.f,Run));
            const int32 Mesh=I<5?Random.RandRange(6,8):Random.RandRange(9,11);
            PlaceRock(Mesh,X,Y,FRotator(-16.f,Group*17.f+Random.FRandRange(-21.f,21.f),Side*14.f),
                FVector(Size,Size,Size*.82f),.54f);
        }
    }

    // Embedded fragments drift out of the roadside gravel in irregular groups.
    for(int32 Group=0;Group<44;++Group) {
        const float CenterX=Random.FRandRange(-1250.f,6550.f);
        const float Side=Group%2==0?1.f:-1.f;
        const float Offset=SummerAsphaltHalfWidth+Random.FRandRange(28.f,166.f);
        const int32 Count=Random.RandRange(3,8);
        for(int32 I=0;I<Count;++I) {
            const float X=CenterX+Random.FRandRange(-67.f,67.f);
            const float Y=RoadCenter(X)+Side*(Offset+Random.FRandRange(-18.f,33.f));
            const float Scale=Random.FRandRange(.35f,.83f);
            PlaceRock(Random.RandRange(9,11),X,Y,FRotator(0,Random.FRandRange(0.f,360.f),0),FVector(Scale),.52f);
        }
    }
    for(auto* Batch:RockBatches) {
        if(Batch)Batch->BuildTreeIfOutdated(false,true);
    }

    auto MakeTint=[&](FLinearColor Color) {
        auto* Material=UMaterialInstanceDynamic::Create(MetalMaterial->Parent,this);
        Material->SetVectorParameterValue(TEXT("Tint"),Color);
        Resources.Add(Material);
        return Material;
    };
    auto* Galvanized=MakeTint(FLinearColor(.24f,.27f,.26f));
    auto* Reflector=MakeTint(FLinearColor(.72f,.41f,.08f));
    struct FGuardrail { float X, Side; int32 Spans; };
    for(const FGuardrail Rail:{FGuardrail{1300,-1,3},FGuardrail{3430,1,7},FGuardrail{4075,-1,4}}) {
        auto Roadside=[&](float X,float Z){return WorldAt(X,Rail.Side*(SummerAsphaltHalfWidth+38.f)+RoadCenter(X),Z);};
        for(int32 I=0;I<=Rail.Spans;++I) {
            const float X=Rail.X+I*87.f;
            Piece(TEXT("Cube"),Roadside(X,22.f),FVector(.07,.08,.51),Galvanized);
            if(I%2==0)Piece(TEXT("Cube"),Roadside(X,43.f),FVector(.085,.108,.085),Reflector);
            if(I==Rail.Spans)continue;
            const FVector A=Roadside(X,37.f),B=Roadside(X+87.f,37.f);
            Piece(TEXT("Cube"),(A+B)*.5,FVector(FVector::Distance(A,B)*.0102,.076,.128),Galvanized,(B-A).Rotation());
        }
    }
    UE_LOG(LogTemp,Display,TEXT("Summer Pass scenery: %d cliff, ledge, boulder and gravel instances, %d stone tiling overrides."),
        RockCount,RockDetailOverrides);
}
