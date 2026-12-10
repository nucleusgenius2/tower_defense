#include "SiegeWorld.h"
#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"

// Approved concrete platform design, with the requested bolts and pockets omitted.
void ASiegeGameMode::CreateFoundation(FVector Position) {
    TArray<FVector> Vertices,Normals;
    TArray<int32> Indices;
    TArray<FVector2D> UV;
    TArray<FLinearColor> Surfaces;
    TArray<FProcMeshTangent> Tangents;
    auto Face=[&](FVector A,FVector B,FVector C,float Surface) {
        const FVector Normal=FVector::CrossProduct(B-A,C-A).GetSafeNormal();
        const FProcMeshTangent Tangent((B-A).GetSafeNormal(),false);
        const int32 Base=Vertices.Num();
        for(const FVector P:{A,B,C}) {
            Vertices.Add(P);Normals.Add(Normal);UV.Add(FVector2D(P.X,P.Y));
            Surfaces.Add(FLinearColor(Surface,0,0,1));Tangents.Add(Tangent);
        }
        Indices.Append({Base,Base+2,Base+1});
    };
    auto Quad=[&](FVector A,FVector B,FVector C,FVector D,float Surface) {
        Face(A,B,C,Surface);Face(A,C,D,Surface);
    };
    auto Ring=[](float S,float Cut,float Z) {
        return TArray<FVector>{{-S+Cut,-S,Z},{S-Cut,-S,Z},{S,-S+Cut,Z},{S,S-Cut,Z},
            {S-Cut,S,Z},{-S+Cut,S,Z},{-S,S-Cut,Z},{-S,-S+Cut,Z}};
    };
    auto Join=[&](const TArray<FVector>& A,const TArray<FVector>& B,float Surface) {
        for(int32 I=0;I<8;++I) {
            const int32 J=(I+1)%8;Quad(A[I],A[J],B[J],B[I],Surface);
        }
    };
    // Stepped dark footing, a shadow reveal and the solid beveled upper slab.
    Join(Ring(101,16,-18),Ring(101,16,-9),.2f);
    Join(Ring(101,16,-9),Ring(98,15,-5),.2f);
    Join(Ring(98,15,-5),Ring(98,15,-3),.42f);
    Join(Ring(98,15,-3),Ring(101,16,0),0);
    Join(Ring(101,16,0),Ring(101,16,11),0);
    Join(Ring(101,16,11),Ring(97,15,16),0);
    // Put the recessed seam inside the painted corners, leaving a strip of
    // exposed concrete between the two details.
    constexpr float Seam = 72.f;
    constexpr float SeamCorner = 8.f;
    Join(Ring(97,15,16),Ring(Seam,SeamCorner,16),0);
    Join(Ring(Seam,SeamCorner,16),Ring(Seam-.7f,SeamCorner,15.3f),.42f);
    Join(Ring(Seam-.7f,SeamCorner,15.3f),Ring(Seam-1.4f,SeamCorner,15.3f),.42f);
    Join(Ring(Seam-1.4f,SeamCorner,15.3f),Ring(Seam-2.f,SeamCorner,15.8f),0);
    const auto Top=Ring(Seam-2.f,SeamCorner,15.8f),Bottom=Ring(101,16,-18);
    for(int32 I=0;I<8;++I) {
        Face(FVector(0,0,15.8f),Top[I],Top[(I+1)%8],0);
        Face(FVector(0,0,-18),Bottom[(I+1)%8],Bottom[I],.2f);
    }
    // The short 18 cm corner guides can be drawn continuously on the flat rim.
    for(int32 SX:{-1,1})for(int32 SY:{-1,1}) {
        const FVector2D Outer[]={{50,94},{80,94},{94,80},{94,50}};
        const float InnerCorner=98.f-18.f*FMath::Sqrt(2.f);
        const FVector2D Inner[]={{50,76},{InnerCorner,76},{76,InnerCorner},{76,50}};
        for(int32 I=0;I<3;++I) {
            auto P=[&](FVector2D Point){return FVector(Point.X*SX,Point.Y*SY,16.04f);};
            FVector A=P(Outer[I]),B=P(Inner[I]),C=P(Inner[I+1]),D=P(Outer[I+1]);
            if(SX*SY<0)Swap(B,D);
            Quad(A,B,C,D,1);
        }
    }
    auto* Mesh=NewObject<UProceduralMeshComponent>(this);
    Mesh->ComponentTags.Add(TEXT("ConcreteFoundation"));
    Mesh->SetMobility(EComponentMobility::Static);
    Mesh->SetCanEverAffectNavigation(false);Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetCastShadow(true);
    Mesh->CreateMeshSection_LinearColor(0,Vertices,Indices,Normals,UV,Surfaces,Tangents,false);
    Mesh->SetMaterial(0,ConcreteMaterial);Mesh->SetWorldLocation(Position);Mesh->RegisterComponent();
}

