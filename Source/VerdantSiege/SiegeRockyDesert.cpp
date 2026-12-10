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
constexpr float OutcropSetback=265.f;
constexpr int32 SandReliefSize=256;
constexpr float DemoMountainFront=-2600.f;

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
constexpr const TCHAR* DesertCliffs[]={
    TEXT("Cliffs/cliff_01"),TEXT("Cliffs/cliff_02"),
    TEXT("Cliffs/split_cliff_01"),TEXT("Cliffs/split_cliff_02")
};
struct FEscarpment {
    float X, HalfLength, Toe, FaceDepth, PlateauDepth, Rise, Sweep;
    int32 Side, Cliff;
};
constexpr FEscarpment Escarpments[]={
    { -710,1490,2380,488,1450,1050,  370,-1,2},
    { 1380,2030,2130,465,1530,1410, -320,-1,1},
    { 3850,1840,1840,420,1190, 940,  310,-1,3},
    { 6010,2050,2180,570,1550,1360, -420,-1,0},
    { 8610,1810,2460,470,1430,1190,  310,-1,2},
    {11290,2200,2830,550,1570,1540, -420,-1,1},
    { -560,1520,2640,540,1210, 760, -350, 1,3},
    { 1660,1920,2250,410,1420,1140,  360, 1,0},
    { 4670,2110,1880,405,1550,1290, -450, 1,2},
    { 6690,1580,2340,440,1080, 845,  390, 1,3},
    { 8860,2120,2470,575,1560,1350,  420, 1,1},
    {11640,2260,2940,500,1650,1450, -380, 1,0}
};

float EscarpmentToe(const FEscarpment& Scarp,float Along) {
    const float T=Along/Scarp.HalfLength;
    const float SpurCenter=-.35f+.14f*Scarp.Cliff;
    const float Spur=1.f-FMath::Clamp(FMath::Abs(T-SpurCenter)/(T<SpurCenter?.51f:.34f),0.f,1.f);
    const float Joint=1.f-FMath::Clamp(FMath::Abs(T-(.57f-.10f*Scarp.Cliff))/.12f,0.f,1.f);
    return Scarp.Toe+Scarp.Sweep*T+194.f*FMath::Abs(T)-132.f*Spur+118.f*Joint;
}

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

