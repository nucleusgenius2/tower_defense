#include "SiegeWorld.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"
#if WITH_EDITOR
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionLinearInterpolate.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"
#endif

namespace {
constexpr float WidthScale=ASiegeGameMode::DesertWidthScale;
constexpr float RouteSpacing=1620.f;
constexpr float RidgeRise=119.f;
constexpr float NorthShelfRise=84.f;
constexpr float OutcropSetback=265.f;
constexpr int32 SandReliefSize=256;
constexpr float DemoMountainAdvance=750.f;
constexpr float DemoMountainFront=-2600.f+DemoMountainAdvance;

struct FDemoMountain {
    struct FMeshGroup {
        FString AssetPath;
        TArray<FTransform> Instances;
    };

    FIntPoint GridSize=FIntPoint::ZeroValue;
    FVector2f Origin=FVector2f::ZeroVector;
    FVector2f Step=FVector2f::ZeroVector;
    TArray<float> Heights;
    TArray<FMeshGroup> MeshGroups;

    FDemoMountain() {
        const FString Path=FPaths::ProjectContentDir()/TEXT("RockyDesert/DemoUpperMountain.bin");
        TArray<uint8> Bytes;
        if(!FFileHelper::LoadFileToArray(Bytes,*Path))
            UE_LOG(LogTemp,Fatal,TEXT("Missing Rocky Desert demo mountain: %s"),*Path);

        FMemoryReader Reader(Bytes);
        constexpr int64 FloatBytes=sizeof(float);
        uint32 Signature=0;
        Reader<<Signature<<GridSize.X<<GridSize.Y<<Origin.X<<Origin.Y<<Step.X<<Step.Y;
        if(Signature!=0x314d4452||GridSize.X<2||GridSize.Y<2||GridSize.X>2048||GridSize.Y>2048||
           Step.X<=0.f||Step.Y<=0.f||Reader.TotalSize()-Reader.Tell()<GridSize.X*GridSize.Y*FloatBytes)
            UE_LOG(LogTemp,Fatal,TEXT("Invalid Rocky Desert demo mountain height grid"));

        Origin.Y+=DemoMountainAdvance;
        Heights.SetNumUninitialized(GridSize.X*GridSize.Y);
        Reader.Serialize(Heights.GetData(),Heights.Num()*FloatBytes);
        int32 GroupCount=0;
        Reader<<GroupCount;
        if(GroupCount<1||GroupCount>64)
            UE_LOG(LogTemp,Fatal,TEXT("Invalid Rocky Desert demo mountain mesh groups"));
        for(int32 GroupIndex=0;GroupIndex<GroupCount;++GroupIndex) {
            auto& Group=MeshGroups.AddDefaulted_GetRef();
            int32 Count=0;
            Reader<<Group.AssetPath<<Count;
            if(!Group.AssetPath.StartsWith(TEXT("/Game/RockyDesert/Meshes/"))||Count<1||
               Count>(Reader.TotalSize()-Reader.Tell())/(10*FloatBytes))
                UE_LOG(LogTemp,Fatal,TEXT("Invalid Rocky Desert demo mountain instance list"));
            Group.Instances.Reserve(Count);
            for(int32 Index=0;Index<Count;++Index) {
                FVector3f Position,Scale;
                FQuat4f Rotation;
                Reader<<Position.X<<Position.Y<<Position.Z<<Rotation.X<<Rotation.Y<<Rotation.Z<<Rotation.W
                      <<Scale.X<<Scale.Y<<Scale.Z;
                Position.Y+=DemoMountainAdvance;
                Group.Instances.Emplace(FQuat(Rotation).GetNormalized(),FVector(Position),FVector(Scale));
            }
        }
        if(Reader.IsError()||!Reader.AtEnd())
            UE_LOG(LogTemp,Fatal,TEXT("Incomplete Rocky Desert demo mountain data"));
    }

    float BlendAt(float X,float Y) const {
        const FVector2f End=Origin+Step*FVector2f(GridSize.X-1,GridSize.Y-1);
        const float Side=FMath::Min(X-Origin.X,End.X-X);
        return FMath::SmoothStep(0.f,850.f,Side)*FMath::SmoothStep(0.f,1150.f,Y-Origin.Y)*
            FMath::SmoothStep(0.f,550.f,End.Y-Y);
    }

