#include "SiegeSnowVillage.h"

#include "SiegeWorld.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RotationMatrix.h"
#include "MeshDescription.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "Serialization/MemoryReader.h"
#include "StaticMeshAttributes.h"

namespace {
using SnowVillage::EVillageModel;
using enum SnowVillage::EVillageModel;

struct FVillageModel {
    const TCHAR* Asset;
    FVector Scale;
    float SnowLine;
    float SnowAmount;
    bool bVehicle;
};

const FVillageModel Models[ModelCount]={
    {TEXT("Chalet"),{2.92,2.52,2.04},.56f,.90f,false},
    {TEXT("StoneHouse"),{2.93,2.78,1.72},.48f,.94f,false},
    {TEXT("Workshop"),{2.24,2.20,1.46},.55f,.86f,false},
    {TEXT("Hatchback"),{1.72,1.60,1.62},.51f,.27f,true},
    {TEXT("Wagon"),{1.94,1.94,1.97},.59f,.38f,true},
    {TEXT("CargoVan"),{2.10,1.70,1.96},.58f,.33f,true}
};

struct FPlacement {
    EVillageModel Model;
    float X,Y,Yaw,Scale=1.f;
};

UStaticMesh* BuildVillageMesh(ASiegeGameMode& World,UMaterialInstanceDynamic* Ground,const FVillageModel& Model) {
    const FString Path=FPaths::ProjectContentDir()/TEXT("Art/SnowVillage")/(FString(Model.Asset)+TEXT(".mesh"));
    TArray<uint8> Bytes;
    if(!FFileHelper::LoadFileToArray(Bytes,*Path)||Bytes.Num()<8) {
        UE_LOG(LogTemp,Fatal,TEXT("Missing village mesh: %s"),*Path);
        return nullptr;
    }
    FMemoryReader Reader(Bytes);
    int32 VertexCount=0, IndexCount=0;
    Reader<<VertexCount<<IndexCount;
    if(VertexCount<3||IndexCount<3||IndexCount%3||8+32ll*VertexCount+4ll*IndexCount!=Bytes.Num()) {
        UE_LOG(LogTemp,Fatal,TEXT("Invalid village mesh: %s"),*Path);
        return nullptr;
    }

    FMeshDescription Description;
    FStaticMeshAttributes Attributes(Description);
    Attributes.Register();
    auto Positions=Attributes.GetVertexPositions();
    auto Normals=Attributes.GetVertexInstanceNormals();
    auto Tangents=Attributes.GetVertexInstanceTangents();
    auto Signs=Attributes.GetVertexInstanceBinormalSigns();
    auto UVs=Attributes.GetVertexInstanceUVs();
    auto Colors=Attributes.GetVertexInstanceColors();
    UVs.SetNumChannels(1);
    const FPolygonGroupID Group=Description.CreatePolygonGroup();
    TArray<FVertexInstanceID> Instances;
    Instances.Reserve(VertexCount);
    float Height=0.f;
    for(int32 I=0;I<VertexCount;++I) {
        FVector3f P,N;
        FVector2f UV;
        Reader<<P<<N<<UV;
        const FVertexID Vertex=Description.CreateVertex();
        const FVertexInstanceID Instance=Description.CreateVertexInstance(Vertex);
        Instances.Add(Instance);
        Positions[Vertex]=P;
        Normals[Instance]=N;
        const FVector3f Axis=FMath::Abs(N.Z)<.9f?FVector3f::UpVector:FVector3f::ForwardVector;
        Tangents[Instance]=FVector3f::CrossProduct(Axis,N).GetSafeNormal();
        Signs[Instance]=1.f;
        UVs.Set(Instance,0,UV);
        Height=FMath::Max(Height,P.Z);
    }
    const float InvHeight=1.f/FMath::Max(1.f,Height);
    for(const FVertexInstanceID Instance:Instances) {
        const float Z=Positions[Description.GetVertexInstanceVertex(Instance)].Z;
        Colors[Instance]=FVector4f(0,0,0,FMath::Clamp(Z*InvHeight,0.f,1.f));
    }
    for(int32 I=0;I<IndexCount;I+=3) {
        int32 A=0,B=0,C=0;
        Reader<<A<<B<<C;
        if(!Instances.IsValidIndex(A)||!Instances.IsValidIndex(B)||!Instances.IsValidIndex(C)) {
            UE_LOG(LogTemp,Fatal,TEXT("Invalid index in village mesh: %s"),*Path);
            return nullptr;
        }
        const FVertexInstanceID Triangle[]={Instances[A],Instances[B],Instances[C]};
        Description.CreateTriangle(Group,MakeArrayView(Triangle));
    }

    auto* Mesh=NewObject<UStaticMesh>(&World);
    Mesh->GetStaticMaterials().Add(FStaticMaterial(SnowVillage::MakeSurface(&World,Ground,
        Model.Asset,Model.SnowLine,Model.SnowAmount)));
    UStaticMesh::FBuildMeshDescriptionsParams Params;
    Params.bFastBuild=true;
    Params.bBuildSimpleCollision=false;
    Params.bMarkPackageDirty=false;
    if(!Mesh->BuildFromMeshDescriptions({&Description},Params)) {
        UE_LOG(LogTemp,Fatal,TEXT("Could not build village mesh: %s"),*Path);
        return nullptr;
    }
    return Mesh;
}

void PlaceMesh(ASiegeGameMode& World,UStaticMesh* Mesh,UMaterialInterface* Material,FName Tag,const FTransform& Transform) {
    auto* Component=NewObject<UStaticMeshComponent>(&World);
    Component->ComponentTags.Add(Tag);
    Component->SetStaticMesh(Mesh);
    if(Material)Component->SetMaterial(0,Material);
    Component->SetMobility(EComponentMobility::Static);
    Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Component->SetCanEverAffectNavigation(false);
    Component->SetWorldTransform(Transform);
    Component->RegisterComponent();
}

struct FCableGeometry {
    TArray<FVector> Vertices,Normals;
    TArray<int32> Indices;

