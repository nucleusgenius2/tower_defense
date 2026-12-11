#include "SiegeWorld.h"
#include "SiegeSnowVillage.h"
#include "SiegeOutpost.h"
#include "Algo/Unique.h"
#include "Async/ParallelFor.h"
#include "ProceduralMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "KismetProceduralMeshLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace {
TArray<uint8> MeadowHeights,RoadHeights,StoneHeights;
float Noise(float X,float Y);
TArray<float> ScannedHeights;FVector2D ScanLow,ScanSpan;
float ScannedHeight(float X,float Y) {
    if(ScannedHeights.Num()!=512*512)return -10000;
    float U=(X-ScanLow.X)/ScanSpan.X*511,V=(Y-ScanLow.Y)/ScanSpan.Y*511;
    if(U<0||V<0||U>=511||V>=511)return -10000;
    int32 IX=FMath::FloorToInt(U),IY=FMath::FloorToInt(V);
    float A=ScannedHeights[IY*512+IX],B=ScannedHeights[IY*512+IX+1],C=ScannedHeights[(IY+1)*512+IX],D=ScannedHeights[(IY+1)*512+IX+1];
    if(FMath::Min(FMath::Min(A,B),FMath::Min(C,D))<-1000)return -10000;
    return FMath::Lerp(FMath::Lerp(A,B,U-IX),FMath::Lerp(C,D,U-IX),V-IY);
}
void CliffPlacement(int32 Side,int32 I,float& X,float& Y,float& Yaw,float& ScaleX,float& ScaleZ) {
    X=-520+I*510;Y=Side*(ASiegeGameMode::Edge(X,Side)+310+(I%3-1)*17);
    Yaw=(Side<0?0.f:180.f)+(I%3-1)*5.f;
    ScaleX=1.36f+(I%4)*.13f;ScaleZ=(215+Noise(X/800.f,Side*53.f)*118)/353.f;
}
float Detail(const TArray<uint8>& Data,float U,float V) {
    if(Data.Num()!=512*512)return .5f;
    U=(U-FMath::Floor(U))*512;V=(V-FMath::Floor(V))*512;int32 X=FMath::FloorToInt(U),Y=FMath::FloorToInt(V);
    auto At=[&](int32 XX,int32 YY){return Data[(YY&511)*512+(XX&511)]/255.f;};
    return FMath::Lerp(FMath::Lerp(At(X,Y),At(X+1,Y),U-X),FMath::Lerp(At(X,Y+1),At(X+1,Y+1),U-X),V-Y);
}
float Smooth(float A,float B,float X){float T=FMath::Clamp((X-A)/(B-A),0.f,1.f);return T*T*(3-2*T);}
float Hash(int32 X,int32 Y) {uint32 H=uint32(X)*1597334677u^uint32(Y)*3812015801u;H^=H>>16;H*=2246822519u;H^=H>>13;return float(H&0xffffff)/16777215.f;}
float Noise(float X,float Y) {
    int32 IX=FMath::FloorToInt(X),IY=FMath::FloorToInt(Y);float U=X-IX,V=Y-IY;U=U*U*(3-2*U);V=V*V*(3-2*V);
    return FMath::Lerp(FMath::Lerp(Hash(IX,IY),Hash(IX+1,IY),U),FMath::Lerp(Hash(IX,IY+1),Hash(IX+1,IY+1),U),V);
}
float Grain(float X,float Y) {
    return Noise(X*.0037f,Y*.0037f)*.58f+Noise(X*.0082f+19,Y*.0082f)*.28f+Noise(X*.019f,Y*.019f+43)*.14f;
}

constexpr float DetailedHalfHeight=4000.f;
constexpr float BackgroundTransition=1000.f;

float FarTerraceSandEdgeOffset(float X, float Y) {
    // Break up the east edge of the sand deposit above the last far-side pads.
    const float Extent = Smooth(3830, 4060, X) * (1-Smooth(4550, 4810, X)) *
        Smooth(-2470, -2210, Y) * (1-Smooth(-1010, -760, Y));
    if (Extent <= 0.f) return 0.f;

    const float Broad = Noise(Y/240.f+31.8f, 16.7f);
    const float Fingers = Noise((X+.48f*Y)/180.f+43, Y/142.f+61);
    const float Fray = Noise(X/48.f+59, Y/60.f+8);
    return Extent * (26.f + 260.f * Smooth(.28f, .72f, .74f*Broad+.26f*Fingers) + 54.f*Fray);
}

