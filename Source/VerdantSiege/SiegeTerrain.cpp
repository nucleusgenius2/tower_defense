#include "SiegeWorld.h"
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

constexpr float DetailedHalfWidth=4800.f;
constexpr float DetailedHalfHeight=4000.f;
constexpr float BackgroundTransition=1000.f;

TArray<float> TerrainAxis(float Center,float DetailedRadius,float OuterRadius) {
    TArray<float> Distances{0.f};
    // Narrow eroded joints need several vertices across their width. All
    // neighboring tiles share this axis, including the same boundary normals.
    for(float D=ASiegeGameMode::TerrainVertexStep;D<=DetailedRadius;D+=ASiegeGameMode::TerrainVertexStep) Distances.Add(D);
    for(float D=DetailedRadius+100.f;D<=DetailedRadius+BackgroundTransition;D+=100.f) Distances.Add(D);
    for(float D=DetailedRadius+BackgroundTransition+500.f;D<OuterRadius;D+=500.f) Distances.Add(D);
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
float ASiegeGameMode::RoadCenter(float X) {
    return FMath::Sin(X*.0017f)*88+FMath::Sin(X*.004f+1)*30;
}

float ASiegeGameMode::OriginalSandCoverageAt(float X, float Y, const FLinearColor& Cover) {
    const float EdgeNoise = (Noise(X/55, Y/55) - .5f) * .14f;
    const float Meadow = Smooth(0, .98f, Cover.R + EdgeNoise);
    const float Sand = Smooth(0, .98f, Cover.G + EdgeNoise);
    const float Leafy = Smooth(0, .98f, Cover.B + EdgeNoise);
    const float Original = Sand / FMath::Max(.001f, Meadow + Sand + Leafy);
    const float AcrossRoad = Y - RoadCenter(X);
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

float ASiegeGameMode::Height(float X,float Y) {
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

bool ASiegeGameMode::Walkable(float X,float Y,float Margin) {
    return X>=15+Margin && X<=4780-Margin && FMath::Abs(Y)<=Edge(X,Y>0?1:-1)-26-Margin;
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
    TArray<uint8> Scan;check(FFileHelper::LoadFileToArray(Scan,*(FPaths::ProjectContentDir()/TEXT("Art/PBR/ScannedCliff.height"))));
    check(Scan.Num()==16+512*512*4);float Header[4];FMemory::Memcpy(Header,Scan.GetData(),16);ScanLow=FVector2D(Header[0],Header[1]);ScanSpan=FVector2D(Header[2],Header[3]);
    ScannedHeights.SetNumUninitialized(512*512);FMemory::Memcpy(ScannedHeights.GetData(),Scan.GetData()+16,512*512*4);
    for(int32 Side:{-1,1})for(int32 I=0;I<9;++I) {
        const float X=610+I*445,Y=Side*(Edge(X,Side)+635);
        FSiegePad Pad;Pad.Position=WorldAt(X,Y,14);Pads.Add(Pad);
    }
    PrepareGroundCover();
    PrepareTerrainControl();
    const TArray<float> Columns=TerrainAxis(TerrainCenterX,DetailedHalfWidth,TerrainRadius);
    const TArray<float> Rows=TerrainAxis(0.f,DetailedHalfHeight,TerrainRadius);
    const int32 ColumnCount=Columns.Num();
    TArray<FVector> Surface,SurfaceNormals;
    Surface.SetNumUninitialized(ColumnCount*Rows.Num());SurfaceNormals.SetNumZeroed(Surface.Num());
    for(int32 Y=0;Y<Rows.Num();++Y) for(int32 X=0;X<ColumnCount;++X)
        Surface[Y*ColumnCount+X]=FVector(Columns[X],Rows[Y],Height(Columns[X],Rows[Y]));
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
    constexpr int32 TileQuads=128;
    TArray<FVector> Vertices,Normals;TArray<FVector2D> UV;TArray<int32> Indices;TArray<FLinearColor> Colors;TArray<FProcMeshTangent> Tangents;
    // Parts share identical boundary positions and normals. Separate bounds let
    // the renderer cull terrain outside the camera and shadow cascades.
    for(int32 Y0=0;Y0<Rows.Num()-1;Y0+=TileQuads) for(int32 X0=0;X0<Columns.Num()-1;X0+=TileQuads) {
        const int32 W=FMath::Min(TileQuads+1,Columns.Num()-X0);
        const int32 H=FMath::Min(TileQuads+1,Rows.Num()-Y0);
        Vertices.Reset(W*H);Normals.Reset(W*H);UV.Reset(W*H);Colors.Reset(W*H);
        Indices.Reset((W-1)*(H-1)*6);
        for(int32 Y=0;Y<H;++Y) for(int32 X=0;X<W;++X) {
            const float WX=Columns[X0+X],WY=Rows[Y0+Y];
            const int32 Global=(Y0+Y)*ColumnCount+X0+X;
            Vertices.Add(Surface[Global]);
            Normals.Add(SurfaceNormals[Global]);
            UV.Add(FVector2D(WX/180,WY/180));
            Colors.Add(GroundCoverAt(WX,WY));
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
    }
    // Approved design: concrete slabs without bolts. Rock props must never
    // replace the build pads (Design/ConcretePlatform-Proposal/Approved.txt).
    for(const FSiegePad& Pad:Pads) CreateFoundation(Pad.Position);
    CreatePuddles(Columns,Rows,Surface);
    // Road and shoulders are part of this same continuous surface. There is
    // no overlapping ribbon to introduce a raised edge or z-fighting.
}

void ASiegeGameMode::CreateScenery() {
    // Destination: a compact keep embedded in the exit, clearly readable in 2D.
    FVector Base=WorldAt(4690,0);
    Piece(TEXT("Cube"),Base+FVector(0,0,25),FVector(2.5f,4.6f,.5f),StoneMaterial);
    for(int32 Side:{-1,1}) {
        FVector P=Base+FVector(0,Side*190,90);
        Piece(TEXT("Cube"),P,FVector(1.5f,1.25f,1.8f),RockMaterial);
        Piece(TEXT("Cube"),P+FVector(0,0,90),FVector(1.66f,1.4f,.18f),StoneMaterial);
        for(int32 J=0;J<3;++J)Piece(TEXT("Cube"),P+FVector(-55+J*55,-45,112),FVector(.25f,.3f,.4f),StoneMaterial);
        Piece(TEXT("Cube"),P+FVector(-79,0,4),FVector(.04f,.50f,.75f),BlueMaterial);
    }
    Piece(TEXT("Cube"),Base+FVector(70,0,38),FVector(.35f,2.7f,.8f),MetalMaterial);
    for(int32 I=-3;I<=3;++I)Piece(TEXT("Cube"),Base+FVector(70,I*33,80),FVector(.4f,.07f,1.3f),BrassMaterial);
    // Entry cairns frame the direction of the horde.
    for(int32 Side:{-1,1})for(int32 I=0;I<3;++I)Piece(TEXT("Cube"),WorldAt(95,Side*370,38+I*25),FVector(.65f-I*.1f,.55f-I*.08f,.23f),StoneMaterial,FRotator(0,I*13,0));
}

void ASiegeGameMode::CreateTower(int32 Index) {
    CreateTower(Pads[Index]);
}

void ASiegeGameMode::CreateTower(FSiegePad& Pad) {
    for(auto* P:Pad.Parts)if(P)P->DestroyComponent();Pad.Parts.Reset();Pad.Head=nullptr;
    if(Pad.Kind<0) {
        Pad.RankAnimationStart=-1.0;
        return;
    }
    const FVector P=Pad.Position;
    auto Add=[&](FName Mesh,FVector Offset,FVector S,UMaterialInstanceDynamic* M,FRotator R=FRotator::ZeroRotator){auto* C=Piece(Mesh,P+Offset,S,M,R);Pad.Parts.Add(C);return C;};
    Add(TEXT("Cylinder"),FVector(0,0,37),FVector(1.02f,1.02f,.45f),StoneMaterial);
    Add(TEXT("Cylinder"),FVector(0,0,63),FVector(1.12f,1.12f,.12f),BrassMaterial);
    Add(TEXT("Cylinder"),FVector(0,0,82),FVector(.88f,.88f,.28f),MetalMaterial);
    // Invisible unit-scale pivot keeps barrel transforms and muzzle coordinates
    // independent of the visible shell's nonuniform scale.
    Pad.Head=Add(TEXT("Cube"),FVector(0,0,120),FVector(1),MetalMaterial);Pad.Head->SetVisibility(false);
    auto Head=[&](FName Mesh,FVector Offset,FVector S,UMaterialInstanceDynamic* M,FRotator R=FRotator::ZeroRotator){
        auto* C=Add(Mesh,Offset,S,M,R);C->AttachToComponent(Pad.Head,FAttachmentTransformRules::KeepWorldTransform);return C;
    };
    UMaterialInstanceDynamic* Glow=Pad.Kind==6&&IsVeteran(Pad)?VeteranElectricTint.Get():WeaponTints[Pad.Kind].Get();
    const float Armor=1+(Pad.Level-1)*.08f;
    if(Pad.Kind==0) {
        Head(TEXT("Cube"),FVector(0,0,118),FVector(.80f*Armor,.65f*Armor,.40f),BlueMaterial);
        for(int32 Side:{-1,1}) {
            Head(TEXT("Cylinder"),FVector(95,Side*22,133),FVector(.10f,.10f,1.10f),MetalMaterial,FRotator(90,0,0));
            Head(TEXT("Cylinder"),FVector(146,Side*22,133),FVector(.15f,.15f,.12f),BrassMaterial,FRotator(90,0,0));
        }
        Head(TEXT("Cube"),FVector(-35,0,145),FVector(.22f,.33f,.08f),Glow);
    } else if(Pad.Kind==1) {
        Head(TEXT("Cube"),FVector(0,0,111),FVector(.90f*Armor,.80f,.36f),BrassMaterial);
        Head(TEXT("Cylinder"),FVector(55,0,151),FVector(.28f,.28f,1.15f),MetalMaterial,FRotator(55,0,0));
        Head(TEXT("Cylinder"),FVector(104,0,185),FVector(.36f,.36f,.14f),BrassMaterial,FRotator(55,0,0));
        for(int32 Side:{-1,1})Head(TEXT("Cube"),FVector(-20,Side*39,119),FVector(.7f,.12f,.26f),MetalMaterial);
    } else if(Pad.Kind==3) {
        Head(TEXT("Cube"),FVector(0,0,120),FVector(.68f,.65f,.35f),MetalMaterial);
        for(int32 Side:{-1,1}) {
            Head(TEXT("Cube"),FVector(10,Side*39,150),FVector(1.05f,.38f,.46f),BlueMaterial,FRotator(-15,0,0));
            for(int32 Tube=0;Tube<2;++Tube)Head(TEXT("Cylinder"),FVector(65,Side*39,140+Tube*19),FVector(.14f,.14f,.06f),MetalMaterial,FRotator(90,0,0));
        }
        Head(TEXT("Sphere"),FVector(-18,0,180),FVector(.25f,.25f,.22f),Glow);
    } else if(Pad.Kind==6) {
        Head(TEXT("Cube"),FVector(0,0,123),FVector(.78f*Armor,.74f*Armor,.36f),MetalMaterial);
        for(int32 Side:{-1,1}) {
            Head(TEXT("Cylinder"),FVector(20,Side*30,151),FVector(.17f,.17f,.68f),BrassMaterial);
            for(int32 Ring=0;Ring<4;++Ring)Head(TEXT("Cylinder"),FVector(20,Side*30,130+Ring*14),FVector(.30f,.30f,.045f),BlueMaterial);
            Head(TEXT("Sphere"),FVector(32,Side*30,191),FVector(.28f,.28f,.28f),Glow);
        }
        Head(TEXT("Cylinder"),FVector(71,0,165),FVector(.15f,.15f,.8f),MetalMaterial,FRotator(90,0,0));
        Head(TEXT("Sphere"),FVector(112,0,165),FVector(.20f,.20f,.20f),Glow);
    } else if(Pad.Kind==7) {
        Head(TEXT("Cube"),FVector(0,0,122),FVector(.78f*Armor,.68f,.36f),MetalMaterial);
        for(int32 Barrel=0;Barrel<4;++Barrel){float A=Barrel*PI*.5f;Head(TEXT("Cylinder"),FVector(93,FMath::Sin(A)*17,143+FMath::Cos(A)*17),FVector(.075f,.075f,1.05f),MetalMaterial,FRotator(90,0,0));}
        Head(TEXT("Cylinder"),FVector(140,0,143),FVector(.34f,.34f,.08f),BrassMaterial,FRotator(90,0,0));
        Head(TEXT("Cube"),FVector(-25,40,130),FVector(.6f,.2f,.30f),BrassMaterial);
        Head(TEXT("Cube"),FVector(-30,0,149),FVector(.2f,.25f,.10f),Glow);
    } else {
        const bool Siege=Pad.Kind==5;
        Head(TEXT("Cube"),FVector(0,0,123),FVector(.86f*Armor,.72f*Armor,.42f),MetalMaterial);
        Head(TEXT("Cylinder"),FVector(45,0,150),FVector(Siege?.43f:.31f,Siege?.43f:.31f,1.15f),BlueMaterial,FRotator(90,0,0));
        Head(TEXT("Cylinder"),FVector(102,0,150),FVector(Siege?.36f:.25f,Siege?.36f:.25f,.04f),Glow,FRotator(90,0,0));
        Head(TEXT("Cylinder"),FVector(94,0,150),FVector(.47f,.47f,.10f),BrassMaterial,FRotator(90,0,0));
        for(int32 Side:{-1,1})for(int32 I=0;I<3;++I)
            Head(TEXT("Cube"),FVector(-38+I*18,Side*42,139),FVector(.10f,.10f,.44f),I%2?Glow:BrassMaterial.Get());
    }
    // Each of the three upgrades adds armour and an illuminated power module.
    for(int32 I=1;I<Pad.Level;++I) {
        for(int32 Side:{-1,1}) {
            Head(TEXT("Cube"),FVector(-42+I*20,Side*(43+I*2),117),FVector(.15f,.12f,.44f+I*.04f),MetalMaterial);
            Head(TEXT("Cube"),FVector(-42+I*20,Side*(50+I*2),132),FVector(.10f,.025f,.15f),Glow);
        }
        Add(TEXT("Cube"),FVector(-38+I*20,-52,65),FVector(.12f,.06f,.10f),Glow);
    }
}