    void Add(const FVector& Start,const FVector& End,float Radius) {
        constexpr int32 Sides=6, Segments=12;
        const FVector Delta=End-Start;
        const FVector Right=FVector::CrossProduct(FVector::UpVector,Delta).GetSafeNormal();
        const double Sag=FMath::Clamp(Delta.Size()*.026,6.,59.);
        const int32 First=Vertices.Num();
        for(int32 Segment=0;Segment<=Segments;++Segment) {
            const double T=double(Segment)/Segments;
            const FVector Center=FMath::Lerp(Start,End,T)-FVector::UpVector*(4.*T*(1.-T)*Sag);
            const FVector Tangent=(Delta-FVector::UpVector*(4.*Sag*(1.-2.*T))).GetSafeNormal();
            const FVector Up=FVector::CrossProduct(Tangent,Right);
            for(int32 Side=0;Side<Sides;++Side) {
                const double Angle=2.*PI*Side/Sides;
                const FVector Normal=Right*FMath::Cos(Angle)+Up*FMath::Sin(Angle);
                Vertices.Add(Center+Normal*Radius);
                Normals.Add(Normal);
                if(Segment==Segments)continue;
                const int32 A=First+Segment*Sides+Side;
                const int32 B=First+Segment*Sides+(Side+1)%Sides;
                Indices.Append({A,A+Sides,B,B,A+Sides,B+Sides});
            }
        }
    }
};

int32 PlaceUtilities(ASiegeGameMode& World,UStaticMesh* Block,UMaterialInterface* Solid,
    TFunctionRef<float(float,float)> Height) {
    using namespace SnowVillage;
    auto* PoleMesh=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
    auto* Timber=UMaterialInstanceDynamic::Create(Solid,&World);
    auto* Metal=UMaterialInstanceDynamic::Create(Solid,&World);
    auto* Porcelain=UMaterialInstanceDynamic::Create(Solid,&World);
    Timber->SetVectorParameterValue(TEXT("Tint"),FLinearColor(.23f,.16f,.108f));
    Metal->SetVectorParameterValue(TEXT("Tint"),FLinearColor(.052f,.058f,.064f));
    Porcelain->SetVectorParameterValue(TEXT("Tint"),FLinearColor(.57f,.59f,.55f));

    const FName PoleTag(TEXT("SnowVillageUtilityPole"));
    const FVector Offset(0,27,0);
    TArray<FVector> PoleTops[static_cast<int32>(EFrontage::Count)];
    FCableGeometry Cable;
    for(const FUtilityRun& Run:UtilityRuns) {
        auto& Tops=PoleTops[static_cast<int32>(Run.Frontage)];
        const int32 FeedSpans=FMath::CeilToInt((Run.Begin-UtilityFeedWest)/1430.f);
        for(int32 Index=-FeedSpans;Index<=Run.Spans;++Index) {
            const float X=Index<0?FMath::Lerp(Run.Begin,UtilityFeedWest,float(-Index)/FeedSpans):
                FMath::Lerp(Run.Begin,Run.End,float(Index)/Run.Spans);
            const float Y=UtilityY(Run,X);
            if(NearBranch(X,Y,97.f))continue;
            const float Z=Height(X,Y);
            const FVector Top(X,Y,Z+Run.PoleHeight);
            PlaceMesh(World,PoleMesh,Timber,PoleTag,FTransform(FRotator::ZeroRotator,
                Top-FVector(0,0,(Run.PoleHeight-7.f)*.5f),FVector(.185,.185,(Run.PoleHeight+12.f)*.01f)));
            if(Run.bSingle) {
                PlaceMesh(World,PoleMesh,Porcelain,PoleTag,FTransform(FRotator::ZeroRotator,
                    Top,FVector(.115,.115,.14)));
                if(!Tops.IsEmpty())Cable.Add(Tops.Last(),Top,1.5f);
                Tops.Add(Top);
                continue;
            }
            PlaceMesh(World,Block,Timber,PoleTag,FTransform(FRotator::ZeroRotator,
                Top-FVector(0,0,18),FVector(.11,.88,.12)));
            for(const float Side:{-1.f,1.f}) {
                const FVector Contact=Top+Offset*Side;
                PlaceMesh(World,PoleMesh,Porcelain,PoleTag,FTransform(FRotator::ZeroRotator,
                    Contact-FVector(0,0,7),FVector(.11,.11,.14)));
                if(!Tops.IsEmpty())Cable.Add(Tops.Last()+Offset*Side,Contact,1.55f);
            }
            Tops.Add(Top);
        }
    }

    int32 Drops=0;
    for(const FHomeSite& Home:Homes) {
        const FVector2f Place=HomeLocation(Home);
        const FVector2f Front=HomeEntry(Home);
        const FVector2f Tangent=FVector2f(Front.Y-Place.Y,Place.X-Front.X).GetSafeNormal();
        const float WallInset=Home.Model==Chalet?34.f:Home.Model==StoneHouse?27.f:15.f;
        const FVector2f Attach=HomeEntry(Home,-WallInset)+Tangent*33.f;
        const float Eave=Home.Model==Chalet?194.f:Home.Model==StoneHouse?181.f:163.f;
        const FVector Anchor(Attach.X,Attach.Y,Height(Place.X,Place.Y)+Eave*Home.Scale);
        const auto& Tops=PoleTops[static_cast<int32>(Home.Frontage)];
        if(Tops.IsEmpty())continue;
        FVector Nearest=Tops[0];
        for(const FVector& Top:Tops) {
            if(FVector::DistSquared2D(Top,Anchor)<FVector::DistSquared2D(Nearest,Anchor))Nearest=Top;
        }
        const double Side=FMath::Sign(Anchor.Y-Nearest.Y);
        Cable.Add(IsLower(Home)?Nearest:Nearest+Offset*Side,Anchor,1.3f);
        PlaceMesh(World,Block,Porcelain,PoleTag,FTransform(FRotator(0,HomeYaw(Home),0),
            Anchor,FVector(.08,.14,.08)));
        ++Drops;
    }

    auto* Lines=NewObject<UProceduralMeshComponent>(&World);
    Lines->ComponentTags.Add(TEXT("SnowVillagePowerLines"));
    Lines->SetMobility(EComponentMobility::Static);
    Lines->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Lines->SetCanEverAffectNavigation(false);
    Lines->SetCastShadow(false);
    Lines->SetMaterial(0,Metal);
    Lines->CreateMeshSection_LinearColor(0,Cable.Vertices,Cable.Indices,Cable.Normals,{}, {}, {},false);
    Lines->RegisterComponent();
    return Drops;
}
}