TArray<float> TerrainAxis(float Center,float DetailedRadius,float OuterRadius,float VertexStep,
    float Transition=BackgroundTransition) {
    TArray<float> Distances{0.f};
    // Narrow eroded joints need several vertices across their width. All
    // neighboring tiles share this axis, including the same boundary normals.
    for(float D=VertexStep;D<=DetailedRadius;D+=VertexStep) Distances.Add(D);
    for(float D=DetailedRadius+100.f;D<=DetailedRadius+Transition;D+=100.f) Distances.Add(D);
    for(float D=DetailedRadius+Transition+500.f;D<OuterRadius;D+=500.f) Distances.Add(D);
    Distances.Add(OuterRadius);

    TArray<float> Axis;
    Axis.Reserve(Distances.Num()*2-1);
    for(int32 I=Distances.Num()-1;I>0;--I) Axis.Add(Center-Distances[I]);
    for(float D:Distances) Axis.Add(Center+D);
    return Axis;
}


}
float ASiegeGameMode::Edge(float X,int32 Side) {
    return 420+Noise(X/630.f,Side*19.f)*288+Noise(X/157.f,Side*37.f)*46;
}
static float FirstRoadCenter(float X) {
    return FMath::Sin(X*.0017f)*88+FMath::Sin(X*.004f+1)*30;
}

float ASiegeGameMode::RoadCenter(float X,int32 Route) const {
    if(IsRockyDesert())return DesertRoadCenter(X,Route);
    return IsPassMission()?0.f:FirstRoadCenter(X);
}

float ASiegeGameMode::RouteEdge(float X,int32 Side) const {
    return IsPassMission()?SummerAsphaltHalfWidth-26.f:Edge(X,Side)-26.f;
}

float ASiegeGameMode::OriginalSandCoverageAt(float X, float Y, const FLinearColor& Cover) {
    const float EdgeNoise = (Noise(X/55, Y/55) - .5f) * .14f;
    const float Meadow = Smooth(0, .98f, Cover.R + EdgeNoise);
    const float Sand = Smooth(0, .98f, Cover.G + EdgeNoise);
    const float Leafy = Smooth(0, .98f, Cover.B + EdgeNoise);
    const float Original = Sand / FMath::Max(.001f, Meadow + Sand + Leafy);
    const float AcrossRoad = Y - FirstRoadCenter(X);
    const float CliffOffset = FMath::Abs(Y) - Edge(X, Y > 0 ? 1 : -1);
    const float Valley = 1 - Smooth(-20, 120, CliffOffset);

    // The two annotated sand deposits sit on opposite sides of the entry road.
    // Stop the edit at the foot of the cliff so it cannot change the terrace.
    const float ClearNear = Smooth(-540, -330, X) * (1 - Smooth(1500, 1770, X));
    const float ClearFar = Smooth(235, 420, X) * (1 - Smooth(1090, 1310, X));
    const float Marked = FMath::Lerp(ClearFar, ClearNear, Smooth(-65, 65, AcrossRoad));

    // Keep the original deposit as a broad mask. Grass intrudes at several
    // scales along the road and through the sand, within the original footprint.
    const float Shoulder = Valley * (1 - Smooth(365, 575, FMath::Abs(AcrossRoad)));
    const float Broad = Noise(X/275 + 12, AcrossRoad/112 + 39);
    const float Mid = Noise((X + .52f*AcrossRoad)/126 + 43, (AcrossRoad - .21f*X)/73 + 9);
    const float Fine = Noise((X - .39f*AcrossRoad)/44 + 91, (AcrossRoad + .54f*X)/34 + 21);
    const float Intrusion = Smooth(.34f, .78f, .53f*Broad + .31f*Mid + .16f*Fine);
    const float EdgeStrength = FMath::Lerp(.78f, .41f, Original);
    return Original * (1 - Shoulder * Intrusion * EdgeStrength) * (1 - Valley * Marked);
}

float ASiegeGameMode::SandCoverageAt(float X,float Y,const FLinearColor& Cover) {
    return OriginalSandCoverageAt(X,Y,Cover);
}