    float HeightAt(float X,float Y) const {
        const float GX=(X-Origin.X)/Step.X,GY=(Y-Origin.Y)/Step.Y;
        const int32 IX=FMath::Clamp(FMath::FloorToInt(GX),0,GridSize.X-2);
        const int32 IY=FMath::Clamp(FMath::FloorToInt(GY),0,GridSize.Y-2);
        const int32 Index=IY*GridSize.X+IX;
        return FMath::Lerp(FMath::Lerp(Heights[Index],Heights[Index+1],GX-IX),
            FMath::Lerp(Heights[Index+GridSize.X],Heights[Index+GridSize.X+1],GX-IX),GY-IY);
    }
};

const FDemoMountain& DemoMountain() {
    static const FDemoMountain Mountain;
    return Mountain;
}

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
UMaterial* SandCoveredRock(UMaterial* Original) {
    const TCHAR* Name=TEXT("M_RockyDesertStoneSand");
    const FString PackageName=FString(TEXT("/Game/Materials/"))+Name;
    if(auto* Existing=LoadObject<UMaterial>(nullptr,*(PackageName+TEXT(".")+Name),nullptr,LOAD_NoWarn))
        return Existing;
#if WITH_EDITOR
    UPackage* Package=CreatePackage(*PackageName);
    auto* Material=DuplicateObject<UMaterial>(Original,Package,Name);
    Material->SetFlags(RF_Public|RF_Standalone);

    auto* World=NewObject<UMaterialExpressionWorldPosition>(Material);
    auto* Projection=NewObject<UMaterialExpressionCustom>(Material);
    Projection->OutputType=CMOT_Float2;
    Projection->Code=TEXT("return Position.xy / 200.0;");
    auto& Position=Projection->Inputs.AddDefaulted_GetRef();
    Position.InputName=TEXT("Position");
    Position.Input.Connect(0,World);

    auto* Sand=NewObject<UMaterialExpressionTextureSampleParameter2D>(Material);
    Sand->ParameterName=TEXT("ScannedSand");
    Sand->Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Game/RockyDesert/Textures/T_Sand_B_alb.T_Sand_B_alb"));
    Sand->SamplerType=SAMPLERTYPE_Color;
    Sand->Coordinates.Connect(0,Projection);

    auto* VertexNormal=NewObject<UMaterialExpressionVertexNormalWS>(Material);
    auto* GeometricNormal=NewObject<UMaterialExpressionVertexInterpolator>(Material);
    GeometricNormal->Input.Connect(0,VertexNormal);
    auto* Coverage=NewObject<UMaterialExpressionCustom>(Material);
    Coverage->OutputType=CMOT_Float1;
    Coverage->Code=TEXT(
        "const float drift = sin((Position.x + Position.y*.44)/81.0 + sin(Position.y/96.0)) "
        "* sin(Position.y/63.0 - Position.x/149.0);"
        "return smoothstep(.31,.77,normalize(Normal).z + .14*drift) * lerp(.86,1.0,drift*.5+.5);");
    Coverage->Inputs=Projection->Inputs;
    auto& Normal=Coverage->Inputs.AddDefaulted_GetRef();
    Normal.InputName=TEXT("Normal");
    Normal.Input.Connect(0,GeometricNormal);

    auto* SandTint=NewObject<UMaterialExpressionConstant3Vector>(Material);
    SandTint->Constant=FLinearColor(1.48f,1.72f,2.12f);
    auto* SandColor=NewObject<UMaterialExpressionMultiply>(Material);
    SandColor->A.Connect(0,Sand);
    SandColor->B.Connect(0,SandTint);
    auto* DrySand=NewObject<UMaterialExpressionConstant>(Material);
    DrySand->R=.94f;
    // Keep detail on exposed stone and suppress the rock's baked relief under sand.
    auto* FlatSand=NewObject<UMaterialExpressionConstant3Vector>(Material);
    FlatSand->Constant=FLinearColor(0,0,1);

    auto& Expressions=Material->GetExpressionCollection();
    for(UMaterialExpression* Expression:TArray<UMaterialExpression*>{
            World,Projection,Sand,VertexNormal,GeometricNormal,Coverage,SandTint,SandColor,DrySand,FlatSand})
        Expressions.AddExpression(Expression);
    auto Blend=[&](FExpressionInput& Output, UMaterialExpression* Layer) {
        auto* Mix=NewObject<UMaterialExpressionLinearInterpolate>(Material);
        Mix->A=Output;
        Mix->B.Connect(0,Layer);
        Mix->Alpha.Connect(0,Coverage);
        Expressions.AddExpression(Mix);
        Output.Connect(0,Mix);
    };
    auto* Data=Material->GetEditorOnlyData();
    Blend(Data->BaseColor,SandColor);
    Blend(Data->Roughness,DrySand);
    Blend(Data->Normal,FlatSand);
    Material->PostEditChange();

    const FString File=FPackageName::LongPackageNameToFilename(PackageName,FPackageName::GetAssetPackageExtension());
    FSavePackageArgs Save;
    Save.TopLevelFlags=RF_Public|RF_Standalone;
    checkf(UPackage::SavePackage(Package,Material,*File,Save),TEXT("Could not save %s"),*File);
    return Material;
#else
    return Original;
#endif
}

float ValleyAxis(float X) {
    return WidthScale*(245.f*FMath::Sin(X/1170.f)+89.f*FMath::Sin(X/620.f+1.1f));
}

float FormerRoadOffset(float X) {
    return WidthScale*(RouteSpacing*.5f+12.f*FMath::Sin(X/1130.f+.4f));
}

struct FDune {
    FVector2f Center;
    FVector2f Along;
    float HalfLength,WindwardWidth,Rise,Curve,RadiusSquared;

