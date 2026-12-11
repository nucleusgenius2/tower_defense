#include "SiegeWorld.h"
#include "SiegeSnowVillage.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RotationMatrix.h"
#include "MeshDescription.h"
#include "Misc/Paths.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"
#include "StaticMeshResources.h"

namespace {
struct FTerraceSite { float X, Y, Rise; };
struct FSnowTerraceSite { float X; int32 Side; float Across, Rise; int32 Count; };
constexpr FTerraceSite PadGroups[] = {
    {690,-1060,242}, {2220,-1050,276}, {5030,-1020,258},
    {1050,1030,224}, {2570,1055,251}, {5440,1010,235}
};
const FVector2f PadOffsets[] = {{-247,-39},{245,-35},{0,44}};
// M5 has its own staggered shelves: eleven build cells on the far ridge and
// seven on the near ridge, with the concrete decks following the new profile.
constexpr FSnowTerraceSite SnowTerraces[] = {
    {720,-1,748,306,4}, {2970,-1,792,382,4}, {5480,-1,734,344,3},
    {1640, 1,768,328,3}, {3890, 1,816,405,2}, {5790, 1,742,318,2}
};

float RoadGrade(float X) {
    return -82.f+12.f*FMath::Sin(X*.00114f)+7.f*FMath::Sin(X*.0027f);
}

struct FHighlandMass {
    float X,Y,Along,Across,Rise;
};

constexpr FHighlandMass Highlands[] = {
    {465,-2480,1370,920,245}, {3160,-2510,1570,1050,430}, {5790,-2730,1630,1260,325},
    {690,-3890,1330,1060,295}, {3550,-3950,1590,1130,410}, {6270,-3990,1600,1220,355},
    {-2760,-2210,1340,940,255}, {-1950,-1700,860,540,119}, {-4070,-2400,940,820,122},
    {8720,-2850,1460,1170,320}, {9340,-3320,1120,955,225}, {8090,-1990,1150,660,134},
    {10210,-2670,1040,940,131},
    {-5300,-3510,1510,1330,214}, {820,-4590,1640,1380,258},
    {4100,-5100,1810,1390,268}, {7200,-4790,1770,1220,226}, {11020,-3940,1320,1240,231},
    {5300,2510,1220,965,282}, {6350,2875,1190,1090,351}, {6100,1945,791,490,93},
    {-4400,2540,1270,970,235}, {-3720,3750,1540,1280,326},
    {1400,3640,1280,1430,208}, {1960,4825,1260,1160,275}, {6190,4750,1340,1060,248},
    {7850,4230,1700,1230,275}, {10560,2720,1220,1030,235}, {10400,4460,1680,1370,289}
};

struct FRidgeSection {
    float Station, Foot, Crest, Back, Rise;
};

// M5's far ridge alternates between a knife edge and a split saddle; the near
// ridge has lower, wider ice-carved shelves and a deep central break.
constexpr FRidgeSection SnowFarRidge[] = {
    {0,1760,2450,4210,0}, {360,1410,2240,3990,730},
    {980,1260,2050,3900,1140}, {1540,1860,2940,4470,520},
    {2290,1200,1950,3940,1220}, {3080,1640,2790,4680,690},
    {3920,1440,2210,4030,1330}, {4780,1190,2070,4510,460},
    {5560,1530,2730,4560,920}, {6300,1770,2960,4370,0}
};
constexpr FRidgeSection SnowNearRidge[] = {
    {1390,1630,2490,4390,0}, {1930,1340,2110,4020,480},
    {2540,1670,2850,4820,970}, {2880,2010,3350,4970,520},
    {3200,1410,2220,4310,0}, {3660,1160,1940,4190,1130},
    {4410,1720,3090,4940,560}, {5180,1320,2210,4150,860},
    {5900,1620,2720,4500,360}, {6300,1770,2920,4470,0}
};

constexpr float WestMountainScale=.75f;
constexpr float CentralMountainScale=.5f;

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

// Low, staggered shelves carry the roadside slope up to the west mountain.
constexpr FRidgeSection WestApproach[] = {
    {-530,1170,1980,3110,  0},
    {-215,1080,1980,3170, 96},
    {  95, 990,2130,3410,169},
    { 405, 990,2250,3560,183},
    { 680,1070,2400,3470,137},
    { 895,1190,2440,3260, 62},
    {1100,1390,2530,3160,  0}
};

constexpr FRidgeSection WestFrontFoothill[] = {
    {-3110,1300,1740,2430,  0},
    {-2790,1170,1620,2390,124},
    {-2510,1070,1680,2520,195},
    {-2240,1115,1820,2570,178},
    {-1935,1320,2040,2630, 72},
    {-1625,1500,2240,2810,  0}
};

constexpr FRidgeSection WestRearFoothill[] = {
    {-3070,2440,2980,3810,  0},
    {-2790,2250,2840,3960,139},
    {-2470,2120,2780,4160,257},
    {-2160,2310,2980,4100,281},
    {-1870,2510,3220,3960,148},
    {-1560,2710,3480,3970,  0}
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

// The southeast spur descends from a split crown to broken shelves and the
// meadow above the road. Its crest steps back as it runs east.
constexpr FRidgeSection SoutheastSpur[] = {
    {6610,2040,2990,4080,  0},
    {7080,1850,2860,4350, 83},
    {7510,1710,2610,4610,174},
    {7950,1670,2460,4800,332},
    {8410,1610,2460,4880,461},
    {8780,1710,2590,4940,516},
    {9190,1830,2790,4900,421},
    {9630,1970,3000,4760,260},
    {10080,2080,3240,4530,116},
    {10520,2270,3460,4290,  0}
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
    float HeightScale=1.f;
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

    // West of the entrance, upright blocks rise from two staggered shelves.
    // Their dip continues down into the small slabs at the edge of the meadow.
    {1,-2670,-2270,-136,{ 118,-132,461},661,575,-32},
    {3,-2285,-2450,-174,{  90,-147,609},527,493,-18},
    {0,-2990,-2385,-103,{ 114,-118,401},398,356, 28},
    {2,-1995,-2615,-142,{ 121, -83,441},468,392, 43},
    {4,-2520,-2680, -89,{  74, -22,232},650,436,153},
    {5,-2820,-1985, -81,{  48, -78,184},532,326,145},
    {4,-2405,-2005, -76,{  61, -91,214},478,318,152},
    {5,-2100,-2200, -70,{  33, -50,171},391,275,177},
    {5,-3220,-2250, -54,{  48, -40,139},382,247,110},
    {7,-2920,-1785, -30,{  16, -24, 97},154,112,139},
    {8,-2620,-1780, -36,{  13, -17, 91},161,112,164},
    {7,-1880,-2080, -34,{  13, -21, 86},158,113,193},
    {9,-2782,-1688, -15,{   6,  -5, 37}, 99, 69,126},
    {10,-2498,-1700,-12,{   4,  -8, 41}, 81, 60,179},
    {11,-1778,-2004,-11,{   8,  -4, 32}, 73, 52,246},
    {5,-3600,-2340, -57,{  44, -61,147},404,291,142},
    {4,-3970,-2440, -69,{  47, -58,193},436,317,150},
    {7,-4250,-2320, -36,{  12, -24, 91},155, 94,162},
    {8,-3835,-1940, -31,{  11, -16, 75},138, 89,122},
    {9,-4325,-2160, -13,{   4,  -8, 36}, 82, 61,175},
    {10,-3735,-1840,-12,{   6,  -7, 34}, 79, 58, 89},

    // A long reclining slab bridges the small stones above the west meadow.
    {3,-2650,-1285, -81,{-144,-441,219},350,244, 83},
    {5,-2790,-1390, -49,{ -52,-160, 88},202,147,104},
    {10,-2547,-1219,-12,{  -6, -12, 39}, 82, 59,161},
    {3,-2560,-1410,-111,{ -92,-260,403},486,343, 94},
    {4,-2830,-1510, -78,{ -90,-110,195},337,252,116},

    // The eastern shoulder breaks into a tall plate, a split rib and a low
    // staircase. The turf on their open flank connects to the roadside meadow.
    {3, 8645,-2840,-161,{ -108,-149,621},641,505, 26},
    {1, 9090,-2960,-168,{ -159,-181,515},758,638, 52},
    {0, 8770,-3220,-128,{  -97,-106,495},441,403, 93},
    {2, 9415,-3350,-124,{ -157,-134,426},556,463,111},
    {4, 8360,-2745, -88,{  -56,-101,256},575,477,133},
    {5, 8585,-2445, -95,{  -72, -92,215},526,352,147},
    {4, 8960,-2580, -96,{  -66,-104,238},564,398,156},
    {5, 9325,-2730, -75,{  -57, -84,174},571,372,179},
    {5, 8060,-2240, -65,{  -38, -57,134},402,281,121},
    {4, 9260,-3690, -96,{ -115,-117,239},604,478,115},
    {7, 8415,-2300, -38,{  -21, -25, 99},167,113,146},
    {8, 8775,-2305, -36,{  -26, -21, 96},187,116,172},
    {6, 9185,-2495, -48,{  -29, -28,109},203,145,192},
    {10,8330,-2190, -12,{   -8, -12, 41}, 89, 61,126},
    {9, 8838,-2174, -16,{  -10, -11, 42}, 92, 63,158},
    {11,9075,-2412, -11,{   -5,  -9, 35}, 76, 52,212},
    {4, 9850,-2830, -70,{  -52, -71,199},458,318,161},
    {5,10168,-2640, -62,{  -41, -52,163},392,298,173},
    {5,10370,-3150, -55,{  -33, -49,137},384,278,114},
    {8,10384,-2427, -39,{  -14, -25, 82},166,114,151},
    {7, 9655,-2450, -33,{  -12, -21, 86},172,108,193},
    {11,10488,-2320,-12,{   -6,  -7, 35}, 79, 60,218},
    {10,10028,-2315,-13,{   -6,  -8, 36}, 77, 58,176},

    // The distant banks carry smaller broken ribs across the open ground.
    {2,-5020,-3130,-106,{-61,-114,396},625,472, 38},
    {5,-4690,-2930, -68,{-36, -52,171},426,361,114},
    {7,-4490,-2800, -26,{-10, -27, 74},146,108,151},
    {1,  645,-4500,-112,{ 85,-126,423},673,528, 57},
    {4, 1020,-4250, -81,{ 38, -92,209},499,374,143},
    {3, 3740,-4810,-136,{129,-142,486},541,463, 33},
    {5, 4140,-4650, -77,{ 56, -79,193},514,388,118},
    {2, 7140,-4475,-138,{-91,-142,470},597,496, 49},
    {4, 7530,-4540, -86,{-33, -85,221},555,413,136},
    {8, 7620,-4270, -29,{-14, -19, 83},174,116,169},
    {1,10810,-3700,-131,{-93,-134,426},674,518, 34},
    {5,11265,-3825, -76,{-54, -78,233},481,382,146},
    {7,11055,-3440, -32,{-14, -22, 89},167,121,176},

    // Broad faces share a rocky base. The oblique slab cuts across the
    // lower flank and meets the walls at the seam.
    {3,-1050,2300,-221,{158,190,1445}, 961,779, 29,WestMountainScale},
    {1, -522,2510,-293,{134,244,1540},1117,954, 63,WestMountainScale},
    {3,   64,2770,-254,{ 91,179,1615}, 906,773, 34,WestMountainScale},
    {0,  554,2980,-246,{-65,164,1195}, 609,570, 92,WestMountainScale},
    {5, -796,1785,-135,{159,172, 391}, 861,486,141,WestMountainScale},
    {4, -188,1755,-113,{123,175, 337}, 838,452,157,WestMountainScale},
    {3,-1240,2960,-128,{751,-582,486}, 485,473,118,WestMountainScale},
    {4, -892,3405,-179,{147,-129,473}, 991,792,142,WestMountainScale},
    {5, -140,3465,-167,{130,-139,438},1068,829,157,WestMountainScale},
    // Further walls carry the mountain past the playable valley view.
    {1, -728,3925,-292,{126,233,1160},1276,1108,59,WestMountainScale},
    {3, -458,4640,-265,{ 76,269,1180},1204,1059,39,WestMountainScale},
    {1, -454,5370,-270,{-25,269, 956},1239,1031,47,WestMountainScale},
    {3, -613,6060,-243,{-93,225, 900},1081, 988,37,WestMountainScale},

    // Thin strata start close to the meadow and thicken toward the mountain.
    {5,  575,1320, -56,{ 17, 61, 93},502,284,132},
    {4,  423,1580, -82,{ 24, 73,156},595,383,156},
    {5,  305,1890,-106,{  8, 83,233},728,497,149},

    // The two western foothills have different profiles and a few exposed seams.
    {5,-2410,1635, -63,{ 32, 71,133},505,361, 93},
    {4,-2050,1855, -76,{ 27, 38,127},392,288,142},
    {4,-2550,2700, -95,{ 37, 82,180},635,421,117},
    {5,-2190,2895, -94,{ 46, 61,196},554,410,151},
    {8,-2215,1510, -32,{  8, 17, 74},146,105,107},
    {9,-2660,2045, -15,{  5,  8, 38}, 96, 65, 89},
    {7,-2075,2525, -28,{ 11, 12, 72},163,116,158},
    {10,-2350,3200,-20,{ -4, 10, 48},107, 67, 63},
    {6,-1910,3148, -31,{  8, 17, 73},139, 94,120},

    // Two small exposures are separated by a stretch of grass. The western
    // shelf lies in the slope while the eastern one breaks through its toe.
    {4, 3165,2355, -91,{  10, 36,135}, 493,365,126},
    {8, 3088,2114, -31,{  12,-12, 70}, 151,122,103},
    {5, 3745,2030, -82,{  37, 45,144}, 422,305,188},
    {7, 3890,2214, -34,{   8, 23, 72}, 166,109,218},
    {11,3983,1985, -14,{   4, 10, 40},  86, 69,146},

    // Broad low shelves bridge the meadow and the receding ridge.
    {5, 3925,2520, -95,{  51, 63,151}, 468,387,145},
    {4, 3790,2750,-123,{  14,123,305}, 699,526,109},
    {3, 3525,2900,-146,{ 525,440,620}, 421,447, 97,CentralMountainScale},
    {3, 3835,3345,-252,{ 181,174,1580}, 918,794,72,CentralMountainScale},
    {0, 3535,3340,-214,{ 108,228,1238}, 551,505,102,CentralMountainScale},
    {1, 4135,3870,-280,{ -56,299,1395},1249,1048,84,CentralMountainScale},
    {3, 4230,4615,-253,{ -82,334,1260},1064,1035,116,CentralMountainScale},
    {1, 4040,5405,-255,{-123,295,1108},1220,1120,82,CentralMountainScale},
    {3, 3775,6150,-252,{-110,220, 914},1097,1009,112,CentralMountainScale},

    // Southeast: grass and woodland carry the ridge. Stone only surfaces
    // where the lower spur meets the valley.
    {5, 5340,1840, -89,{ 61, 58,135}, 565,398,203},
    {4, 5665,1754, -72,{ 24, 35,106}, 549,342,229},
    {10,5490,1665, -12,{  4, 11, 47}, 115, 86,216},
    {11,5845,1764, -12,{  6,  9, 52},  98, 71,249},
    {7, 5970,1827, -49,{ 31, 36, 90}, 210,149,-32},
    {8, 6220,2070, -55,{ 14, 32,105}, 264,168, 77},

    // The southeast hill is a split crown over two low courses of stone.
    // Smaller blocks continue the dip into the meadow and forest edges.
    {3, 8415,2220,-146,{126,155,587},696,573, 32},
    {1, 8785,2380,-168,{145,174,661},741,641, 57},
    {2, 9185,2620,-167,{ 98,127,506},623,513, 88},
    {0, 8090,2140,-121,{ 82,103,452},420,389, 21},
    {4, 8555,1910, -94,{ 60, 94,242},572,364,124},
    {5, 8100,1810, -72,{ 42, 84,155},503,334,143},
    {5, 8900,2065, -83,{ 44, 71,229},528,355,150},
    {4, 9380,2320, -93,{ 59,103,244},562,394,162},
    {3, 8735,2890,-136,{ -8,134,458},675,493, 74},
    {5, 7690,2150, -59,{ 34, 57,149},382,293,119},
    {8, 8325,1745, -35,{ 18, 19, 91},156,107,130},
    {7, 8705,1730, -44,{ 18, 24,107},206,128,171},
    {6, 9180,1880, -45,{ 22, 29,101},186,121,190},
    {9, 8240,1650, -15,{  5,  9, 37}, 85, 60,117},
    {10,8590,1625, -16,{  6,  7, 42}, 96, 71,149},
    {11,9090,1755, -13,{  6,  8, 35}, 78, 60,206},
    {4,10245,2660, -92,{ 36, 82,257},560,444,111},
    {5,10585,2485, -73,{ 53, 61,221},541,369,153},
    {8,10520,2190, -34,{ 12, 19, 90},168,121,165},

    // End the other meadows with lower outcrops and gently raised shoulders.
    {2,-4330,2510,-119,{ 71,129,428},611,459, 41},
    {4,-4010,2250, -74,{ 61, 81,214},485,392,139},
    {7,-3775,2105, -33,{ 12, 22, 82},166,114,151},
    {1,-3860,3780,-135,{122,117,518},700,567, 69},
    {5,-3500,3550, -89,{ 44, 67,220},548,408,173},
    {3, 1600,3700,-124,{ 92,103,396},497,427, 34},
    {4, 2000,3520, -80,{ 54, 72,211},508,373,151},
    {7, 2180,3290, -34,{ 11, 26, 88},147,103,167},
    {2, 1790,4715,-143,{ 93,109,481},621,487, 61},
    {5, 2175,4425, -82,{ 66, 74,194},558,372,136},
    {3, 6000,4510,-135,{ 75,116,422},596,456, 43},
    {4, 6405,4330, -79,{ 50, 93,214},527,392,122},
    {6, 6605,4140, -30,{ 10, 21, 79},152,108,148},
    {2, 7720,4200,-119,{ 90,122,389},594,481, 62},
    {5, 8050,3990, -69,{ 54, 73,192},474,368,155},
    {4,10235,4190, -87,{ 76,106,237},571,412,127},
    {5,10715,4050, -75,{ 44, 64,197},462,348,149}
};

// Each spur has a load-bearing core, flanks seated into it and a low toe.
// The longer slabs run diagonally through the junctions between spurs.
const FCliffStratum SnowCliffStrata[] = {
    // West spur. One reclining blade carries the left end down to the bank.
    {1,-1670,-2530,-155,{ 419,-449, 774},1179,1002,46},
    {2,-1240,-2190,-142,{ 366,-507, 665},1060, 914,48},
    {4, -925,-1870,-108,{ 281,-345, 460}, 986, 765,52},
    {0, -555,-1600,-115,{ 306,-396, 484}, 985, 749,55},
    {5, -273,-1420, -94,{ 234,-345, 331}, 802, 639,56},
    {1,  620,-1930,-161,{  68,-164, 879},1330,1110, 14},
    {0, 1050,-2175,-159,{  15,-195, 735}, 940, 910, 79},
    {2,  535,-2440,-171,{ 110,-279, 837},1240,1210,  6},
    {4,  990,-2670,-142,{ 117,-161, 467}, 909, 884, 88},
    {0,  270,-1560,-133,{ 218,-331, 487}, 868, 755, 55},
    {4,  825,-1470, -83,{ 108,-278, 316}, 794, 617, 23},
    {3, -383,-1149,-102,{ 650,-514, 444}, 519, 516, 51},
    {5,   -4,-1420,-111,{ 299,-215, 298}, 648, 631, 88},
    {6, -370,-1220, -47,{  86,-112, 137}, 281, 235, 52},

    // The split crown opens into one narrow joint above the central shoulder.
    {2, 2700,-2045,-179,{ -57,-246, 947},1480,1200, 34},
    {1, 3330,-2110,-181,{  18,-232,1050},1370,1130,-17},
    {3, 3040,-2495,-168,{  89,-231, 967},1190,1070, 62},
    {0, 2820,-2800,-179,{ 145,-266, 810},1170,1080, 39},
    {5, 2340,-2470,-134,{ 205,-190, 483}, 863, 834, 57},
    {0, 2310,-1735,-138,{ 241,-313, 641},1035, 803, 94},
    {4, 2575,-1420,-100,{ 107,-354, 332}, 941, 661, 23},
    {3, 1660, -978, -85,{ 519,-559, 339}, 495, 453, 68},
    {5, 1965,-1218,-110,{ 280,-271, 243}, 591, 515, 12},
    {4, 1320,-1670,-102,{ 303,-233, 370}, 880, 735, 41},
    {5, 2035,-1715,-118,{ 305,-226, 367},1010, 756, 53},
    {5, 3200,-1420,-124,{ 107,-419, 413}, 970, 694, 31},
    {4, 3660,-1580,-123,{  -2,-280, 380}, 952, 728, 70},
    {0, 3625,-2370,-109,{ 220,-377, 587},1086, 894,34},
    {3, 3990,-2460,-115,{ 273,-427, 623},1130, 958,44},

    // The east ridge bends toward the road, then steps away into the trees.
    {3, 4450,-1885,-166,{ 224,-279, 783},1210,1050, 56},
    {2, 5075,-1895,-171,{  -8,-242, 916},1410,1120, 30},
    {1, 5535,-2040,-180,{-106,-285, 965},1355,1160, 63},
    {0, 5240,-2510,-152,{  84,-237, 823},1270,1140, 92},
    {4, 5610,-2800,-149,{  19,-218, 506},1090,1010, 70},
    {5, 4830,-2560,-121,{ 219,-210, 443}, 961, 828, 19},
    {0, 5715,-1510,-142,{-160,-305, 559}, 935, 789, 30},
    {4, 5180,-1355,-109,{  63,-316, 364}, 990, 755, 59},
    {1, 4053, -936, -75,{ 452,-663, 359}, 561, 540, 84},
    {5, 4420,-1135, -97,{ 160,-340, 245}, 673, 570, 29},
    {4, 3900,-1850,-110,{ 140,-277, 386}, 895, 765, 35},

    // Two near-side buttresses, linked at the toe across the low saddle.
    {1, 3575, 1950,-160,{-179, 270, 870},1350,1120,169},
    {3, 3865, 2250,-169,{-108, 303, 879},1170,1090,127},
    {0, 3620, 2540,-161,{-131, 344, 711},1220,1082,150},
    {5, 3950, 2675,-132,{-103, 167, 437}, 922, 854,153},
    {4, 3300, 1510,-110,{  43, 329, 398}, 921, 713,133},
    {2, 2750, 1160, -98,{ 594, 440, 289}, 719, 522,107},
    {4, 4360, 1500,-106,{-187, 353, 388},1050, 775,154},
    {2, 5080, 1860,-159,{-178, 319, 778},1250,1090,132},
    {0, 5535, 2200,-171,{-123, 287, 904},1310,1090,157},
    {3, 5245, 2590,-155,{-125, 232, 713},1130,1020,166},
    {5, 5630, 2795,-120,{-195, 170, 474}, 953, 869,140},
    {1, 4750,  990, -78,{ 108, 713, 343}, 561, 493,136},
    {4, 5200, 1510,-110,{-144, 410, 410}, 932, 704,123},
    {8, 4680, 1085, -40,{  29,  50,  98}, 221, 175,135}
};

// Keep the west shoulder assembled as one spur when moving it past the village.
constexpr float SnowNearWestShift=1440.f;
const FCliffStratum SnowNearWestStrata[] = {
    {0, 1130, 1810,-143,{-112, 270, 669},1090, 914,141},
    {2, 1575, 2095,-171,{-172, 243, 904},1338,1090,112},
    {1, 1690, 2580,-170,{-201, 168, 792},1260,1140,160},
    {4, 1320, 2820,-142,{-105, 191, 473}, 973, 904,128},
    {5, 2025, 2425,-122,{-156, 146, 464}, 931, 854,149},
    {3,  705, 1330,-105,{ 308, 576, 390}, 642, 537,114},
    {4, 1120, 1420,-108,{ -39, 344, 303}, 899, 697,133},
    {5, 1985, 1680,-112,{-214, 333, 349}, 869, 711,167},
    {0, 2430, 1205, -80,{-367, 728, 339}, 516, 475,148},
    {4, 2490, 1400, -95,{-172, 325, 282}, 664, 571,124}
};

// Seat the original rock meshes below the surrounding crowns at the open saddles.
const FCliffStratum SnowSaddleRocks[] = {
    {4, -645,-2695,-105,{ 142, -36,508},1070,920, 57},
    {5, -190,-2730,-132,{-122, 114,345}, 675,740,112},
    {2, 1750,-2470,-116,{ 115,-104,418}, 940,785, 59},
    {5, 1510,-2745,-108,{ 113, -52,292}, 680,625, 38},
    {4, 3660,-2560,-122,{ 164,-132,439},1035,865, 74},
    {5, 4220,-2535,-112,{ 103,-114,395},1050,800, 38},
    {3, 3940,-2755,-139,{ 122,  67,486}, 780,740,107},
    {2, 2420, 2230, -89,{  44,  75,278}, 710,575,133},
    {4, 2490, 2630,-112,{ -45, 130,482},1170,950,148},
    {4, 2640, 2440, -89,{  61,  86,324}, 800,650,123},
    {5, 2710, 2945,-121,{ 128, -60,348}, 820,825,117},
    {2, 2960, 3010,-101,{  64, -40,313}, 665,640,113},
    {5, 4540, 2490,-108,{ -39, 114,415}, 880,815,142},
    {4, 4650, 2690, -94,{  45, -54,293}, 610,655,154},
};

constexpr int32 CliffMeshCount=6;
constexpr const TCHAR* RockMeshes[] = {
    TEXT("Cliffs/cliff_01"), TEXT("Cliffs/cliff_02"),
    TEXT("Cliffs/split_cliff_01"), TEXT("Cliffs/split_cliff_02"),
    TEXT("Ground_Cliffs/ground_cliff_01"), TEXT("Ground_Cliffs/ground_cliff_02"),
    TEXT("Medium_Rocks/rock_01"), TEXT("Medium_Rocks/rock_02"), TEXT("Medium_Rocks/rock_03"),
    TEXT("Small_Rocks/small_rock_01"), TEXT("Small_Rocks/small_rock_02"),
    TEXT("Small_Rocks/small_rock_03")
};

#if WITH_EDITOR
struct FSnowCliffSurface {
    FBox Bounds;
    TArray<FVector3f> Points;
    TArray<uint32> Indices;

    void SampleTop(const FVector2f& At,float& Top) const {
        if(At.X<Bounds.Min.X||At.X>Bounds.Max.X||At.Y<Bounds.Min.Y||At.Y>Bounds.Max.Y||
            Bounds.Max.Z<=Top)return;
        for(int32 I=0;I<Indices.Num();I+=3) {
            const FVector3f A=Points[Indices[I]],B=Points[Indices[I+1]],C=Points[Indices[I+2]];
            if(FMath::Max3(A.Z,B.Z,C.Z)<=Top||
                At.X<FMath::Min3(A.X,B.X,C.X)||At.X>FMath::Max3(A.X,B.X,C.X)||
                At.Y<FMath::Min3(A.Y,B.Y,C.Y)||At.Y>FMath::Max3(A.Y,B.Y,C.Y))continue;
            const FVector2f AB(B.X-A.X,B.Y-A.Y),AC(C.X-A.X,C.Y-A.Y),AP(At.X-A.X,At.Y-A.Y);
            const float Area=FVector2f::CrossProduct(AB,AC);
            if(FMath::Abs(Area)<UE_SMALL_NUMBER)continue;
            const float U=FVector2f::CrossProduct(AP,AC)/Area;
            const float V=FVector2f::CrossProduct(AB,AP)/Area;
            if(U>=0.f&&V>=0.f&&U+V<=1.f)Top=FMath::Max(Top,A.Z+U*(B.Z-A.Z)+V*(C.Z-A.Z));
        }
    }
};

struct FSnowCliffJoint {
    float Left,Right;
    float FrontLeft,FrontRight,BackLeft,BackRight;
    float FrontRise,BackRise;
    int32 Side;
    float ToeCenter=0.f,ToeOffset=0.f;
};

// Each end reaches into the adjacent spur. The front edge of the first two
// joints extends toward the sides of the concrete decks between those spurs.
constexpr FSnowCliffJoint SnowCliffJoints[] = {
    {-1750,-290, 1900,1420, 2640,2190,112,410,-1},
    {-650,  650, 1440,1240, 2190,2135,87,338,-1},
    {  310,1230, 1100,1120, 1810,1740,66,302,-1},
    {1190,2480, 1000, 985, 2110,2220, 96,472,-1, 1540,-72},
    {3470,5140, 1030, 980, 2090,2140,112,445,-1, 3830, 96},
    {2485,3520, 1165,1180, 1690,1800,102,295,-1},
    {2730,3670, 1260,1325, 2110,2300, 87,348, 1},
    {3750,5390, 1270,1240, 2200,2080, 98,357, 1},
};

UStaticMesh* BuildSnowCliffJoint(UObject* Outer,UMaterialInterface* Material,const FSnowCliffJoint& Joint,
    TConstArrayView<FSnowCliffSurface> Cliffs,TFunctionRef<float(float,float)> Ground,float RoadWidening) {
    constexpr int32 Columns=14,Rows=9;
    constexpr float AlongRepeat=1250.f,AcrossRepeat=960.f;
    FMeshDescription Mesh;
    FStaticMeshAttributes Attributes(Mesh);
    Attributes.Register();
    auto Positions=Attributes.GetVertexPositions();
    auto UVs=Attributes.GetVertexInstanceUVs();
    auto Colors=Attributes.GetVertexInstanceColors();
    UVs.SetNumChannels(2);
    const FPolygonGroupID Group=Mesh.CreatePolygonGroup();
    FVertexID Surface[Rows+1][Columns+1];
    FVertexID Underside[Rows+1][Columns+1];
    auto SampleTop=[&](const FVector2f& At) {
        float Z=-MAX_flt;
        for(const FSnowCliffSurface& Cliff:Cliffs)Cliff.SampleTop(At,Z);
        return Z;
    };
    auto Face=[&](FVertexID A,FVertexID B,FVertexID C) {
        const FVector3f FaceCross=FVector3f::CrossProduct(Positions[B]-Positions[A],Positions[C]-Positions[A]);
        const FVector3f Normal=FaceCross.GetSafeNormal();
        const FVector3f Axis=Normal.GetAbs();
        // Keep the original texture phase on well-projected faces. Use the
        // dominant plane only where the slanted projection crushes detail.
        const bool bReproject=FMath::Abs(.89f*Normal.Z-.47f*Normal.Y)<.72f;
        const float Bank=Joint.Side*(RoadWidening+Joint.FrontLeft);
        FVertexInstanceID Corners[3];
        int32 Index=0;
        for(const FVertexID Vertex:{A,B,C}) {
            const FVertexInstanceID Corner=Mesh.CreateVertexInstance(Vertex);
            const FVector3f P=Positions[Vertex];
            FVector2f UV((P.X-Joint.Left)/AlongRepeat,(.89f*P.Y+.47f*P.Z)/AcrossRepeat);
            if(bReproject) {
                if(Axis.Z>=FMath::Max(Axis.X,Axis.Y))UV.Y=(P.Y+.47f*Joint.FrontRise)/AcrossRepeat;
                else {
                    UV.Y=(P.Z+.89f*Bank)/AcrossRepeat;
                    if(Axis.X>Axis.Y)UV.X=(P.Y-Bank+.5f*(Joint.Right-Joint.Left))/AlongRepeat;
                }
            }
            UVs.Set(Corner,0,UV);
            UVs.Set(Corner,1,UV);
            Colors[Corner]=FVector4f(0.f,0.f,0.f,1.f);
            Corners[Index++]=Corner;
        }
        Mesh.CreatePolygon(Group,Corners);
    };
    auto Quad=[&](FVertexID A,FVertexID B,FVertexID C,FVertexID D,bool Reverse) {
        if(Reverse){Face(A,C,B);Face(A,D,C);}
        else{Face(A,B,C);Face(A,C,D);}
    };

    for(int32 Row=0;Row<=Rows;++Row)for(int32 Column=0;Column<=Columns;++Column) {
        const float U=static_cast<float>(Column)/Columns,V=static_cast<float>(Row)/Rows;
        const float Shape=FMath::Sin(U*PI);
        const float X=FMath::Lerp(Joint.Left,Joint.Right,U)+
            32.f*Shape*FMath::Sin(Row*1.73f+Column*.71f);
        const float ToeBend=Joint.ToeOffset*(1.f-FMath::SmoothStep(0.f,240.f,FMath::Abs(X-Joint.ToeCenter)));
        const float Front=FMath::Lerp(Joint.FrontLeft,Joint.FrontRight,U)+
            Shape*(63.f*FMath::Sin(10.f*U)-47.f*FMath::Sin(16.f*U))+ToeBend;
        const float Back=FMath::Lerp(Joint.BackLeft,Joint.BackRight,U);
        const float Y=Joint.Side*(RoadWidening+FMath::Lerp(Front,Back,V));
        const float Grade=Ground(X,Y);
        const float Bedding=FMath::Lerp(Joint.FrontRise,Joint.BackRise,V*V);
        const float Relief=19.f*FMath::Sin(Row*1.96f+Column*.79f)+11.f*FMath::Cos(Column*1.91f-Row);
        float Top=Grade+Bedding*(.86f+.14f*Shape)+Relief;
        const float Rock=SampleTop(FVector2f(X,Y));
        // A joint can tuck below a neighboring face. Pulling individual grid
        // vertices up to that face can form spikes between the outcrops.
        if(Rock>Grade+28.f) {
            const float Seat=FMath::Max(Grade+18.f,Rock-29.f);
            Top=FMath::Min(Top,Seat);
        }
        Surface[Row][Column]=Mesh.CreateVertex();
        Underside[Row][Column]=Mesh.CreateVertex();
        Positions[Surface[Row][Column]]=FVector3f(X,Y,Top);
        Positions[Underside[Row][Column]]=FVector3f(X,Y,Grade-72.f);
    }

    // MeshDescription uses clockwise winding when viewed from the lit side.
    const bool Reverse=Joint.Side>0;
    for(int32 Row=0;Row<Rows;++Row)for(int32 Column=0;Column<Columns;++Column) {
        Quad(Surface[Row][Column],Surface[Row][Column+1],Surface[Row+1][Column+1],Surface[Row+1][Column],Reverse);
        Quad(Underside[Row][Column],Underside[Row+1][Column],Underside[Row+1][Column+1],Underside[Row][Column+1],Reverse);
    }
    for(int32 Column=0;Column<Columns;++Column) {
        Quad(Surface[0][Column],Underside[0][Column],Underside[0][Column+1],Surface[0][Column+1],Reverse);
        Quad(Surface[Rows][Column],Surface[Rows][Column+1],Underside[Rows][Column+1],Underside[Rows][Column],Reverse);
    }
    for(int32 Row=0;Row<Rows;++Row) {
        Quad(Surface[Row][0],Surface[Row+1][0],Underside[Row+1][0],Underside[Row][0],Reverse);
        Quad(Surface[Row][Columns],Underside[Row][Columns],Underside[Row+1][Columns],Surface[Row+1][Columns],Reverse);
    }
    FStaticMeshOperations::ComputeTriangleTangentsAndNormals(Mesh);
    FStaticMeshOperations::ComputeTangentsAndNormals(Mesh,
        EComputeNTBsFlags::Normals|EComputeNTBsFlags::UseMikkTSpace|EComputeNTBsFlags::IgnoreDegenerateTriangles);
    auto* Result=NewObject<UStaticMesh>(Outer);
    Result->GetStaticMaterials().Add(FStaticMaterial(Material));
    UStaticMesh::FBuildMeshDescriptionsParams Params;
    Params.bFastBuild=true;
    Params.bCommitMeshDescription=false;
    Params.bMarkPackageDirty=false;
    return Result->BuildFromMeshDescriptions({&Mesh},Params)?Result:nullptr;
}

struct FSnowCliffForm {
    float ToeWidth, CrownWidth, Shoulder;
    float Lean, BeddingStep, CrownSlope;
    float NotchCenter, NotchDepth;
};

// Local profiles for M5. The original UVs stay on the fractured surface as
// the cross sections, rock shoulders and crown lines are reshaped.
constexpr FSnowCliffForm SnowCliffForms[] = {
    {1.19f,.64f,.28f, .29f, .18f,-.21f,-.19f,.19f},
    { .91f,1.22f,.13f,-.31f,-.13f, .24f, .14f,.22f},
    {1.26f,.80f,.17f, .25f, .21f, .17f,-.28f,.24f},
    {1.02f,.56f,.31f,-.23f,-.21f,-.17f, .29f,.30f},
    {1.37f,.89f,.23f, .19f, .26f, .19f,-.14f,.13f},
    {1.27f,.70f,.19f,-.17f, .17f,-.25f, .23f,.16f},
};

UStaticMesh* BuildSnowCliffMesh(UObject* Outer,UStaticMesh* Source,const FSnowCliffForm* Form) {
    const FMeshDescription* Original=Source->GetMeshDescription(0);
    if(!Original||Original->Triangles().Num()==0)return nullptr;
    FMeshDescription Surface=*Original;
    if(Form) {
        FStaticMeshAttributes Attributes(Surface);
        auto Positions=Attributes.GetVertexPositions();
        const FBox Bounds=Source->GetBoundingBox();
        const FVector3f Size(Bounds.GetSize());
        if(Size.GetMin()<=UE_SMALL_NUMBER)return nullptr;
        const FVector3f Center(Bounds.GetCenter());
        const float Base=static_cast<float>(Bounds.Min.Z);

        for(const FVertexID Vertex:Surface.Vertices().GetElementIDs()) {
            const FVector3f P=Positions[Vertex];
            const float Height=FMath::Clamp((P.Z-Base)/Size.Z,0.f,1.f);
            const float X=(P.X-Center.X)/Size.X;
            const float Y=(P.Y-Center.Y)/Size.Y;
            const float Shoulder=FMath::SmoothStep(.13f,.46f,Height)*
                (1.f-FMath::SmoothStep(.52f,.94f,Height));
            const float Width=FMath::Lerp(Form->ToeWidth,Form->CrownWidth,Height)+Form->Shoulder*Shoulder;
            const float Bench=FMath::SmoothStep(.27f,.56f,Height+.22f*X);
            const float Crown=FMath::SmoothStep(.34f,1.f,Height);
            const float Notch=1.f-FMath::SmoothStep(.03f,.25f,FMath::Abs(X-Form->NotchCenter));
            const float Crest=Height+Crown*(Form->CrownSlope*X-Form->NotchDepth*Notch);
            Positions[Vertex]=FVector3f(
                Center.X+Size.X*(X*Width+Form->Lean*Height*Height),
                Center.Y+Size.Y*(Y*(1.12f-.25f*Height)+Form->BeddingStep*Bench),
                Base+Size.Z*Crest);
        }

        FStaticMeshOperations::ComputeTriangleTangentsAndNormals(Surface);
        FStaticMeshOperations::ComputeTangentsAndNormals(Surface,EComputeNTBsFlags::Normals|
            EComputeNTBsFlags::UseMikkTSpace|EComputeNTBsFlags::IgnoreDegenerateTriangles);
    }
    auto* Result=NewObject<UStaticMesh>(Outer);
    Result->GetStaticMaterials()=Source->GetStaticMaterials();
    UStaticMesh::FBuildMeshDescriptionsParams Params;
    Params.bFastBuild=true;
    Params.bCommitMeshDescription=false;
    Params.bMarkPackageDirty=false;
    Params.bAllowCpuAccess=true;
    return Result->BuildFromMeshDescriptions({&Surface},Params)?Result:nullptr;
}
#endif
}

FVector2f ASiegeGameMode::SummerPadSite(int32 Index) const {
    if(IsSnowMission()) {
        static_assert(SnowTerraces[0].Count+SnowTerraces[1].Count+SnowTerraces[2].Count+
            SnowTerraces[3].Count+SnowTerraces[4].Count+SnowTerraces[5].Count==MissionPadCount);
        int32 Remaining=Index;
        for(const FSnowTerraceSite& Site:SnowTerraces) {
            if(Remaining<Site.Count) {
                const float X=Site.X+(Remaining-(Site.Count-1)*.5f)*250.f;
                const float Y=RoadCenter(X)+Site.Side*(SummerRoadWidening+Site.Across);
                return FVector2f(X,Y);
            }
            Remaining-=Site.Count;
        }
        checkNoEntry();
        return FVector2f::ZeroVector;
    }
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
    if(IsSnowMission()) {
        const bool bSouth=Y>0.f;
        const float GradeBlend=bSouth?SnowVillage::SouthClearing(X,Y):
            FMath::Max(SnowVillage::Clearing(X,Y),SnowVillage::BranchBed(X,Y));
        const float VillageZ=bSouth?SnowVillage::SouthGrade(X,Y):SnowVillage::Grade(X,Y);
        if(GradeBlend>=1.f)return VillageZ;
        float Natural=SnowGroundHeight(X,Y);
        if(GradeBlend<=0.f)return Natural;
        // Blend the foothill's broad form into the street without carrying the short ridges with it.
        const float Filtered=(SnowGroundHeight(X-120.f,Y)+SnowGroundHeight(X+120.f,Y)+
            SnowGroundHeight(X,Y-120.f)+SnowGroundHeight(X,Y+120.f))*.25f;
        Natural=FMath::Lerp(Natural,Filtered,.76f*4.f*GradeBlend*(1.f-GradeBlend));
        return FMath::Lerp(Natural,VillageZ,GradeBlend);
    }
    const float AcrossDistance=FMath::Max(0.f,FMath::Abs(Y)-SummerRoadWidening);
    const float Across=FMath::Sign(Y)*AcrossDistance;
    const FVector2D World(X,Across);
    const float Hills=FMath::PerlinNoise2D(World/850.0+FVector2D(7.5,24.4));
    const float Details=FMath::PerlinNoise2D(World/174.0+FVector2D(31.5,12.7));
    const float BrokenContour=Across+46.f*Hills+38.f*Details;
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
    float MountainHeight=0.f;
    if(AcrossDistance>1380.f) {
        float BackSlope=0.f;
        for(const FHighlandMass& Mass:Highlands) {
            const float RadiusSq=FMath::Square((X-Mass.X)/Mass.Along)+FMath::Square((Across-Mass.Y)/Mass.Across);
            BackSlope=FMath::Max(BackSlope,Mass.Rise*(1.f-FMath::SmoothStep(0.f,1.f,RadiusSq)));
        }
        if(Across>0.f) {
            BackSlope=FMath::Max3(BackSlope,WestMountainScale*RidgeHeight(WestSpur,X,BrokenContour),
                RidgeHeight(CentralBank,X,BrokenContour));
            BackSlope=FMath::Max(BackSlope,RidgeHeight(SoutheastSpur,X,BrokenContour));
            if(X>2400.f&&X<5200.f) {
                BackSlope=FMath::Max(BackSlope,CentralMountainScale*RidgeHeight(CentralRearRidge,Across,
                    X+55.f*Hills+31.f*Details));
            }
        }
        MountainHeight=BackSlope*FMath::SmoothStep(1380.f,1860.f,AcrossDistance);
    }
    if(Across>940.f&&X>-3120.f&&X<1110.f) {
        const float Foothill=FMath::Max3(RidgeHeight(WestApproach,X,BrokenContour),
            RidgeHeight(WestFrontFoothill,X,BrokenContour),RidgeHeight(WestRearFoothill,X,BrokenContour));
        MountainHeight=FMath::Max(MountainHeight,Foothill);
    }
    return Z+MountainHeight;
}

float ASiegeGameMode::SnowGroundHeight(float X,float Y) const {
    const float Side=Y-RoadCenter(X)<0.f?-1.f:1.f;
    const float Across=FMath::Max(0.f,FMath::Abs(Y-RoadCenter(X))-SummerRoadWidening);
    const float SideSeed=Side<0.f?31.f:83.f;
    const float Macro=FMath::PerlinNoise2D(FVector2D(X,Across)/760.f+FVector2D(SideSeed,18.f));
    const float Mid=FMath::PerlinNoise2D(FVector2D(X,Across)/246.f+FVector2D(17.f,SideSeed));
    const float Fine=FMath::PerlinNoise2D(FVector2D(X,Across)/91.f+FVector2D(64.f,SideSeed+9.f));
    const float Contour=Across+112.f*(Macro-.5f)+45.f*(Mid-.5f);

    // The rock models form the crowns. Keep the terrain rise low enough to
    // support the strata without coming through the tops of their shoulders.
    const float PavementEdge=SummerAsphaltHalfWidth-SummerRoadWidening;
    const float Crown=1.f-FMath::Square(FMath::Min(1.f,Across/PavementEdge));
    const float Outside=FMath::SmoothStep(PavementEdge,PavementEdge+250.f,Across);
    float Z=RoadGrade(X)+7.f*Crown;
    Z+=Outside*(96.f+30.f*(Macro-.5f));
    Z+=FMath::SmoothStep(760.f,1790.f,Across)*(181.f+58.f*(Mid-.5f));
    Z+=FMath::SmoothStep(1970.f,3020.f,Across)*(240.f+64.f*(Macro-.5f));
    const FRidgeSection* Ridge=Side<0.f?SnowFarRidge:SnowNearRidge;
    const int32 RidgeCount=Side<0.f?UE_ARRAY_COUNT(SnowFarRidge):UE_ARRAY_COUNT(SnowNearRidge);
    Z+=RidgeHeight(TConstArrayView<FRidgeSection>(Ridge,RidgeCount),X,Contour)*
        FMath::SmoothStep(1910.f,2840.f,Across)*.34f;

    // The far wall opens into a broad glacial notch; the near ridge breaks into
    // two lower ribs with a separate saddle instead of mirroring it.
    const float FarNotch=FMath::Exp(-FMath::Square((X-3200.f)/590.f)-FMath::Square((Across-2010.f)/610.f));
    const float FarChute=FMath::Exp(-FMath::Square((X-(850.f+.24f*(Across-1000.f)))/255.f)-
        FMath::Square((Across-1450.f)/735.f));
    const float NearSaddle=FMath::Exp(-FMath::Square((X-2890.f)/770.f)-FMath::Square((Across-1830.f)/675.f));
    const float NearGully=FMath::Exp(-FMath::Square((X-(4630.f-.16f*(Across-1000.f)))/300.f)-
        FMath::Square((Across-1540.f)/790.f));
    Z-=Side<0.f?FarNotch*132.f+FarChute*68.f:NearSaddle*141.f+NearGully*89.f;
    Z+=Outside*(34.f*(Macro-.5f)+31.f*(Mid-.5f)+20.f*(Fine-.5f));

    for(const FSnowTerraceSite& Site:SnowTerraces) {
        if(Site.Side!=int32(Side))continue;
        const float HalfLength=(Site.Count-1)*125.f+265.f;
        const float Along=(X-Site.X)/(HalfLength+115.f);
        const float AcrossOffset=(Across-Site.Across)/345.f;
        const float TerraceDistance=FMath::Sqrt(Along*Along+AcrossOffset*AcrossOffset);
        const float Terrace=1.f-FMath::SmoothStep(.79f,1.04f,TerraceDistance);
        const float Level=RoadGrade(Site.X)+Site.Rise;
        Z=FMath::Lerp(Z,Level,Terrace);
    }
    return Z;
}

void ASiegeGameMode::CreateSnowTowerTerraces() {
    for(const FSnowTerraceSite& Site:SnowTerraces) {
        const float Y=RoadCenter(Site.X)+Site.Side*(SummerRoadWidening+Site.Across);
        const float HalfLength=(Site.Count-1)*125.f+185.f;
        const float Z=SnowGroundHeight(Site.X,Y)+2.f;
        CreateTowerTerrace(FVector(Site.X,Y,Z),HalfLength,258.f,0.f);
    }
}

void ASiegeGameMode::CreateSummerScenery() {
    UHierarchicalInstancedStaticMeshComponent* RockBatches[UE_ARRAY_COUNT(RockMeshes)+CliffMeshCount]{};
#if WITH_EDITOR
    TArray<FSnowCliffSurface> SnowCliffSurfaces;
#endif
    FRandomStream Random(IsSnowMission()?611803:611802);
    int32 RockCount=0,RockDetailOverrides=0;
    UTexture2D* SnowColor=nullptr;
    UTexture2D* SnowNormal=nullptr;
    UTexture2D* SnowARM=nullptr;
    UTexture2D* CliffColor=nullptr;
    UTexture2D* CliffNormal=nullptr;
    if(IsSnowMission()) {
        SnowColor=LoadObject<UTexture2D>(nullptr,TEXT("/Game/Cliff_Rock_Pack01/Textures/Tilable/snow_BC.snow_BC"));
        SnowNormal=LoadObject<UTexture2D>(nullptr,TEXT("/Game/Cliff_Rock_Pack01/Textures/Tilable/snow_N.snow_N"));
        SnowARM=LoadObject<UTexture2D>(nullptr,TEXT("/Game/Cliff_Rock_Pack01/Textures/Tilable/snow_ORM.snow_ORM"));
        CliffColor=LoadObject<UTexture2D>(nullptr,TEXT("/Game/Cliff_Rock_Pack01/Textures/Tilable/RockGrey004_Albedo.RockGrey004_Albedo"));
        CliffNormal=LoadObject<UTexture2D>(nullptr,TEXT("/Game/Cliff_Rock_Pack01/Textures/Tilable/Rock002_N.Rock002_N"));
        check(SnowColor&&SnowNormal&&SnowARM&&CliffColor&&CliffNormal);
    }
    auto ApplySnowLayer=[&](UMaterialInstanceDynamic* Surface,int32 Variant) {
        if(!IsSnowMission())return;
        Surface->SetTextureParameterValue(TEXT("AL_BC"),SnowColor);
        Surface->SetTextureParameterValue(TEXT("AL_N"),SnowNormal);
        Surface->SetTextureParameterValue(TEXT("AL_ORM"),SnowARM);
        Surface->SetTextureParameterValue(TEXT("GL_BC"),CliffColor);
        Surface->SetTextureParameterValue(TEXT("GL_N"),CliffNormal);
        Surface->SetVectorParameterValue(TEXT("AL_Tint"),FLinearColor(.64f,.69f,.75f));
        Surface->SetScalarParameterValue(TEXT("AL_UseLayer"),1.f);
        const bool SmallStone=Variant>=6;
        Surface->SetScalarParameterValue(TEXT("ALB_SlopeMask_Intensity"),SmallStone?3.5f:4.4f);
        Surface->SetScalarParameterValue(TEXT("ALB_SlopeMask_Offset"),SmallStone?.14f:.26f+.025f*(Variant%3));
    };
    auto BatchFor=[&](int32 Variant,bool bOriginalShape=false) {
        auto*& Batch=RockBatches[Variant+(bOriginalShape?UE_ARRAY_COUNT(RockMeshes):0)];
        if(!Batch) {
            const FString MeshPath=RockMeshes[Variant];
            const FString Asset=TEXT("/Game/Cliff_Rock_Pack01/Meshes/")+MeshPath+TEXT(".")+FPaths::GetCleanFilename(MeshPath);
            UStaticMesh* Mesh=LoadObject<UStaticMesh>(nullptr,*Asset);
            checkf(Mesh,TEXT("Missing Summer Pass rock %s"),*Asset);
#if WITH_EDITOR
            if(IsSnowMission()&&Variant<UE_ARRAY_COUNT(SnowCliffForms)) {
                // Use the imported vertices for saddle rocks while giving them
                // the same material path as the rest of the snow cliffs.
                const FSnowCliffForm* Form=bOriginalShape?nullptr:&SnowCliffForms[Variant];
                if(UStaticMesh* SnowMesh=BuildSnowCliffMesh(this,Mesh,Form)) {
                    Mesh=SnowMesh;
                    Resources.Add(SnowMesh);
                }
            }
#endif
            Batch=NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
            Batch->SetStaticMesh(Mesh);
            Batch->SetMobility(EComponentMobility::Static);
            Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Batch->SetCanEverAffectNavigation(false);
            Batch->ComponentTags.Add(TEXT("SummerPassRock"));
            Batch->bAutoRebuildTreeOnInstanceChanges=false;
            if(Variant<CliffMeshCount) {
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
                ApplySnowLayer(Surface,Variant);
                Resources.Add(Surface);
                Batch->SetMaterial(0,Surface);
                if(bOriginalShape)for(int32 Slot=1;Slot<Mesh->GetStaticMaterials().Num();++Slot)Batch->SetMaterial(Slot,Surface);
            } else if(IsSnowMission()) {
                auto* Surface=UMaterialInstanceDynamic::Create(Mesh->GetMaterial(0),this);
                ApplySnowLayer(Surface,Variant);
                Resources.Add(Surface);
                Batch->SetMaterial(0,Surface);
                Batch->SetForcedLodModel(1);
            }
            Batch->RegisterComponent();
            if(Variant<CliffMeshCount)Batch->SetTextureForceResidentFlag(true);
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

    auto PlaceCliff=[&](UHierarchicalInstancedStaticMeshComponent* Batch,const FBox& Bounds,const FTransform& Placement,bool bFitJoints) {
        const FBox Footprint=Bounds.TransformBy(Placement);
        SummerRockFootprints.Emplace(FVector2D(Footprint.Min),FVector2D(Footprint.Max));
        Batch->AddInstance(Placement,true);
        ++RockCount;
#if WITH_EDITOR
        if(IsSnowMission()&&bFitJoints&&Batch->ComponentTags.Contains(TEXT("SummerCliff"))) {
            const FStaticMeshLODResources& LOD=Batch->GetStaticMesh()->GetRenderData()->LODResources[0];
            const FIndexArrayView IndexView=LOD.IndexBuffer.GetArrayView();
            if(IndexView.Num()==0)return;
            auto& Surface=SnowCliffSurfaces.AddDefaulted_GetRef();
            Surface.Bounds=Footprint;
            const FPositionVertexBuffer& Vertices=LOD.VertexBuffers.PositionVertexBuffer;
            Surface.Points.Reserve(Vertices.GetNumVertices());
            for(uint32 I=0;I<Vertices.GetNumVertices();++I) {
                Surface.Points.Add(FVector3f(Placement.TransformPosition(FVector(Vertices.VertexPosition(I)))));
            }
            Surface.Indices.Reserve(IndexView.Num());
            for(int32 I=0;I<IndexView.Num();++I)Surface.Indices.Add(IndexView[I]);
        }
#endif
    };

    auto PlaceStratum=[&](const FCliffStratum& Stratum,bool bOriginalShape=false,float ShiftX=0.f) {
        auto* Batch=BatchFor(Stratum.Model,bOriginalShape);
        const FBox Bounds=Batch->GetStaticMesh()->GetBoundingBox();
        const FVector Size=Bounds.GetSize();
        const FVector CrownDelta(Stratum.CrownDelta.X,Stratum.CrownDelta.Y,Stratum.CrownDelta.Z*Stratum.HeightScale);
        const FVector Scale(Stratum.Width/Size.X,Stratum.Depth/Size.Y,CrownDelta.Size()/Size.Z);
        const float X=Stratum.X+ShiftX;
        const float Y=Stratum.Y+FMath::Sign(Stratum.Y)*SummerRoadWidening;
        const bool bVillageGround=SnowVillage::InBounds(X,Y)||SnowVillage::BranchBed(X,Y)>0.f||
            SnowVillage::SouthClearing(X,Y)>0.f;
        const float Ground=IsSnowMission()&&bVillageGround?
            SnowGroundHeight(X,Y):Height(X,Y);
        const FVector Bed(X,Y,Ground+Stratum.ToeZ*Stratum.HeightScale);
        const auto Rotation=FRotationMatrix::MakeFromZX(CrownDelta.GetSafeNormal(),
            FRotator(0,Stratum.Yaw,0).Vector()).ToQuat();
        const FVector LocalToe(Bounds.GetCenter().X,Bounds.GetCenter().Y,Bounds.Min.Z);
        PlaceCliff(Batch,Bounds,FTransform(Rotation,Bed-Rotation.RotateVector(LocalToe*Scale),Scale),!bOriginalShape);
    };
    if(IsSnowMission()) {
        SnowVillage::Create(*this,GroundMaterial,[this](float X,float Y){return Height(X,Y);});
        for(const FCliffStratum& Stratum:SnowCliffStrata)PlaceStratum(Stratum);
        for(const FCliffStratum& Stratum:SnowNearWestStrata)PlaceStratum(Stratum,false,SnowNearWestShift);
        for(const FCliffStratum& Stratum:SnowSaddleRocks)PlaceStratum(Stratum,true);
#if WITH_EDITOR
        UMaterialInterface* JointMaterial=BatchFor(4)->GetMaterial(0);
        for(const FSnowCliffJoint& Joint:SnowCliffJoints) {
            UStaticMesh* Mesh=BuildSnowCliffJoint(this,JointMaterial,Joint,SnowCliffSurfaces,
                [this](float X,float Y){return Height(X,Y);},SummerRoadWidening);
            if(!Mesh)continue;
            auto* Component=NewObject<UStaticMeshComponent>(this);
            Component->SetMobility(EComponentMobility::Static);
            Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Component->SetCanEverAffectNavigation(false);
            Component->SetStaticMesh(Mesh);
            Component->ComponentTags.Add(TEXT("SummerCliff"));
            Component->RegisterComponent();
            Resources.Add(Mesh);
            const FBox Bounds=Mesh->GetBoundingBox();
            SummerRockFootprints.Emplace(FVector2D(Bounds.Min),FVector2D(Bounds.Max));
            ++RockCount;
        }
#endif
    } else {
        for(const FCliffStratum& Stratum:CliffStrata)PlaceStratum(Stratum);
    }

    // Scree follows each mission's own cliff breaks and thins down the slope.
    const FVector2f SummerAprons[]={{-125,-1710},{776,-1625},{2440,-1700},{2860,-1590},
        {4030,-1650},{5175,-1620},{5680,-1705}};
    const FVector2f SnowAprons[]={{220,-1040},{1180,-1460},{1890,-1230},{3980,-1235},
        {4780,-1170},{5650,-1370},{1170+SnowNearWestShift,1180},{3350,1220},{5030,1330}};
    auto PlaceAprons=[&](TConstArrayView<FVector2f> Aprons) {
        for(int32 Group=0;Group<Aprons.Num();++Group) {
            const FVector2f Site=Aprons[Group];
            const float Side=FMath::Sign(Site.Y);
            for(int32 I=0;I<16;++I) {
                const float Run=Random.FRandRange(-65.f,260.f);
                const float X=Site.X+Random.FRandRange(-142.f,142.f)+Run*.29f;
                const float Y=Site.Y+Side*(SummerRoadWidening-Run);
                if(Pads.ContainsByPredicate([&](const FSiegePad& Pad) {
                    return FVector::DistSquared2D(Pad.Position,FVector(X,Y,0.f))<FMath::Square(210.f);
                }))continue;
                const float Size=FMath::Lerp(1.15f,.46f,FMath::SmoothStep(-65.f,260.f,Run));
                const int32 Mesh=I<5?Random.RandRange(6,8):Random.RandRange(9,11);
                PlaceRock(Mesh,X,Y,FRotator(-16.f,Group*17.f+Random.FRandRange(-21.f,21.f),Side*14.f),
                    FVector(Size,Size,Size*.82f),.54f);
            }
        }
    };
    if(IsSnowMission())PlaceAprons(SnowAprons);else PlaceAprons(SummerAprons);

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

    struct FMeadowRock { int32 Model; float X,Y,Yaw; FVector Size; float Exposed,Pitch=0.f,Roll=0.f; };
    const FMeadowRock MeadowRocks[] = {
        {7,1540,2075, 37,{111,78,71},.54f},
        {9,1445,2025,118,{ 43,33,28},.62f}, {11,1470,2120,231,{32,26,22},.65f},
        {10,1660,2100,76,{ 55,35,32},.59f}, {9,1890,1945,304,{37,28,25},.63f},
        {8,3540,1735,153,{104,82,72},.52f},
        {10,3465,1755,31,{ 48,31,26},.63f}, {11,3490,1680,207,{31,25,24},.65f},
        {9,3660,1690,125,{ 44,32,28},.59f}, {10,3785,1740,54,{34,28,24},.62f},

        // West saddle: low blocks trace the foot of the rock face and thin
        // into scattered stones on the upper lawn and between the flowers.
        {7,-2110,2880,156,{172,114,74},.61f,-9,4}, {10,-2040,2950,42,{65,47,37},.62f},
        {8,-1415,2015, 76,{158,101,63},.58f, 4,-8}, {11,-1515,2150,204,{57,41,33},.65f},
        {6,-1910,2225, 24,{144,102,78},.54f,-9,3}, {9,-1720,1905,99,{68,49,39},.60f},
        {8,-2455,2570,125,{121,88,52},.57f, 8,6},
        {7,-2270,3020,212,{131,89,61},.63f, -5,9}, {11,-1650,2510,238,{87,57,45},.57f},
        {6, -437,1836, 96,{133,92,62},.51f, 5,-7}, {10,-336,1904,37,{62,44,32},.62f},

        // Broken shelves step down from the west face into the open saddle.
        {5,-1560,3225,126,{320,205,128},.56f,-8,6},
        {4,-1660,3425,112,{288,204,106},.60f,-5,9},
        {8,-1795,3265, 76,{185,139, 70},.59f, 6,-6},
        {6,-1690,3640,152,{172,126, 78},.60f,-5,7},
        {10,-1850,3500,54,{ 76, 54, 43},.64f}, {9,-1780,3710,183,{91,65,41},.65f},

        // The small ledges at the road crest and woodland edge break up the
        // open ground without crowding the pads or lining the slope.
        {7,  642,1790, 37,{163,109,66},.55f, -7,4}, {11,711,1840,146,{53,38,28},.64f},
        {8, 1964,2500,118,{178,116,77},.59f,  6,-6}, {9,2038,2534,16,{66,47,40},.61f},
        {10, 170,1855,193,{ 87,53,43},.54f,  5,7},
        {6, 2345,2215, 71,{138,101,70},.55f, -7,12}, {9,2600,1935,229,{68,56,36},.58f},

        // Isolated stones in the gaps between the flower patches.
        {8, 4050,1990,115,{121,88,58},.59f, 5,-7},
        {7, 5150,2220, 42,{ 91,63,38},.58f,-4, 6},

        // Mixed stones on the eastern hill's grassy apron, from a flat chip
        // high on the hill to the larger, partly buried blocks below.
        {8, 8910,-1970,144,{174,113,67},.57f, -6,-7}, {10,8840,-2035,88,{58,46,34},.62f},
        {6, 8675,-2445, 32,{151,105,72},.58f,  8,5}, {11,8535,-2325,203,{67,47,38},.62f},
        {7, 9185,-2285,104,{160,109,68},.55f, -9,7}, {9,9090,-2250,252,{63,48,38},.62f},
        {8, 8600,-2745,217,{126,88,47},.55f,  7,-9}, {11,9215,-2980,34,{73,54,34},.64f},

        // Low stones break up the grass between the road bank and the southeast cliffs.
        {7, 8568,2055, 47,{117,78,54},.60f, -5,7}, {10,8644,2084,136,{54,38,31},.65f},
        {8, 8936,1927,115,{ 95,65,36},.58f,  5,-4},
        {9, 9211,2170,194,{ 74,55,41},.63f}, {11,9195,2220,61,{42,33,26},.67f}
    };
    const FMeadowRock SnowMeadowRocks[] = {
        {7,  390,-1730, 42,{174,106,78},.57f,-6, 4}, {10,  480,-1815,176,{61,42,34},.63f},
        {8, 1320,-2110,134,{188,119,75},.55f, 7,-5}, {11,1450,-2050,247,{52,39,30},.65f},
        {6, 2380,-1870, 21,{154,107,73},.54f,-8, 6}, {9, 2485,-1940,117,{72,48,39},.62f},
        {7, 3320,-2235,163,{190,126,84},.59f, 5,-7}, {10,3440,-2160, 38,{64,44,33},.65f},
        {8, 4390,-1875, 91,{179,112,76},.56f,-4, 9}, {11,4530,-1950,211,{56,41,35},.64f},
        {6, 5270,-2120, 34,{146,104,67},.53f, 8, 5}, {9, 5400,-2040,202,{68,49,38},.62f},
        {8, 1285,1905, 67,{174,116,78},.57f,-5, 7}, {10,1380,1945,201,{60,43,36},.65f},
        {7, 2210,1970, 28,{151,105,74},.55f, 9,-6}, {11,2350,1905,143,{53,39,31},.64f},
        {8, 3740,1830,156,{180,119,82},.57f, 4, 8}, {9, 3890,1760, 82,{72,53,38},.61f},
        {6, 4970,2050, 40,{150,102,68},.54f,-7, 5}, {10,5100,1980,235,{58,45,32},.66f},
        {7,  695,-1775, 32,{ 73,56,41},.69f, 4,-6}, {9,  937,-1795,244,{56,38,32},.72f},
        {10,1625,-1550,136,{ 51,36,29},.76f,-9, 4}, {8, 1815,-1645, 39,{77,59,45},.67f},
        {7, 3745,-1720,159,{ 88,69,44},.70f,-6, 3}, {11,3710,-1560,209,{45,32,28},.75f},
        {6, 4245,-1528, 83,{ 92,61,44},.66f, 5, 5}, {10,4370,-1615,171,{48,35,27},.73f},
        {8, 4605,-1695,123,{ 78,58,43},.69f, 6,-3}, {9, 4705,-1600, 49,{55,37,29},.74f}
    };
    auto PlaceMeadowRocks=[&](TConstArrayView<FMeadowRock> Rocks) {
        for(const FMeadowRock& Rock:Rocks) {
            const FVector MeshSize=BatchFor(Rock.Model)->GetStaticMesh()->GetBoundingBox().GetSize();
            PlaceRock(Rock.Model,Rock.X,Rock.Y,FRotator(Rock.Pitch,Rock.Yaw,Rock.Roll),Rock.Size/MeshSize,Rock.Exposed);
        }
    };
    if(IsSnowMission())PlaceMeadowRocks(SnowMeadowRocks);else PlaceMeadowRocks(MeadowRocks);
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
    const FGuardrail SnowGuardrails[]={{960,-1,4},{2840,-1,3},{4180,1,6},{5570,-1,3}};
    const FGuardrail SummerGuardrails[]={{1300,-1,3},{3430,1,7},{4075,-1,4}};
    const auto PlaceGuardrails=[&](TConstArrayView<FGuardrail> Rails) {
    for(const FGuardrail Rail:Rails) {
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
    };
    if(IsSnowMission())PlaceGuardrails(SnowGuardrails);else PlaceGuardrails(SummerGuardrails);
    UE_LOG(LogTemp,Display,TEXT("Pass scenery M%d: %d cliff, ledge, boulder and gravel instances, %d stone tiling overrides."),
        Mission,RockCount,RockDetailOverrides);
}