void ASiegeGameMode::PrepareTerrainControl() {
    PrepareSandBedrock();
    PrepareForestMountains();
    PadReviewFocus=Pads.IsValidIndex(7)?Pads[7].Position:FVector(3600,-1340,Height(3600,-1340));
}

float ASiegeGameMode::Height(float X,float Y) const {
    if(IsRockyDesert())return DesertGroundHeight(X,Y);
    if(IsOutpostMission())return OutpostGroundHeight(X,Y);
    if(IsPassMission()) {
        float Z=SummerGroundHeight(X,Y);
        const float Across=FMath::Abs(Y-RoadCenter(X))-SummerRoadWidening;
        constexpr float InnerPadEdge=600.f;
        if(Across>InnerPadEdge&&Across<1480.f&&X>230.f&&X<6050.f) {
            const float Rim=Smooth(InnerPadEdge,InnerPadEdge+10.f,Across);
            for(const FSiegePad& Pad:Pads) {
                const FVector2f Site(Pad.Position.X,Pad.Position.Y);
                const float DistanceSq=FVector2f::DistSquared(Site,FVector2f(X,Y));
                if(DistanceSq<FMath::Square(158.f)) {
                    const float Flat=1.f-Smooth(108.f,158.f,FMath::Sqrt(DistanceSq));
                    return FMath::Lerp(Z,static_cast<float>(Pad.Position.Z)-14.f,Rim*Flat);
                }
            }
        }
        return Z;
    }
    int32 Side=Y>0?1:-1;float D=FMath::Abs(Y)-Edge(X,Side);
    float Plain=(Noise(X/380.f,Y/380.f)-.5f)*18+(Noise(X/137.f,Y/137.f)-.5f)*4;
    float Width=335+Noise(X/510.f,Side*67.f)*175;
    float Shelf=215+Noise(X/800.f,Side*53.f)*118;
    float T=FMath::Clamp(D/Width,0.f,1.f);
    float Erosion=(Noise(X*.006f+D*.004f,Side*21.f)-.5f)*.19f*FMath::Sin(T*PI);
    float S=FMath::Clamp(T+Erosion,0.f,1.f);
    float Rise=Shelf*Smooth(0,1,S);
    float Highlands=Smooth(790,1650,D)*(120+Grain(X*.61f,Y*.61f)*230);
    float H=Plain+Rise+Highlands;
    float Slope=FMath::Sin(T*PI);
    H+=(Detail(MeadowHeights,X/1250,Y/1250)-.5f)*7;
    H+=(Detail(StoneHeights,X/560,(Y+Rise)/560)-.5f)*29*Slope;
    // The dirt road is cut into the land, including its actual wheel ruts.
    float Center=RoadCenter(X);
    float RoadDist=FMath::Abs(Y-Center),Road=1-Smooth(105,205,RoadDist);
    float Rut=1-Smooth(11,25,FMath::Abs(RoadDist-53));
    H-=Road*(3+Rut*3);H+=(Detail(RoadHeights,X/320,Y/320)-.5f)*2.5f*Road;
    if(D>120&&D<760 && !ScannedHeights.IsEmpty()) {
        int32 Nearest=FMath::Clamp(FMath::RoundToInt((X+520)/510),0,12);float Surface=-10000;
        for(int32 I=FMath::Max(0,Nearest-1);I<=FMath::Min(12,Nearest+1);++I) {
            float PX,PY,Yaw,SX,SZ;CliffPlacement(Side,I,PX,PY,Yaw,SX,SZ);
            float Angle=FMath::DegreesToRadians(Yaw),SN=FMath::Sin(Angle),CS=FMath::Cos(Angle),DX=X-PX,DY=Y-PY;
            float RockZ=ScannedHeight((DX*CS+DY*SN)/SX,(-DX*SN+DY*CS)/.86f);
            if(RockZ>-1000)Surface=FMath::Max(Surface,-18+RockZ*SZ-2);
        }
        if(Surface>-1000)H=FMath::Max(H,Surface);
    }

    // The small shelf under every poured foundation is actually level.
    if(D>400 && D<870) {
        int32 I=FMath::Clamp(FMath::RoundToInt((X-610)/445),0,8);float PX=610+I*445,PY=Side*(Edge(PX,Side)+635);
        float Dist=FVector2f::Distance(FVector2f(X,Y),FVector2f(PX,PY));
        float Flat=215+Noise(PX/800.f,Side*53.f)*118+(Noise(PX/380.f,PY/380.f)-.5f)*18;
        H=FMath::Lerp(H,Flat,1-Smooth(112,158,Dist));
    }
    H+=SandBedrockAt(X,Y).Y+ForestMountainAt(X,Y).Y;
    return H;
}
FVector ASiegeGameMode::WorldAt(float X,float Y,float Offset) const {return FVector(X,Y,Height(X,Y)+Offset);}