    FDune(float AtX,float AtClearance,float Length,float Width,float Height,float Angle,float Bend)
        :Center(AtX,AtClearance),Along(FVector2f(1.f,0.f).GetRotated(Angle)),
         HalfLength(Length),WindwardWidth(Width),Rise(Height),Curve(Bend),
         RadiusSquared(FMath::Square(Length+FMath::Max(Width,.48f*Width+Bend))) {}
};

float DuneHeight(TArrayView<const FDune> Dunes,float X,float RoadClearance) {
    float Height=0.f;
    for(const FDune& Dune:Dunes) {
        const FVector2f Delta=FVector2f(X,RoadClearance)-Dune.Center;
        if(Delta.SquaredLength()>Dune.RadiusSquared)continue;
        const float T=FVector2f::DotProduct(Delta,Dune.Along)/Dune.HalfLength;
        const float Wings=1.f-FMath::SmoothStep(.08f,1.f,FMath::Abs(T));
        if(Wings<=0.f)continue;
        const float Across=FVector2f::CrossProduct(Dune.Along,Delta)-Dune.Curve*FMath::Square(T);
        const float Width=Dune.WindwardWidth*(Across>0.f?.48f:1.f)*FMath::Lerp(.55f,1.f,Wings);
        const float Profile=1.f-FMath::SmoothStep(0.f,Width,FMath::Abs(Across));
        const float Crest=Dune.Rise*Wings*Profile;
        // Blend the saddles where two crests overlap while keeping the open sand flat.
        constexpr float BlendDepth=48.f;
        const float Overlap=FMath::Max(0.f,1.f-FMath::Abs(Height-Crest)/BlendDepth);
        const float BlendWeight=FMath::SmoothStep(0.f,BlendDepth,FMath::Min(Height,Crest));
        Height=FMath::Max(Height,Crest)+.25f*BlendDepth*FMath::Square(Overlap)*BlendWeight;
    }
    return Height;
}

float SouthernDuneHeight(float X,float RoadClearance) {
    if(RoadClearance<=450.f||RoadClearance>=6800.f)return 0.f;
    // Two near groups bend away from the terraces, with open sand between
    // their tapering ends. Farther out, the crests run at different offsets.
    static const FDune Dunes[]={
        {-2360,1120,1460, 960,206,21,270}, { -170, 820,1220, 920,218,14,310},
        {  990,1280,1490,1040,274,24,340}, { 1850,1990,1100, 770,164,29,190},
        { 3770, 830,1360, 950,248,14,360}, { 4990,1460,1370,1140,298,23,370},
        { 6120, 890, 960, 730,148,19,225}, { 7360,1320,1550,1190,285,30,420},
        { 9230, 890,1180, 900,183,17,260}, {10900,1360,1600,1160,275,26,430},
        {12830, 940,1060, 850,179,20,245},

        {-2720,3060,1650,1260,279,30,415}, {-1130,2400,1340,1070,245,16,385},
        {  440,3420,1720,1280,302,26,460}, { 2510,3460,1120, 980,214,21,345},
        { 4020,2670,1460,1190,311,32,450}, { 5580,3420,1640,1250,275,17,385},
        { 6730,2570,1090, 980,208,27,320}, { 8160,3500,1730,1350,324,20,485},
        { 9950,2680,1460,1030,245,31,377}, {12230,3500,1810,1310,316,22,485},

        {-1780,4700,1740,1260,273,21,435}, { 1170,5050,1820,1360,290,30,480},
        { 3280,4690,1450,1110,216,17,355}, { 6140,5260,1810,1420,308,27,490},
        { 8730,4730,1540,1150,265,24,385}, {11610,5120,1840,1460,297,31,500},
    };
    return DuneHeight(Dunes,X,RoadClearance)*FMath::SmoothStep(450.f,790.f,RoadClearance)*
        (1.f-FMath::SmoothStep(5550.f,6800.f,RoadClearance));
}

float WesternSandMask(float X,float Y) {
    // Same corner bounds as RockyDesert.ush.
    return FMath::SmoothStep(-2400.f,-1450.f,X)*(1.f-FMath::SmoothStep(320.f,1120.f,X))*
        FMath::SmoothStep(-3900.f,-3120.f,Y)*(1.f-FMath::SmoothStep(-1420.f,-960.f,Y));
}

float WesternDuneHeight(float X,float RoadClearance) {
    if(RoadClearance<=180.f)return 0.f;
    static const FDune Dunes[]={
        {-1130,595,880,550,78,19,144}, {-490,800,760,490,102,7,170},
        {180,490,630,470,72,-18,132},
    };
    return DuneHeight(Dunes,X,RoadClearance)*FMath::SmoothStep(180.f,375.f,RoadClearance);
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
        const float Ramp=FMath::SmoothStep(-Shelf.Width*1.22f,Shelf.Width*.70f,Spread+104.f*Nose);
        const float Sandbank=Shelf.Rise*.52f*Ramp*(1.f-FMath::SmoothStep(.14f,1.44f,Foot));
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

float ScannedSandRelief(FVector2D Wind,float Broad,float Sandbank) {
    const FVector2D Warp(71.f*Broad+39.f*Sandbank,52.f*Sandbank-17.f*Broad);
    const FVector2D UV=(Wind+Warp)/FVector2D(710.,505.);
    const float Deep=SandRelief(UV)-.394f;
    const float Fine=SandRelief(UV.GetRotated(37.)*1.73+FVector2D(.27,.61))-.394f;
    return .81f*Deep+.19f*Fine;
}

float SandPatchNoise(FVector2f UV) {
    // Match VSDesertDepositNoise so the surface relief follows the material patches.
    const FVector2f Cell(FMath::FloorToFloat(UV.X),FMath::FloorToFloat(UV.Y));
    const FVector2f T=UV-Cell;
    const float U=T.X*T.X*(3.f-2.f*T.X),V=T.Y*T.Y*(3.f-2.f*T.Y);
    const auto Hash=[](float X,float Y) {
        FVector3f P(FMath::Frac(X*.1031f),FMath::Frac(Y*.11369f),FMath::Frac(X*.13787f));
        P+=FVector3f(FVector3f::DotProduct(P,FVector3f(P.Y,P.Z,P.X)+FVector3f(19.19f)));
        return FMath::Frac((P.X+P.Y)*P.Z);
    };
    const float Low=FMath::Lerp(Hash(Cell.X,Cell.Y),Hash(Cell.X+1.f,Cell.Y),U);
    const float High=FMath::Lerp(Hash(Cell.X,Cell.Y+1.f),Hash(Cell.X+1.f,Cell.Y+1.f),U);
    return FMath::Lerp(Low,High,V);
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
    const float Offset=FormerRoadOffset(X)+DesertOutsideShift*.5f;
    return ValleyAxis(X)+(Route==0?Offset:-Offset);
}

double ASiegeGameMode::WidenDesertY(float X,double Y) {
    // Keep the inner shoulders fixed and widen only the band between the road edges.
    const double Across=Y-ValleyAxis(X);
    const double InnerEdge=FormerRoadOffset(X)-FormerDesertRoadHalfWidth;
    const double InRoad=FMath::Clamp(FMath::Abs(Across)-InnerEdge,0.,2.*FormerDesertRoadHalfWidth);
    return Y+FMath::Sign(Across)*InRoad*(DesertRoadWidening-1.);
}

float ASiegeGameMode::DesertRoadElevation(float X,int32) {
    return 38.f*FMath::Sin(X/1400.f)+14.f*FMath::Sin(X/610.f+.9f);
}

int32 ASiegeGameMode::GroundRouteAt(float X,float Y) const {
    if(!IsDesertMission())return 0;
    const float Center=ValleyAxis(X);
    return Y<Center?1:0;
}

bool ASiegeGameMode::TowerCanReachRoute(const FSiegePad& Pad,const FSiegeOrc& Enemy) const {
    return !IsDesertMission()||Enemy.Kind==2||
        GroundRouteAt(Pad.Position.X,Pad.Position.Y)==GroundRouteAt(Enemy.Position.X,Enemy.Position.Y);
}

FVector2f ASiegeGameMode::DesertPadSite(int32 Index) {
    constexpr int32 PadsPerRoute=MissionPadCount/2;
    const int32 Route=Index/PadsPerRoute;
    const int32 Pad=Index%PadsPerRoute;
    const FPadSite& Site=PadLayout[Route][Pad];
    const float Offset=Site.Offset*WidthScale+(Site.Outer?FormerRoadOffset(Site.X)+DesertOutsideShift:0.f);
    return {Site.X,ValleyAxis(Site.X)+(Route==0?Offset:-Offset)};
}

float ASiegeGameMode::DesertGroundHeight(float X,float Y) const {
    const int32 Route=GroundRouteAt(X,Y);
    const float Offset=FormerRoadOffset(X);
    const float WorldBand=Y-ValleyAxis(X);
    const float InnerEdge=Offset-FormerDesertRoadHalfWidth;
    const float InRoad=FMath::Clamp(FMath::Abs(WorldBand)-InnerEdge,0.f,2.f*DesertRoadHalfWidth);
    const float FormerBand=FMath::Abs(WorldBand)-InRoad*(1.f-1.f/DesertRoadWidening);
    const float Across=FMath::Abs(FormerBand-Offset)/WidthScale;
    const float Band=FMath::Sign(WorldBand)*FormerBand/WidthScale;
    const FVector2D At(X,Band);
    const float Grade=DesertRoadElevation(X,Route);
    const float Broad=FMath::PerlinNoise2D(At/920.+FVector2D(14.5,31.7));
    const float Sandbank=FMath::PerlinNoise2D(At/FVector2D(412.,655.)+FVector2D(42.8,29.3));
    const float Shoulder=FMath::SmoothStep(215.f,798.f,Across+49.f*Sandbank);
    const float Outer=FMath::SmoothStep(835.f,1670.f,FMath::Abs(Band));
    const float CrestWidth=298.f+31.f*FMath::Sin(X/450.f)+37.f*Broad;
    const float RidgeEdge=1.f-FMath::SmoothStep(CrestWidth,523.f+87.f*Sandbank,FMath::Abs(Band+55.f*Sandbank));
    const float Ridge=RidgeEdge*(RidgeRise+FMath::Max(-20.f,31.f*Broad+29.f*Sandbank+8.f*FMath::Sin(X/347.f)));
    const bool bSouthernSide=Route==0;
    const float Uplands=bSouthernSide?0.f:DesertUplands(X,Band+190.f,Sandbank);
    const float BackSlope=FMath::SmoothStep(1860.f,3070.f,FMath::Abs(Band));
    const float OpenSand=Outer*(54.f+Uplands*(.73f+.22f*BackSlope)+38.f*Broad);

    // Broad wind deposits curve around the uplands. Fine ripples are shaded in
    // the material, so the terrain triangles carry only shallow surface texture.
    const FVector2D Wind(.82*X+.57*Y,-.57*X+.82*Y);
    const float Phase=Wind.Y/137.+1.2*FMath::Sin(Wind.X/430.)+.52*FMath::Sin(Wind.X/245.+Wind.Y/570.);
    const float Crest=.5f+.5f*FMath::Sin(Phase);
    const float Drift=(FMath::Square(Crest)-.20f)*FMath::Lerp(14.f,34.f,Outer)*
        Shoulder*(1.f-RidgeEdge);
    const float Relief=SandRelief(Wind/FVector2D(1120.,670.)+FVector2D(.21*Broad,.14*Sandbank))-.40f;
    const float ReliefGain=FMath::Lerp(2.f,9.f,Shoulder);
    const float RoadClearance=bSouthernSide?Y-DesertRoadCenter(X,Route)-DesertRoadHalfWidth:0.f;
    const float WestSand=WesternSandMask(X,Y);
    const float NorthClearance=DesertRoadCenter(X,1)-DesertRoadHalfWidth-Y;
    const float Dunes=SouthernDuneHeight(X,RoadClearance)+WestSand*WesternDuneHeight(X,NorthClearance);
    float SandDetail=Drift+Relief*ReliefGain;
    if(RoadClearance>260.f) {
        // Match the material regions in RockyDesert.ush for the old, muted and full sand.
        const double Region=.55*FMath::Sin(Wind.X/665.+.95*FMath::Sin(Wind.Y/480.))+
            .29*FMath::Sin(Wind.Y/425.-.52*FMath::Sin(Wind.X/615.))+
            .16*FMath::Sin(Wind.X/280.+Wind.Y/345.+1.4);
        const float ScanCover=FMath::SmoothStep(-.49,-.21,Region);
        if(ScanCover>0.f) {
            const float FullRelief=FMath::SmoothStep(.06,.38,Region);
            const float SourceRelief=FMath::Lerp(15.f,45.f,FullRelief)*ScannedSandRelief(Wind,Broad,Sandbank);
            const float ShoulderFade=FMath::SmoothStep(260.f,680.f,RoadClearance);
            SandDetail=FMath::Lerp(SandDetail,SourceRelief,ScanCover*ShoulderFade);
        }
    }
    const float StoneShoulder=bSouthernSide?0.f:SandOnStone(X,Band);
    const float SandBed=Grade+Ridge+OpenSand+StoneShoulder;
    const float UpperSand=(1.f-FMath::SmoothStep(780.f,1440.f,Y))*(1.f-FMath::SmoothStep(440.f,720.f,SandBed))
        *FMath::SmoothStep(-75.f,120.f,FMath::Abs(Y-DesertRoadCenter(X,Route))-DesertRoadHalfWidth);
    if(UpperSand>0.f) {
        const FVector2f W(Wind);
        const float Patch=.72f*SandPatchNoise(W/FVector2f(510.f,340.f)+FVector2f(13.4f,8.2f))+
            .28f*SandPatchNoise(W/FVector2f(250.f,170.f)+FVector2f(5.7f));
        const float ScannedCover=FMath::Max(.85f*FMath::SmoothStep(.64f,.82f,Patch),.93f*WestSand);
        if(ScannedCover>0.f)SandDetail=FMath::Lerp(SandDetail,45.f*ScannedSandRelief(Wind,Broad,Sandbank),UpperSand*ScannedCover);
    }

    const float Base=SandBed+SandDetail;
    float Surface=Base;
    float DuneClearance=1.f;
    constexpr int32 PadsPerRoute=MissionPadCount/2;
    if(FMath::Abs(Band)<=1840.f&&X>=245.f&&X<=6000.f)for(int32 I=0;I<MissionPadCount;++I) {
        const FVector2f Site=DesertPadSite(I);
        const float Along=X-Site.X,AcrossPad=Y-Site.Y;
        const bool NorthShelf=I>=PadsPerRoute&&PadLayout[1][I-PadsPerRoute].Outer;
        if(NorthShelf) {
            if(FMath::Abs(Along)>=580.f||AcrossPad<-560.f||AcrossPad>255.f)continue;
            const float Cross=AcrossPad+65.f-.11f*Along;
            const float Ledge=FMath::Square(Along/580.f)+FMath::Square(Cross/(Cross>0.f?240.f:425.f));
            const float Dist=FVector2f(Along,AcrossPad).Size();
            const float Flat=1.f-FMath::SmoothStep(150.f,255.f,Dist);
            const float Feather=(1.f-FMath::SmoothStep(.10f,1.f,Ledge))*(1.f-FMath::SmoothStep(145.f,255.f,AcrossPad));
            const float Weight=FMath::Max(Flat,Feather);
            Surface=FMath::Lerp(Surface,DesertRoadElevation(Site.X,1)+NorthShelfRise,Weight);
            DuneClearance=FMath::Min(DuneClearance,1.f-Weight);
            continue;
        }
        if(FMath::Abs(Along)>475.f||FMath::Abs(AcrossPad)>260.f*WidthScale)continue;
        const float Dist=FVector2f(Along,AcrossPad).Size();
        DuneClearance=FMath::Min(DuneClearance,FMath::SmoothStep(160.f,255.f,Dist));
        const float ShelfHeight=DesertRoadElevation(Site.X,Route)+RidgeRise;
        const bool OuterSite=FMath::Abs(Site.Y-ValleyAxis(Site.X))>600.f*WidthScale;
        if(OuterSite) {
            const float Radius=FMath::Square(Along/470.f)+FMath::Square(AcrossPad/(257.f*WidthScale));
            const float Bank=(1.f-FMath::SmoothStep(.17f,1.f,Radius))*FMath::SmoothStep(320.f,487.f,Across);
            Surface=FMath::Max(Surface,FMath::Lerp(Base,ShelfHeight-4.f,Bank));
        }
        if(Dist<178.f)Surface=FMath::Lerp(Surface,ShelfHeight,1.f-FMath::SmoothStep(131.f,178.f,Dist));
    }
    Surface+=Dunes*DuneClearance;
    if(Y<DemoMountainFront) {
        const auto& Mountain=DemoMountain();
        const float Blend=Mountain.BlendAt(X,Y)*FMath::SmoothStep(540.f,865.f,NorthClearance);
        if(Blend>0.f)return FMath::Lerp(Surface,Mountain.HeightAt(X,Y),Blend);
    }
    return Surface;
}

void ASiegeGameMode::CreateDesertScenery() {
    const auto& Mountain=DemoMountain();
    TMap<UMaterialInterface*,UMaterialInstanceDynamic*> DemoStoneFinishes;
    for(const auto& Group:Mountain.MeshGroups) {
        auto* Mesh=LoadObject<UStaticMesh>(nullptr,*Group.AssetPath);
        checkf(Mesh,TEXT("Missing Rocky Desert demo mesh %s"),*Group.AssetPath);
        auto* Batch=NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
        Batch->SetStaticMesh(Mesh);
        Batch->SetMobility(EComponentMobility::Static);
        Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Batch->SetCanEverAffectNavigation(false);
        Batch->ComponentTags.Add(TEXT("RockyDesertRock"));
        const FString MeshName=Mesh->GetName();
        const bool bSmallRock=MeshName.StartsWith(TEXT("SM_Small_Rock"));
        if(MeshName.StartsWith(TEXT("SM_Rock"))||bSmallRock) {
            // Reproduce the demo's sandstone palette under the brighter gameplay fill light.
            const FLinearColor StoneTint(.92f,.54f,.34f);
            for(int32 Slot=0;Slot<Mesh->GetStaticMaterials().Num();++Slot) {
                auto* Original=Mesh->GetMaterial(Slot);
                auto*& Finish=DemoStoneFinishes.FindOrAdd(Original);
                if(!Finish) {
                    Finish=UMaterialInstanceDynamic::Create(Original,this);
                    Finish->SetVectorParameterValue(TEXT("Color"),StoneTint);
                    Finish->SetVectorParameterValue(TEXT("Color2"),StoneTint);
                    FLinearColor SandColor;
                    if(Original->GetVectorParameterValue(FMaterialParameterInfo(TEXT("SandColor")),SandColor))
                        Finish->SetVectorParameterValue(TEXT("SandColor"),SandColor*FLinearColor(.97f,.84f,.69f));
                }
                Batch->SetMaterial(Slot,Finish);
            }
        }
        Batch->bAutoRebuildTreeOnInstanceChanges=false;
        Batch->RegisterComponent();
        Batch->AddInstances(Group.Instances,false,true,false);
        Batch->BuildTreeIfOutdated(false,true);
    }

    TArray<UHierarchicalInstancedStaticMeshComponent*> Batches;
    TArray<FBox> Bounds;
    TMap<UMaterialInterface*,UMaterialInstanceDynamic*> Finishes;
    for(int32 Index=0;Index<UE_ARRAY_COUNT(DesertMeshes);++Index) {
        const FString MeshPath=DesertMeshes[Index];
        const FString Path=TEXT("/Game/RockyDesert/Meshes/")+MeshPath+TEXT(".")+MeshPath;
        auto* Mesh=LoadObject<UStaticMesh>(nullptr,*Path);
        checkf(Mesh,TEXT("Missing Rocky Desert mesh %s"),*Path);
        auto* Batch=NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
        Batch->SetStaticMesh(Mesh);
        Batch->SetMobility(EComponentMobility::Static);
        Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Batch->SetCanEverAffectNavigation(false);
        Batch->ComponentTags.Add(TEXT("RockyDesertRock"));
        Batch->bAutoRebuildTreeOnInstanceChanges=false;
        if(Index<2) {
            for(int32 Slot=0;Slot<Mesh->GetStaticMaterials().Num();++Slot)Batch->SetMaterial(Slot,RockMaterial);
        } else if(Index<FirstGrassMesh) {
            auto* Original=Mesh->GetMaterial(0);
            auto*& Finish=Finishes.FindOrAdd(Original);
            if(!Finish) {
                Finish=UMaterialInstanceDynamic::Create(SandCoveredRock(Original->GetMaterial()),this);
                Finish->CopyMaterialUniformParameters(Original);
                Finish->SetVectorParameterValue(TEXT("Color"),FLinearColor(.68f,.55f,.42f));
                Finish->SetVectorParameterValue(TEXT("Color2"),FLinearColor(.75f,.61f,.48f));
                Finish->SetTextureParameterValue(TEXT("ScannedSand"),GroundMaterial->K2_GetTextureParameterValue(TEXT("Deposit")));
                FLinearColor Dust;
                if(Original->GetVectorParameterValue(FMaterialParameterInfo(TEXT("SandColor")),Dust))
                    Finish->SetVectorParameterValue(TEXT("SandColor"),Dust*FLinearColor(1.08f,1.02f,.91f));
            }
            Batch->SetMaterial(0,Finish);
        }
        Batch->RegisterComponent();
        Batches.Add(Batch);
        Bounds.Add(Mesh->GetBoundingBox());
    }

    auto Place=[&](int32 Variant,float X,float Y,FRotator Rotation,FVector Scale,float Exposed,bool OnNorthShelf=false) {
        if(Y<DemoMountainFront) {
            const float FrontBlend=OnNorthShelf?
                FMath::SmoothStep(540.f,865.f,DesertRoadCenter(X,1)-DesertRoadHalfWidth-Y):1.f;
            if(Mountain.BlendAt(X,Y)*FrontBlend>.25f)return;
        }
        if(Variant<FirstGrassMesh&&Y>DesertRoadCenter(X,0)+DesertRoadHalfWidth)return;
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
            const float Band=B-ValleyAxis(A);
            const float Sand=Variant<2&&!OnNorthShelf?SandOnStone(A,(Band-FMath::Sign(Band)*DesertOutsideShift)/WidthScale)*.95f:0.f;
            return Height(A,B)-Sand;
        };
        const float CenterGround=Bedrock(X,Y);
        const float FootDepth=FMath::Min3(CenterGround,Bedrock(X,Y+Box.Max.Y*.48),Bedrock(X,Y+Box.Min.Y*.48));
        const float Bed=FMath::Lerp(CenterGround,FootDepth,.51f);
        const float Bottom=Bed-(Box.Max.Z-Box.Min.Z)*(1.f-Exposed);
        Batches[Variant]->AddInstance(FTransform(Rotation,FVector(X,Y,Bottom-Box.Min.Z),Scale),true);
    };

    // Low, partially buried plates expose the edges of the northern bedrock shelves.
    constexpr int32 PadsPerRoute=MissionPadCount/2;
    for(int32 I=0;I<PadsPerRoute;++I) {
        if(!PadLayout[1][I].Outer)continue;
        const FVector Site=Pads[I+PadsPerRoute].Position;
        const float Side=I%4==1?1.f:-1.f;
        const FVector FirstSize=Bounds[0].GetSize();
        const FVector SecondSize=Bounds[1].GetSize();
        const FRotator UnderlayRotation(0.f,Side*12.f,0.f);
        const FVector UnderlayScale=FVector(350.,305.,61.)/SecondSize;
        const FBox Underlay=Bounds[1].TransformBy(FTransform(UnderlayRotation,FVector::ZeroVector,UnderlayScale));
        const FVector Center=Underlay.GetCenter();
        const FVector Placement=Site-FVector(Center.X,Center.Y,8.+Underlay.Max.Z);
        Batches[1]->AddInstance(FTransform(UnderlayRotation,Placement,UnderlayScale),true);
        Place(0,Site.X-Side*295.f,Site.Y-85.f,FRotator(-3.f,Side*14.f,7.f),
            FVector(236.,172.,65.)/FirstSize,.49f,true);
        Place(1,Site.X+Side*169.f,Site.Y-245.f,FRotator(5.f,-Side*21.f,-6.f),
            FVector(280.,155.,73.)/SecondSize,.46f,true);
    }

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
            const float Band=(Shelf.Cross+OutcropSetback+Layer.Across*Shelf.Width)*Shelf.Side+Twist*Along;
            const float Y=ValleyAxis(X)+WidthScale*Band+FMath::Sign(Band)*DesertOutsideShift;
            const FRotator Rotation(StoneRandom.FRandRange(-3.f,5.f),Shelf.Yaw+StoneRandom.FRandRange(-11.f,11.f),
                Shelf.Side*StoneRandom.FRandRange(3.f,11.f));
            const double Width=StoneRandom.FRandRange(.88f,1.08f);
            // The rock wall now forms the backdrop directly behind the north terraces.
            if(Shelf.Side<0&&X>=-650.f&&X<=MissionLength()+650.f)continue;
            Place(Layer.Mesh,X,Y,Rotation,Layer.Scale*FVector(Width,Width,Shelf.Rise/240.f),Layer.Exposed);
        }
    }

    FRandomStream Random(427031);
    for(int32 I=0;I<535;++I) {
        const bool Scree=I<91,Grass=I>=455;
        const auto& Shelf=StoneShelves[Random.RandRange(0,UE_ARRAY_COUNT(StoneShelves)-1)];
        const float X=Shelf.X+Random.FRandRange(-.95f,.95f)*Shelf.Length;
        const float Band=Shelf.Side*(Shelf.Cross+OutcropSetback+Random.FRandRange(-1.06f,.34f)*Shelf.Width);
        const float Y=ValleyAxis(X)+WidthScale*Band+FMath::Sign(Band)*DesertOutsideShift;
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
        Place(Stone.Mesh, Stone.X, ValleyAxis(Stone.X) + WidthScale*Stone.Offset,
            FRotator(3., Stone.Yaw, -4.), Scale, .49f);
    }
    for(auto* Batch:Batches)Batch->BuildTreeIfOutdated(false,true);
}