void ASiegeGameMode::CreateTowerTerrace(FVector Position,float HalfLength,float HalfWidth,float Yaw) {
    TArray<FVector> Vertices,Normals;
    TArray<int32> Indices;
    TArray<FVector2D> UV;
    TArray<FLinearColor> Surfaces;
    TArray<FProcMeshTangent> Tangents;
    const FQuat Rotation=FRotator(0,Yaw,0).Quaternion();
    auto World=[&](FVector P){return Position+Rotation.RotateVector(P);};
    auto Face=[&](FVector A,FVector B,FVector C,float Surface) {
        A=World(A);B=World(B);C=World(C);
        const FVector Normal=FVector::CrossProduct(B-A,C-A).GetSafeNormal();
        const FProcMeshTangent Tangent((B-A).GetSafeNormal(),false);
        const int32 Base=Vertices.Num();
        for(const FVector P:{A,B,C}) {
            Vertices.Add(P);Normals.Add(Normal);UV.Add(FVector2D(P.X,P.Y)/220.f);
            Surfaces.Add(FLinearColor(Surface,0,0,1));Tangents.Add(Tangent);
        }
        Indices.Append({Base,Base+2,Base+1});
    };
    auto Quad=[&](FVector A,FVector B,FVector C,FVector D,float Surface) {
        Face(A,B,C,Surface);Face(A,C,D,Surface);
    };
    auto Ring=[&](float X,float Y,float Cut,float Z) {
        return TArray<FVector>{{-X+Cut,-Y,Z},{X-Cut,-Y,Z},{X,-Y+Cut,Z},{X,Y-Cut,Z},
            {X-Cut,Y,Z},{-X+Cut,Y,Z},{-X,Y-Cut,Z},{-X,-Y+Cut,Z}};
    };
    auto Join=[&](const TArray<FVector>& A,const TArray<FVector>& B,float Surface) {
        for(int32 I=0;I<8;++I) {
            const int32 J=(I+1)%8;Quad(A[I],A[J],B[J],B[I],Surface);
        }
    };

    // A broad, chamfered retaining deck with a deep dark footing and a clean
    // expansion reveal. Individual approved tower pads sit flush on its top.
    Join(Ring(HalfLength,HalfWidth,54.f,-126.f),Ring(HalfLength,HalfWidth,54.f,-101.f),.2f);
    Join(Ring(HalfLength,HalfWidth,54.f,-101.f),Ring(HalfLength-5.f,HalfWidth-5.f,50.f,-95.f),.2f);
    Join(Ring(HalfLength-5.f,HalfWidth-5.f,50.f,-95.f),Ring(HalfLength-5.f,HalfWidth-5.f,50.f,-91.f),.42f);
    Join(Ring(HalfLength-5.f,HalfWidth-5.f,50.f,-91.f),Ring(HalfLength-5.f,HalfWidth-5.f,50.f,-12.f),0.f);
    Join(Ring(HalfLength-5.f,HalfWidth-5.f,50.f,-12.f),Ring(HalfLength-18.f,HalfWidth-18.f,43.f,0.f),0.f);
    const auto Top=Ring(HalfLength-18.f,HalfWidth-18.f,43.f,0.f);
    for(int32 I=0;I<8;++I)Face(FVector(0,0,0),Top[I],Top[(I+1)%8],0.f);

    // Short corner guides repeat the approved 18 cm marking treatment.
    for(int32 SX:{-1,1})for(int32 SY:{-1,1}) {
        const float OuterX=HalfLength-52.f,OuterY=HalfWidth-52.f;
        Quad(FVector(SX*(OuterX-106.f),SY*OuterY,1.f),FVector(SX*OuterX,SY*OuterY,1.f),
            FVector(SX*OuterX,SY*(OuterY-18.f),1.f),FVector(SX*(OuterX-106.f),SY*(OuterY-18.f),1.f),1.f);
        Quad(FVector(SX*(OuterX-18.f),SY*(OuterY-106.f),1.f),FVector(SX*OuterX,SY*(OuterY-106.f),1.f),
            FVector(SX*OuterX,SY*OuterY,1.f),FVector(SX*(OuterX-18.f),SY*OuterY,1.f),1.f);
    }

    auto* Mesh=NewObject<UProceduralMeshComponent>(this);
    Mesh->ComponentTags.Add(TEXT("ConcreteTowerTerrace"));
    Mesh->SetMobility(EComponentMobility::Static);
    Mesh->SetCanEverAffectNavigation(false);Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetCastShadow(true);
    Mesh->CreateMeshSection_LinearColor(0,Vertices,Indices,Normals,UV,Surfaces,Tangents,false);
    Mesh->SetMaterial(0,ConcreteMaterial);Mesh->RegisterComponent();
}