float DesertEscarpmentHeight(float X,float Band) {
    const float Across=Band;
    if(Across<1490.f)return 0.f;
    float Height=0.f;
    for(const FEscarpment& Scarp:Escarpments) {
        const float Along=X-Scarp.X;
        if(Band*Scarp.Side<0.f||FMath::Abs(Along)>=Scarp.HalfLength)continue;
        const float FromToe=Across-EscarpmentToe(Scarp,Along);
        if(FromToe<-440.f||FromToe>Scarp.FaceDepth+Scarp.PlateauDepth)continue;

        const float Face=FromToe/Scarp.FaceDepth;
        const float Talus=FMath::SmoothStep(-.56f,.38f,Face);
        const float LowerFace=FMath::Clamp((Face-.27f)/.20f,0.f,1.f);
        const float UpperFace=FMath::Clamp((Face-.72f)/.24f,0.f,1.f);
        const float Back=1.f-FMath::SmoothStep(Scarp.FaceDepth+Scarp.PlateauDepth*.23f,
            Scarp.FaceDepth+Scarp.PlateauDepth,FromToe);
        const float End=1.f-FMath::SmoothStep(.53f,1.f,FMath::Abs(Along)/Scarp.HalfLength);
        const float StrikeTilt=.054f*Along/Scarp.HalfLength*FMath::Sign(Scarp.Sweep);
        const float FaceHeight=.23f*Talus+.30f*LowerFace+(.47f+StrikeTilt)*UpperFace;
        Height=FMath::Max(Height,Scarp.Rise*FaceHeight*Back*End);
    }
    return Height*FMath::SmoothStep(1490.f,1690.f,Across);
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
    const float Center=IsAncientValley()?
        (AncientRoadCenter(X,0)+AncientRoadCenter(X,1))*.5f:ValleyAxis(X);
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
    const float Uplands=DesertUplands(X,Band-FMath::Sign(Band)*190.f,Sandbank);
    const float BackSlope=FMath::SmoothStep(1860.f,3070.f,FMath::Abs(Band));
    const float Dunes=Uplands*(.73f+.22f*BackSlope);
    const float Escarpment=DesertEscarpmentHeight(X,Band);
    const float SandReliefWeight=1.f-FMath::SmoothStep(240.f,600.f,Escarpment);
    // Keep the rock benches planar while the surrounding sand forms aprons.
    const float OuterRelief=FMath::Max(Dunes,Escarpment+SandReliefWeight*.38f*Dunes);
    const float OpenSand=Outer*(54.f+OuterRelief+38.f*Broad*SandReliefWeight);

    // Broad wind deposits curve around the uplands. Fine ripples are shaded in
    // the material, so the terrain triangles carry only shallow surface texture.
    const FVector2D Wind(.82*X+.57*Y,-.57*X+.82*Y);
    const float Phase=Wind.Y/137.+1.2*FMath::Sin(Wind.X/430.)+.52*FMath::Sin(Wind.X/245.+Wind.Y/570.);
    const float Crest=.5f+.5f*FMath::Sin(Phase);
    const float Drift=(FMath::Square(Crest)-.20f)*FMath::Lerp(14.f,34.f,Outer)*
        Shoulder*(1.f-RidgeEdge);
    const float Relief=SandRelief(Wind/FVector2D(1120.,670.)+FVector2D(.21*Broad,.14*Sandbank))-.40f;
    const float ReliefGain=FMath::Lerp(2.f,9.f,Shoulder);
    const float SandDetail=Drift+Relief*ReliefGain+SandOnStone(X,Band);
    const float Base=Grade+Ridge+OpenSand+SandReliefWeight*SandDetail;
    if(Y<DemoMountainFront) {
        const auto& Mountain=DemoMountain();
        const float Blend=Mountain.BlendAt(X,Y);
        if(Blend>0.f)return FMath::Lerp(Base,Mountain.HeightAt(X,Y),Blend);
    }
    if(FMath::Abs(Band)>1840.f||X<245.f||X>6000.f)return Base;

    float Surface=Base;
    for(int32 I=0;I<MissionPadCount;++I) {
        const FVector2f Site=DesertPadSite(I);
        const float Along=X-Site.X,AcrossPad=Y-Site.Y;
        if(FMath::Abs(Along)>475.f||FMath::Abs(AcrossPad)>260.f*WidthScale)continue;
        const float Dist=FVector2f(Along,AcrossPad).Size();
        const float ShelfHeight=DesertRoadElevation(Site.X,Route)+RidgeRise;
        const bool OuterSite=FMath::Abs(Site.Y-ValleyAxis(Site.X))>600.f*WidthScale;
        if(OuterSite) {
            const float Radius=FMath::Square(Along/470.f)+FMath::Square(AcrossPad/(257.f*WidthScale));
            const float Bank=(1.f-FMath::SmoothStep(.17f,1.f,Radius))*FMath::SmoothStep(320.f,487.f,Across);
            Surface=FMath::Max(Surface,FMath::Lerp(Base,ShelfHeight-4.f,Bank));
        }
        if(Dist<178.f)Surface=FMath::Lerp(Surface,ShelfHeight,1.f-FMath::SmoothStep(131.f,178.f,Dist));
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
        if(MeshName.StartsWith(TEXT("SM_Rock"))||MeshName.StartsWith(TEXT("SM_Small_Rock"))) {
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
    constexpr int32 FirstCliff=UE_ARRAY_COUNT(DesertMeshes);
    for(int32 Index=0;Index<FirstCliff+UE_ARRAY_COUNT(DesertCliffs);++Index) {
        const bool bCliff=Index>=FirstCliff;
        const FString MeshPath=bCliff?DesertCliffs[Index-FirstCliff]:DesertMeshes[Index];
        const FString Folder=bCliff?TEXT("/Game/Cliff_Rock_Pack01/Meshes/"):TEXT("/Game/RockyDesert/Meshes/");
        const FString Path=Folder+MeshPath+TEXT(".")+FPaths::GetCleanFilename(MeshPath);
        auto* Mesh=LoadObject<UStaticMesh>(nullptr,*Path);
        checkf(Mesh,TEXT("Missing Rocky Desert mesh %s"),*Path);
        auto* Batch=NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
        Batch->SetStaticMesh(Mesh);
        Batch->SetMobility(EComponentMobility::Static);
        Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Batch->SetCanEverAffectNavigation(false);
        Batch->ComponentTags.Add(TEXT("RockyDesertRock"));
        Batch->bAutoRebuildTreeOnInstanceChanges=false;
        if(bCliff||Index<2) {
            if(bCliff)Batch->ComponentTags.Add(TEXT("DesertMassif"));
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

    auto Place=[&](int32 Variant,float X,float Y,FRotator Rotation,FVector Scale,float Exposed) {
        if(Y<DemoMountainFront&&Mountain.BlendAt(X,Y)>.25f)return;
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
            const float Sand=Variant<2?SandOnStone(A,(Band-FMath::Sign(Band)*DesertOutsideShift)/WidthScale)*.95f:0.f;
            return Height(A,B)-Sand;
        };
        const float CenterGround=Bedrock(X,Y);
        const float FootDepth=FMath::Min3(CenterGround,Bedrock(X,Y+Box.Max.Y*.48),Bedrock(X,Y+Box.Min.Y*.48));
        const float Bed=FMath::Lerp(CenterGround,FootDepth,.51f);
        const float Bottom=Bed-(Box.Max.Z-Box.Min.Z)*(1.f-Exposed);
        Batches[Variant]->AddInstance(FTransform(Rotation,FVector(X,Y,Bottom-Box.Min.Z),Scale),true);
    };

    // Embed fractured faces across the risers cut into the same terrain profile.
    FRandomStream FaceRandom(89831);
    for(const FEscarpment& Scarp:Escarpments) {
        for(int32 I=0;I<5;++I) {
            const float Along=Scarp.HalfLength*(-.70f+.35f*I+FaceRandom.FRandRange(-.08f,.08f));
            const bool Upper=I==1||I==3;
            const float X=Scarp.X+Along;
            const float Toe=EscarpmentToe(Scarp,Along);
            const float Band=(Toe+Scarp.FaceDepth*(Upper?.82f:.36f))*Scarp.Side;
            const float Y=ValleyAxis(X)+WidthScale*Band+Scarp.Side*DesertOutsideShift;
            const int32 Mesh=FirstCliff+(Scarp.Cliff+I)%UE_ARRAY_COUNT(DesertCliffs);
            const FVector Size=Bounds[Mesh].GetSize();
            const float Strike=FMath::RadiansToDegrees(FMath::Atan(
                (EscarpmentToe(Scarp,Along+30.f)-EscarpmentToe(Scarp,Along-30.f))*WidthScale*Scarp.Side/60.f));
            const float Yaw=Strike+(Scarp.Side>0?180.f:0.f)+FaceRandom.FRandRange(-17.f,17.f);
            const float Width=FaceRandom.FRandRange(.43f,.68f)*Scarp.HalfLength;
            const float Depth=FaceRandom.FRandRange(.88f,1.30f)*Scarp.FaceDepth;
            const float Rise=Scarp.Rise*(Upper?.70f:.52f)*FaceRandom.FRandRange(.80f,1.10f);
            const FRotator Rotation(FaceRandom.FRandRange(-11.f,11.f),Yaw,Scarp.Side*8.f);
            if(Scarp.Side>0)Place(Mesh,X,Y,Rotation,FVector(Width/Size.X,Depth/Size.Y,Rise/Size.Z),Upper?.51f:.40f);
        }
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
    // Chipped debris fans out below the tall faces and leaves stretches of clear sand.
    for(const FEscarpment& Scarp:Escarpments) {
        for(int32 Fan=0;Fan<3;++Fan) {
            const float Center=Scarp.HalfLength*Random.FRandRange(-.78f,.78f);
            for(int32 Chip=0;Chip<14;++Chip) {
                const float Runout=Random.FRand();
                const float Along=Center+Random.FRandRange(-1.f,1.f)*FMath::Lerp(82.f,330.f,Runout);
                const float X=Scarp.X+Along;
                const float Band=(EscarpmentToe(Scarp,Along)+138.f-590.f*Runout)*Scarp.Side;
                const float Y=ValleyAxis(X)+WidthScale*Band+Scarp.Side*DesertOutsideShift;
                const int32 Mesh=Random.RandRange(2,7);
                const FVector Size=Bounds[Mesh].GetSize();
                const float Width=FMath::Lerp(58.f,15.f,Runout)*Random.FRandRange(.52f,1.35f);
                const float Scale=Width/FMath::Max(Size.X,Size.Y);
                const FRotator Rotation(-5.f,Random.FRandRange(0.f,360.f),8.f);
                if(Scarp.Side>0)Place(Mesh,X,Y,Rotation,FVector(Scale,Scale,Scale*.62f),.47f);
            }
        }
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
