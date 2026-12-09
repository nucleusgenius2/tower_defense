#include "SiegeWorld.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RotationMatrix.h"
#include "Misc/Paths.h"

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
    {690,-3890,1330,1060,295}, {3550,-3950,1590,1130,410}, {6270,-3990,1600,1220,355},
    {5300,2510,1220,965,282}, {6350,2875,1190,1090,351}, {6100,1945,791,490,93}
};

struct FRidgeSection {
    float Station, Foot, Crest, Back, Rise;
};

// The west mountain has a broad bedrock face above the valley. The raised
// shoulder continues behind the camera and tapers into the background.
constexpr FRidgeSection WestSpur[] = {
    {-2200,2030,3250,6040,  0},
    {-1740,1780,3000,6260,260},
    {-1390,1620,2770,6620,466},
    {-1050,1510,2510,6790,634},
    { -700,1470,2410,6950,719},
    { -370,1490,2500,6920,741},
    {  -65,1500,2650,6740,670},
    {  260,1560,2775,6390,574},
    {  610,1640,2910,5770,411},
    {  985,1780,3070,5310,217},
    { 1370,2010,3200,4720, 79},
    { 1660,2230,3440,4290,  0}
};

// The central grass bank stays low. Its exposed shelves sit at different
// heights along the diagonal approach to the wooded shoulder.
constexpr FRidgeSection CentralBank[] = {
    {1900,2650,3330,4670,  0},
    {2320,2350,3030,4670, 85},
    {2720,2180,2890,4620,150},
    {3040,2070,2720,4570,207},
    {3350,1860,2400,4460,255},
    {3680,1740,2210,4250,228},
    {3990,1700,2120,4060,190},
    {4300,1595,2045,3870,112},
    {4720,1610,2080,3640,  0}
};

// This ridge runs across the map instead of along the road. Its crest
// bends west again beyond the lower edge of the gameplay view.
constexpr FRidgeSection CentralRearRidge[] = {
    {2220,2900,3650,4350,  0},
    {2580,2880,3730,4430,165},
    {2950,2960,3835,4570,396},
    {3360,3030,3960,4730,594},
    {3790,3140,4100,4870,684},
    {4270,3180,4210,4960,651},
    {4740,3080,4220,5080,603},
    {5250,2940,4140,5080,613},
    {5750,2800,3930,5100,541},
    {6390,2680,3750,4885,432},
    {7070,2600,3510,4700,248},
    {7830,2490,3330,4510,  0}
};

float RidgeHeight(TConstArrayView<FRidgeSection> Sections,float Along,float Across) {
    if(Along<=Sections[0].Station||Along>=Sections.Last().Station)return 0.f;
    for(int32 I=1;I<Sections.Num();++I) {
        const FRidgeSection& B=Sections[I];
        if(Along>B.Station)continue;
        const FRidgeSection& A=Sections[I-1];
        const float Fraction=(Along-A.Station)/(B.Station-A.Station);
        const float Foot=FMath::Lerp(A.Foot,B.Foot,Fraction);
        const float Crest=FMath::Lerp(A.Crest,B.Crest,Fraction);
        const float Back=FMath::Lerp(A.Back,B.Back,Fraction);
        const float FrontWeight=FMath::SmoothStep(Foot,Crest,Across);
        const float BackWeight=1.f-FMath::SmoothStep(Crest,Back,Across);
        return FrontWeight*BackWeight*FMath::Lerp(A.Rise,B.Rise,Fraction);
    }
    return 0.f;
}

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

    // Broad faces share a rocky base. The oblique slab cuts across the
    // lower flank and meets the walls at the seam.
    {3,-1050,2300,-221,{158,190,1445}, 961,779, 29},
    {1, -522,2510,-293,{134,244,1540},1117,954, 63},
    {3,   64,2770,-254,{ 91,179,1615}, 906,773, 34},
    {0,  554,2980,-246,{-65,164,1195}, 609,570, 92},
    {5, -796,1785,-135,{159,172, 391}, 861,486,141},
    {4, -188,1755,-113,{123,175, 337}, 838,452,157},
    {3,-1240,2960,-128,{751,-582,486}, 485,473,118},
    {4, -892,3405,-179,{147,-129,473}, 991,792,142},
    {5, -140,3465,-167,{130,-139,438},1068,829,157},
    // Further walls carry the mountain past the playable valley view.
    {1, -728,3925,-292,{126,233,1160},1276,1108, 59},
    {3, -458,4640,-265,{ 76,269,1180},1204,1059, 39},
    {1, -454,5370,-270,{-25,269, 956},1239,1031, 47},
    {3, -613,6060,-243,{-93,225, 900},1081, 988, 37},

    // Two small exposures are separated by a stretch of grass. The western
    // shelf lies in the slope while the eastern one breaks through its toe.
    {4, 3165,2355, -91,{  10, 36,135}, 493,365,126},
    {8, 3088,2114, -31,{  12,-12, 70}, 151,122,103},
    {5, 3745,2030, -82,{  37, 45,144}, 422,305,188},
    {7, 3890,2214, -34,{   8, 23, 72}, 166,109,218},
    {11,3983,1985, -14,{   4, 10, 40},  86, 69,146},

    // A long inclined plate braces the front face. Broad interlocking
    // strata carry the same ridge away from the playable valley.
    {3, 3400,2855,-146,{ 568,424, 620}, 421,447, 97},
    {3, 3835,3205,-252,{ 181,174,1580}, 918,794, 72},
    {0, 3535,3270,-214,{ 108,228,1238}, 551,505,102},
    {1, 4135,3870,-280,{ -56,299,1395},1249,1048, 84},
    {3, 4230,4615,-253,{ -82,334,1260},1064,1035,116},
    {1, 4040,5405,-255,{-123,295,1108},1220,1120, 82},
    {3, 3775,6150,-252,{-110,220, 914},1097,1009,112},

    // Southeast: grass and woodland carry the ridge. Stone only surfaces
    // where the lower spur meets the valley.
    {5, 5340,1840, -89,{ 61, 58,135}, 565,398,203},
    {4, 5665,1754, -72,{ 24, 35,106}, 549,342,229},
    {10,5490,1665, -12,{  4, 11, 47}, 115, 86,216},
    {11,5845,1764, -12,{  6,  9, 52},  98, 71,249},
    {7, 5970,1827, -49,{ 31, 36, 90}, 210,149,-32},
    {8, 6220,2070, -55,{ 14, 32,105}, 264,168, 77}
};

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
        if(Across>0.f) {
            const float BrokenContour=Across+46.f*Hills+38.f*Details;
            BackSlope=FMath::Max3(BackSlope,RidgeHeight(WestSpur,X,BrokenContour),
                RidgeHeight(CentralBank,X,BrokenContour));
            if(X>2400.f&&X<5200.f) {
                BackSlope=FMath::Max(BackSlope,RidgeHeight(CentralRearRidge,Across,
                    X+55.f*Hills+31.f*Details));
            }
        }
        Z+=BackSlope*FMath::SmoothStep(1380.f,1860.f,AcrossDistance);
    }
    return Z;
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