bool ASiegeGameMode::Walkable(float X,float Y,float Margin) const {
    if(IsDesertMission()) {
        return X>=MapEntranceX+15.f+Margin&&X<=MissionLength()-20.f-Margin&&
            FMath::Abs(Y-RoadCenter(X,GroundRouteAt(X,Y)))<=DesertRoadHalfWidth-Margin;
    }
    const float Across=IsPassMission()?Y-RoadCenter(X):Y;
    if(X<MapEntranceX+15+Margin||X>MissionLength()-20-Margin||
        FMath::Abs(Across)>RouteEdge(X,Across>0?1:-1)-Margin)return false;
    if(IsPassMission()&&FMath::Abs(Across)>710.f&&FMath::Abs(Across)<1450.f) {
        for(const FSiegePad& Pad:Pads)
            if(FVector2f::DistSquared(FVector2f(X,Y),FVector2f(Pad.Position.X,Pad.Position.Y))<FMath::Square(110.f+Margin))return false;
    }
    return true;
}

UStaticMeshComponent* ASiegeGameMode::Piece(FName Mesh,FVector P,FVector S,UMaterialInstanceDynamic* M,FRotator R) {
    auto* C=NewObject<UStaticMeshComponent>(this);C->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,*(TEXT("/Engine/BasicShapes/")+Mesh.ToString()+TEXT(".")+Mesh.ToString())));
    C->SetCollisionEnabled(ECollisionEnabled::NoCollision);C->SetCastShadow(true);C->SetMaterial(0,M);C->RegisterComponent();
    C->SetWorldLocation(P);C->SetWorldRotation(R);C->SetWorldScale3D(S);return C;
}

