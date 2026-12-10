#include "SiegeWorld.h"
#include "Algo/BinarySearch.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

namespace {
constexpr float CraterLifetime=2.f;
constexpr float CraterFadeSeconds=.5f;
constexpr int32 MaxGroundCraters=96;
}

void ASiegeGameMode::SpawnGroundCrater(FVector Position,float Radius) {
    if(!GroundCraterMaterial||TerrainTiles.IsEmpty())return;

    const double Extent=Radius*1.08;
    const int32 MinX=FMath::Max(0,Algo::UpperBound(TerrainColumns,Position.X-Extent)-1);
    const int32 MinY=FMath::Max(0,Algo::UpperBound(TerrainRows,Position.Y-Extent)-1);
    const int32 MaxX=FMath::Min(TerrainColumns.Num()-1,Algo::LowerBound(TerrainColumns,Position.X+Extent));
    const int32 MaxY=FMath::Min(TerrainRows.Num()-1,Algo::LowerBound(TerrainRows,Position.Y+Extent));
    if(MinX>=MaxX||MinY>=MaxY)return;

    const int32 TilesAcross=FMath::DivideAndRoundUp(TerrainColumns.Num()-1,TerrainTileQuads);
    const double Angle=FMath::Sin(Position.X*.047+Position.Y*.031)*UE_PI;
    const FVector Axis(FMath::Cos(Angle),FMath::Sin(Angle),0);
    const FVector Side(-Axis.Y,Axis.X,0);
    TArray<FVector> Vertices,Normals;
    TArray<FVector2D> UV;
    TArray<FProcMeshTangent> Tangents;
    TArray<int32> Indices;

    // Reuse the terrain's triangle heights and splits so the mesh decal sits flush on slopes.
    for(int32 TileY=MinY/TerrainTileQuads;TileY<=(MaxY-1)/TerrainTileQuads;++TileY) {
        for(int32 TileX=MinX/TerrainTileQuads;TileX<=(MaxX-1)/TerrainTileQuads;++TileX) {
            const int32 X0=TileX*TerrainTileQuads,Y0=TileY*TerrainTileQuads;
            const int32 Stride=FMath::Min(TerrainTileQuads+1,TerrainColumns.Num()-X0);
            const auto& Source=TerrainTiles[TileY*TilesAcross+TileX]->GetProcMeshSection(0)->ProcVertexBuffer;
            const int32 Left=FMath::Max(MinX,X0),Right=FMath::Min(MaxX,X0+TerrainTileQuads);
            const int32 Top=FMath::Max(MinY,Y0),Bottom=FMath::Min(MaxY,Y0+TerrainTileQuads);
            const int32 Base=Vertices.Num(),Width=Right-Left+1;
            for(int32 Y=Top;Y<=Bottom;++Y) for(int32 X=Left;X<=Right;++X) {
                const auto& Vertex=Source[(Y-Y0)*Stride+X-X0];
                const FVector Offset=Vertex.Position-Position;
                Vertices.Add(Vertex.Position);
                Normals.Add(Vertex.Normal);
                UV.Emplace((Offset|Axis)/Radius,(Offset|Side)/Radius);
                Tangents.Emplace(FVector::VectorPlaneProject(Axis,Vertex.Normal).GetSafeNormal(),false);
            }
            for(int32 Y=0;Y<Bottom-Top;++Y) for(int32 X=0;X<Width-1;++X) {
                const int32 A=Base+Y*Width+X,B=A+1,C=A+Width,D=C+1;
                Indices.Append({A,C,B,B,C,D});
            }
        }
    }

    if(GroundCraters.Num()>=MaxGroundCraters) {
        if(auto* Oldest=GroundCraters[0].Mesh.Get())Oldest->DestroyComponent();
        GroundCraters.RemoveAt(0);
    }
    auto* Crater=NewObject<UProceduralMeshComponent>(this);
    Crater->SetCanEverAffectNavigation(false);
    Crater->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Crater->SetCastShadow(false);
    Crater->SetReceivesDecals(false);
    auto* Material=UMaterialInstanceDynamic::Create(GroundCraterMaterial,Crater);
    const float Sand=IsDesertMission()?1.f:IsPassMission()?0.f:SandCoverageAt(Position.X,Position.Y,GroundCoverAt(Position.X,Position.Y));
    Material->SetVectorParameterValue(TEXT("Soil"),FMath::Lerp(
        FLinearColor(.127f,.079f,.046f),FLinearColor(.32f,.22f,.13f),Sand));
    Crater->SetMaterial(0,Material);
    Crater->CreateMeshSection_LinearColor(0,Vertices,Indices,Normals,UV,{},Tangents,false);
    Crater->RegisterComponent();
    GroundCraters.Add({Crater,GameTime});
}

void ASiegeGameMode::UpdateGroundCraters() {
    GroundCraters.RemoveAll([this](const FGroundCrater& Crater) {
        auto* Mesh=Crater.Mesh.Get();
        if(!Mesh)return true;
        const float Age=GameTime-Crater.CreatedAt;
        if(Age>=CraterLifetime) {
            Mesh->DestroyComponent();
            return true;
        }
        constexpr float FadeStart=CraterLifetime-CraterFadeSeconds;
        if(Age>FadeStart) {
            auto* Material=CastChecked<UMaterialInstanceDynamic>(Mesh->GetMaterial(0));
            Material->SetScalarParameterValue(TEXT("Fade"),1.f-FMath::SmoothStep(FadeStart,CraterLifetime,Age));
        }
        return false;
    });
}

void ASiegeGameMode::ClearGroundCraters() {
    for(const auto& Crater:GroundCraters) {
        if(auto* Mesh=Crater.Mesh.Get())Mesh->DestroyComponent();
    }
    GroundCraters.Reset();
}
