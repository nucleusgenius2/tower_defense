#include "SiegeWorld.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace {
struct FScanVertex { FVector3f Position,Normal; FVector2f UV; };
static_assert(sizeof(FScanVertex)==32);
UStaticMesh* PebbleScan(AActor* Owner,int32 Variant,UMaterialInterface* Material) {
    TArray<uint8> Bytes;
    if(!FFileHelper::LoadFileToArray(Bytes,*(FPaths::ProjectContentDir()/FString::Printf(TEXT("Art/SandPebbles/Rock%d.mesh"),Variant)))||Bytes.Num()<12)return nullptr;
    uint32 Counts[2];FMemory::Memcpy(Counts,Bytes.GetData(),8);
    if(!Counts[0]||!Counts[1]||Counts[1]%3||uint64(Bytes.Num())!=12+uint64(Counts[0])*32+uint64(Counts[1])*4)return nullptr;
    TArray<FScanVertex> Source;Source.SetNumUninitialized(Counts[0]);
    TArray<uint32> Indices;Indices.SetNumUninitialized(Counts[1]);
    FMemory::Memcpy(Source.GetData(),Bytes.GetData()+12,Source.Num()*32);
    FMemory::Memcpy(Indices.GetData(),Bytes.GetData()+12+Source.Num()*32,Indices.Num()*4);
    FMeshDescription Description;FStaticMeshAttributes Attributes(Description);Attributes.Register();
    Attributes.GetVertexInstanceUVs().SetNumChannels(2);
    const FPolygonGroupID Group=Description.CreatePolygonGroup();
    TArray<FVertexID> Vertices;float MinZ=MAX_flt,MaxZ=-MAX_flt;
    for(const auto& Vertex:Source) {
        const auto ID=Description.CreateVertex();Vertices.Add(ID);Attributes.GetVertexPositions()[ID]=Vertex.Position;
        MinZ=FMath::Min(MinZ,Vertex.Position.Z);MaxZ=FMath::Max(MaxZ,Vertex.Position.Z);
    }
    if(MaxZ<=MinZ)return nullptr;
    for(int32 I=0;I<Indices.Num();I+=3) {
        FVertexInstanceID Corners[3];
        for(int32 J=0;J<3;++J) {
            const uint32 Index=Indices[I+J];if(Index>=Counts[0])return nullptr;
            Corners[J]=Description.CreateVertexInstance(Vertices[Index]);
            Attributes.GetVertexInstanceNormals()[Corners[J]]=Source[Index].Normal;
            Attributes.GetVertexInstanceUVs().Set(Corners[J],0,Source[Index].UV);
            Attributes.GetVertexInstanceUVs().Set(Corners[J],1,FVector2f((Source[Index].Position.Z-MinZ)/(MaxZ-MinZ),0));
        }
        Description.CreatePolygon(Group,Corners);
    }
    FStaticMeshOperations::ComputeTriangleTangentsAndNormals(Description);
    FStaticMeshOperations::ComputeTangentsAndNormals(Description,EComputeNTBsFlags::Tangents|EComputeNTBsFlags::UseMikkTSpace|EComputeNTBsFlags::IgnoreDegenerateTriangles);
    auto* Mesh=NewObject<UStaticMesh>(Owner);Mesh->GetStaticMaterials().Add(FStaticMaterial(Material));
    UStaticMesh::FBuildMeshDescriptionsParams Params;Params.bFastBuild=true;Params.bBuildSimpleCollision=false;Params.bCommitMeshDescription=false;
    return Mesh->BuildFromMeshDescriptions({&Description},Params)?Mesh:nullptr;
}
}

void ASiegeGameMode::CreateSandPebbles() {
    UStaticMesh* Meshes[4]={};TArray<FTransform> Instances[4];
    for(int32 Variant=0;Variant<4;++Variant){Meshes[Variant]=PebbleScan(this,Variant,SandPebbleMaterials[Variant]);check(Meshes[Variant]);Resources.Add(Meshes[Variant]);}
    FRandomStream Random(671329);int32 Placed=0;float BestFocus=MAX_flt;
    for(int32 Side:{-1,1})for(float X=-260;X<5520;X+=180)for(float D=680;D<2700;D+=185) {
        if(Random.FRand()>.52f)continue;
        const FVector2f At(X+Random.FRandRange(-60,60),Side*(Edge(X,Side)+D+Random.FRandRange(-65,65)));
        if(GroundCoverAt(At.X,At.Y).A<.86f)continue;
        const int32 Variant=Placed%4;const FBox Box=Meshes[Variant]->GetBoundingBox();
        const double Width=Random.FRandRange(18,78),Scale=Width/FMath::Max(Box.GetSize().X,Box.GetSize().Y);
        const double Radius=FVector2D(Box.GetExtent()).Size()*Scale;
        bool Clear=true;
        for(const FSiegePad& Pad:Pads)Clear&=FVector::DistSquaredXY(Pad.Position,FVector(At.X,At.Y,0))>FMath::Square(Radius+155);
        for(int32 I=0;I<8;++I){const float A=I*PI/4;Clear&=GroundCoverAt(At.X+FMath::Cos(A)*Radius,At.Y+FMath::Sin(A)*Radius).A>.70f;}
        const FVector Up=FVector(Height(At.X-25,At.Y)-Height(At.X+25,At.Y),Height(At.X,At.Y-25)-Height(At.X,At.Y+25),50).GetSafeNormal();
        if(!Clear||Up.Z<.94)continue;
        const float Heading=Random.FRandRange(0,2*PI);
        const FQuat Rotation=FRotationMatrix::MakeFromZX(Up,FVector(FMath::Cos(Heading),FMath::Sin(Heading),0)).ToQuat();
        const FVector Root=WorldAt(At.X,At.Y)-Rotation.RotateVector(Box.GetCenter()*Scale);
        Instances[Variant].Emplace(Rotation,Root,FVector(Scale));++Placed;
        const float Score=FVector2f::DistSquared(At,FVector2f(1500,1650));
        if(Score<BestFocus){BestFocus=Score;SandPebbleReviewFocus=WorldAt(At.X,At.Y);}
    }
    for(int32 Variant=0;Variant<4;++Variant) {
        auto* Batch=NewObject<UHierarchicalInstancedStaticMeshComponent>(this);Batch->ComponentTags.Add(TEXT("SandPebble"));
        Batch->SetStaticMesh(Meshes[Variant]);Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);Batch->SetCanEverAffectNavigation(false);
        Batch->SetCastShadow(true);Batch->SetCullDistances(11000,14000);Batch->bAutoRebuildTreeOnInstanceChanges=false;
        Batch->RegisterComponent();Batch->AddInstances(Instances[Variant],false,true,false);Batch->BuildTreeIfOutdated(false,true);
    }
    UE_LOG(LogTemp,Display,TEXT("Sand pebbles restored: %d half-buried scan instances, four original shapes, 18-78cm wide; no large boulders."),Placed);
}