void ASiegeGameMode::CreateTerrain() {

    check(FFileHelper::LoadFileToArray(MeadowHeights,*(FPaths::ProjectContentDir()/TEXT("Art/PBR/MeadowHeight.bin"))));
    check(FFileHelper::LoadFileToArray(RoadHeights,*(FPaths::ProjectContentDir()/TEXT("Art/PBR/DirtHeight.bin"))));
    check(FFileHelper::LoadFileToArray(StoneHeights,*(FPaths::ProjectContentDir()/TEXT("Art/PBR/StoneHeight.bin"))));
    if(IsRockyDesert()) {
        for(int32 I=0;I<MissionPadCount;++I) {
            const FVector2f Site=DesertPadSite(I);
            FSiegePad Pad;Pad.Position=WorldAt(Site.X,Site.Y,14.f);Pads.Add(Pad);
        }
    } else if(IsPassMission()) {
        for(int32 I=0;I<MissionPadCount;++I) {
            const FVector2f Site=IsOutpostMission()?OutpostPadSite(I):SummerPadSite(I);
            const float FoundationLift=IsOutpostMission()?2.f:IsSnowMission()?20.f:14.f;
            const float Ground=IsOutpostMission()?OutpostGroundHeight(Site.X,Site.Y):SummerGroundHeight(Site.X,Site.Y);
            FSiegePad Pad;Pad.Position=FVector(Site.X,Site.Y,Ground+FoundationLift);Pads.Add(Pad);
        }
    } else {
        TArray<uint8> Scan;check(FFileHelper::LoadFileToArray(Scan,*(FPaths::ProjectContentDir()/TEXT("Art/PBR/ScannedCliff.height"))));
        check(Scan.Num()==16+512*512*4);float Header[4];FMemory::Memcpy(Header,Scan.GetData(),16);ScanLow=FVector2D(Header[0],Header[1]);ScanSpan=FVector2D(Header[2],Header[3]);
        ScannedHeights.SetNumUninitialized(512*512);FMemory::Memcpy(ScannedHeights.GetData(),Scan.GetData()+16,512*512*4);
        for(int32 Side:{-1,1})for(int32 I=0;I<MissionPadCount/2;++I) {
            const float X=610+I*445,Y=Side*(Edge(X,Side)+635);
            FSiegePad Pad;Pad.Position=WorldAt(X,Y,14);Pads.Add(Pad);
        }
        PrepareGroundCover();
        PrepareTerrainControl();
    }
    const float VertexStep=IsOutpostMission()?25.f:Mission!=1?10.f:TerrainVertexStep;
    // Keep the new shoulders at both ends of the pass on the finer background mesh.
    TerrainColumns=TerrainAxis(MissionLength()*.5f,Mission==1?DetailedHalfWidth:5750.f,TerrainRadius,
        VertexStep,IsPassMission()?3800.f:BackgroundTransition);
    TerrainRows=TerrainAxis(0.f,IsDesertMission()?5150.f*DesertWidthScale+DesertOutsideShift:IsPassMission()?4600.f:DetailedHalfHeight,
        TerrainRadius,VertexStep,IsPassMission()?2800.f:BackgroundTransition);
    if(IsSnowMission()) {
        // Keep the western entrances, paths and road edges readable on the background mesh.
        for(float X=-7860.f;X<-2630.f;X+=40.f)TerrainColumns.Add(X);
        TerrainColumns.Sort();
        TerrainColumns.SetNum(Algo::Unique(TerrainColumns));
    }
    const auto& Columns=TerrainColumns;
    const auto& Rows=TerrainRows;
    const int32 ColumnCount=Columns.Num();
    TArray<FVector> Surface,SurfaceNormals;
    Surface.SetNumUninitialized(ColumnCount*Rows.Num());SurfaceNormals.SetNumZeroed(Surface.Num());
    ParallelFor(Rows.Num(), [&](int32 Row) {
        const float Y=Rows[Row];
        for(int32 Column=0;Column<ColumnCount;++Column) {
            const float X=Columns[Column];
            Surface[Row*ColumnCount+Column]=FVector(X,Y,Height(X,Y));
        }
    });
    // Area-weighted normals come from the actual shared mesh faces. Computing
    // them once globally prevents tile boundaries or sampling scale changes
    // from creating a visible lighting seam on a continuous slope.
    for(int32 Y=0;Y<Rows.Num()-1;++Y) for(int32 X=0;X<ColumnCount-1;++X) {
        const int32 A=Y*ColumnCount+X,B=A+1,C=A+ColumnCount,D=C+1;
        const FVector N0=FVector::CrossProduct(Surface[B]-Surface[A],Surface[C]-Surface[A]);
        const FVector N1=FVector::CrossProduct(Surface[D]-Surface[B],Surface[C]-Surface[B]);
        SurfaceNormals[A]+=N0;SurfaceNormals[B]+=N0+N1;SurfaceNormals[C]+=N0+N1;SurfaceNormals[D]+=N1;
    }
    for(FVector& Normal:SurfaceNormals)Normal.Normalize();
    TArray<FVector> Vertices,Normals;TArray<FVector2D> UV;TArray<int32> Indices;TArray<FLinearColor> Colors;TArray<FProcMeshTangent> Tangents;
    // Parts share identical boundary positions and normals. Separate bounds let
    // the renderer cull terrain outside the camera and shadow cascades.
    for(int32 Y0=0;Y0<Rows.Num()-1;Y0+=TerrainTileQuads) for(int32 X0=0;X0<Columns.Num()-1;X0+=TerrainTileQuads) {
        const int32 W=FMath::Min(TerrainTileQuads+1,Columns.Num()-X0);
        const int32 H=FMath::Min(TerrainTileQuads+1,Rows.Num()-Y0);
        Vertices.Reset(W*H);Normals.Reset(W*H);UV.Reset(W*H);Colors.Reset(W*H);
        Indices.Reset((W-1)*(H-1)*6);
        for(int32 Y=0;Y<H;++Y) for(int32 X=0;X<W;++X) {
            const float WX=Columns[X0+X],WY=Rows[Y0+Y];
            const int32 Global=(Y0+Y)*ColumnCount+X0+X;
            Vertices.Add(Surface[Global]);
            Normals.Add(SurfaceNormals[Global]);
            UV.Add(FVector2D(WX/180,WY/180));
            if(IsRockyDesert()) {
                const float Offset=FMath::Abs(WY-DesertRoadCenter(WX,GroundRouteAt(WX,WY)));
                const float InRoad=FMath::Min(Offset,DesertRoadHalfWidth);
                const float Across=(InRoad/DesertRoadWidening+Offset-InRoad)/DesertWidthScale;
                const float LooseSand=Noise(WX/148.f+13.f,WY/115.f+2.f);
                const float Edge=Across+(LooseSand-.5f)*110.f;
                const float Road=1.f-Smooth(150.f,514.f,Edge);
                Colors.Emplace(Road,LooseSand,0.f,1.f);
                continue;
            }
            if(IsSnowMission()) {
                // Red carries the village surface, green the lateral coordinate of the
                // northern road, and blue the fade where it meets the main asphalt.
                const float Branch=SnowVillage::BranchSpan(WY);
                const float Across=FMath::Clamp((WX-SnowVillage::BranchCenter(WY))/2048.f+.5f,0.f,1.f);
                Colors.Emplace(SnowVillage::Paint(WX,WY),Across,Branch,1);
                continue;
            }
            if(IsSummerPass()||IsOutpostMission()) {
                const float Across=WY-RoadCenter(WX);
                const float Corridor=Smooth(-45.f,230.f,RouteEdge(WX,Across>0.f?1:-1)-FMath::Abs(Across));
                const float Apron=IsOutpostMission()?SiegeOutpost::CourtyardPaving(WX,WY):0.f;
                Colors.Emplace(Corridor,Apron,0,1);
                continue;
            }
            FLinearColor Cover = GroundCoverAt(WX,WY);
            const float EdgeOffset = FarTerraceSandEdgeOffset(WX,WY);
            if (EdgeOffset > 0.f && Cover.A > .01f && Cover.A < .99f) {
                // Grass fingers enter the sand fringe. The original sand mask
                // still governs relief, pebble placement and plant clearance.
                const float ShiftedSand = GroundCoverAt(WX+EdgeOffset,WY).A;
                const float Rock = SandBedrockAt(WX,WY).X;
                const float Fringe = (1.f-Smooth(.83f,.99f,Cover.A)) * (1.f-Smooth(.02f,.16f,Rock));
                Cover.A = FMath::Lerp(Cover.A, FMath::Min(Cover.A, ShiftedSand), Fringe);
            }
            Colors.Add(Cover);
        }
        for(int32 Y=0;Y<H-1;++Y) for(int32 X=0;X<W-1;++X) {
            const int32 A=Y*W+X,B=A+1,C=A+W,D=C+1;
            Indices.Append({A,C,B,B,C,D});
        }
        auto* Mesh=NewObject<UProceduralMeshComponent>(this);
        Mesh->ComponentTags.Add(TEXT("TerrainSurface"));
        Mesh->SetMobility(EComponentMobility::Static);
        Mesh->SetCanEverAffectNavigation(false);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetCastShadow(true);
        Mesh->CreateMeshSection_LinearColor(0,Vertices,Indices,Normals,UV,Colors,Tangents,false);
        Mesh->SetMaterial(0,GroundMaterial);
        Mesh->RegisterComponent();
        TerrainTiles.Add(Mesh);
    }
    // M5 gets a shared concrete service deck under each tower cluster; the
    // approved individual concrete pads sit on top of those decks.
    if(IsSnowMission())CreateSnowTowerTerraces();
    // Approved design: concrete slabs without bolts. Rock props must never
    // replace the build pads (Design/ConcretePlatform-Proposal/Approved.txt).
    for(const FSiegePad& Pad:Pads) CreateFoundation(Pad.Position);
    CreatePuddles(Columns,Rows,Surface);
    // Road and shoulders are part of this same continuous surface. There is
    // no overlapping ribbon to introduce a raised edge or z-fighting.
}

void ASiegeGameMode::CreateScenery() {
    if(IsOutpostMission()) {
        CreateOutpostScenery();
        return;
    }
    if(IsRockyDesert()) {
        CreateDesertScenery();
        return;
    }
    if(IsPassMission()) {
        CreateSummerScenery();
        return;
    }
    // Entry cairns frame the direction of the horde.
    for(int32 Side:{-1,1})for(int32 I=0;I<3;++I)Piece(TEXT("Cube"),WorldAt(MapEntranceX+95,Side*370,38+I*25),FVector(.65f-I*.1f,.55f-I*.08f,.23f),StoneMaterial,FRotator(0,I*13,0));
}