void SnowVillage::Create(ASiegeGameMode& World, UMaterialInstanceDynamic* Ground,
    TFunctionRef<float(float,float)> Height) {
    const FPlacement StreetCars[]={
        {Wagon,-1950,-1700,5}, {Hatchback,-4810,-2210,178,.93f},
        {Wagon,-5550,-2300,173,.96f}, {Hatchback,-6350,-2330,-6,.94f},
        {Wagon,-3830,-3750,86}, {Hatchback,-5830,-3735,-8,.92f},
        {Wagon,-6670,-4370,6,.93f}, {Hatchback,-3650,-4400,26,.94f},
        {Wagon,-3720,-3260,74,.92f}
    };
    UStaticMesh* VillageMeshes[ModelCount]{};
    int32 Cars=0;
    const auto Place=[&](const FPlacement& Prop) {
        const FVillageModel& Model=Models[Prop.Model];
        auto*& Mesh=VillageMeshes[Prop.Model];
        if(!Mesh)Mesh=BuildVillageMesh(World,Ground,Model);
        FVector P(Prop.X,Prop.Y,Height(Prop.X,Prop.Y));
        const FRotator Yaw(0,Prop.Yaw,0);
        FQuat Rotation=Yaw.Quaternion();
        if(Model.bVehicle) {
            const FVector Forward=Yaw.Vector(), Right(-Forward.Y,Forward.X,0);
            const auto GroundAt=[&](FVector Offset) {return Height(P.X+Offset.X,P.Y+Offset.Y);};
            const double Rise=GroundAt(Forward*118)-GroundAt(-Forward*118);
            const double Cross=GroundAt(Right*71)-GroundAt(-Right*71);
            Rotation=FRotationMatrix::MakeFromXY(Forward*236+FVector(0,0,Rise),
                Right*142+FVector(0,0,Cross)).ToQuat();
            ++Cars;
        } else {
            P.Z-=6;
        }
        PlaceMesh(World,Mesh,nullptr,Model.bVehicle?TEXT("SnowVillageCar"):TEXT("SnowVillageHouse"),
            FTransform(Rotation,P,Model.Scale*Prop.Scale));
    };
    int32 LowerHomes=0;
    for(const FHomeSite& Home:Homes) {
        const FVector2f At=HomeLocation(Home);
        Place({Home.Model,At.X,At.Y,HomeYaw(Home),Home.Scale});
        LowerHomes+=IsLower(Home)?1:0;
    }
    for(const FPlacement& Car:StreetCars) {
        if(!NearBranch(Car.X,Car.Y,125.f)&&!HomeClearance(Car.X,Car.Y,76.f))Place(Car);
    }
    for(const FHomeParking& Bay:HomeParking) {
        const FVector2f At=HomeParkingAt(Bay);
        Place({Bay.Model,At.X,At.Y,FMath::Sign(Bay.Offset)*90.f,.96f});
    }

    auto* Block=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));
    auto* Solid=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Materials/M_StoneMetal.M_StoneMetal"));
    auto* Concrete=UMaterialInstanceDynamic::Create(Solid,&World);
    Concrete->SetVectorParameterValue(TEXT("Tint"),FLinearColor(.35f,.37f,.37f));
    for(int32 LotIndex=0;LotIndex<UE_ARRAY_COUNT(ParkingLots);++LotIndex) {
        const FParkingLot& Lot=ParkingLots[LotIndex];
        const float StallWidth=2.f*(Lot.HalfWidth-41.f)/Lot.Slots;
        for(int32 Slot=0;Slot<Lot.Slots;++Slot) {
            const float X=Lot.X+(Slot-(Lot.Slots-1)*.5f)*StallWidth;
            const float WheelStopY=Lot.Y+Lot.Side*(Lot.HalfDepth-43.f);
            const FVector Stop(X,WheelStopY,Height(X,WheelStopY)+4.f);
            PlaceMesh(World,Block,Concrete,TEXT("SnowVillageParking"),
                FTransform(FRotator::ZeroRotator,Stop,FVector(1.05,.17,.10)));
            const bool bVan=LotIndex==0&&Slot==1;
            if(Slot==(LotIndex+1)%Lot.Slots&&!bVan)continue;
            const float Y=Lot.Y+Lot.Side*9.f;
            const EVillageModel Model=bVan?CargoVan:(Slot+LotIndex)%2!=0?Wagon:Hatchback;
            Place({Model,X,Y,Lot.Side*90.f+(Slot-1)*3.f,.93f});
        }
    }
    const int32 Drops=PlaceUtilities(World,Block,Solid,Height);
    UE_LOG(LogTemp,Display,TEXT("Snow Pass village: %d buildings (%d on lower street), %d service drops, %d parked cars and %d car parks."),
        static_cast<int32>(UE_ARRAY_COUNT(Homes)),LowerHomes,Drops,Cars,static_cast<int32>(UE_ARRAY_COUNT(ParkingLots)));
}
