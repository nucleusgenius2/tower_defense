#include "SiegeWorld.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Misc/SecureHash.h"
#include "StaticMeshResources.h"
#include "Camera/CameraComponent.h"
#include "Chaos/TriangleMeshImplicitObject.h"
#include "PhysicsEngine/BodySetup.h"
#if WITH_EDITOR
#include "Algo/AnyOf.h"
#include "IMeshReductionManagerModule.h"
#include "IMeshReductionInterfaces.h"
#include "MeshElementRemappings.h"
#include "MeshReductionSettings.h"
#include "OverlappingCorners.h"
#include "Modules/ModuleManager.h"
#endif

const FSiegeTowerSpec& ASiegeGameMode::TowerSpec(int32 Kind) {
    static const FSiegeTowerSpec Specs[]={
        {TEXT("ПРОТИВОПЕХОТНАЯ"),TEXT("Малые пули Guardian II. Одна наземная цель."),1500,.14f,18,0,120,FLinearColor(1,.74f,.25f)},
        {TEXT("АРТИЛЛЕРИЯ EDF"),TEXT("Снаряд линкора. Взрыв по площади."),2050,1.35f,95,210,220,FLinearColor(1,.55f,.15f)},
        {TEXT("ЛАЗЕР «КРЕПОСТЬ»"),TEXT("При получении звезды синий луч сменяется фиолетовым."),1900,2.1f,215,0,320,FLinearColor(.3f,.7f,1)},
        {TEXT("ПВО EDF"),TEXT("Ракета крейсера EDF. Только воздушные цели."),1650,.85f,100,0,200,FLinearColor(1,.65f,.24f)},
        {TEXT("ОСАДНЫЙ ЛАЗЕР EDF"),TEXT("Красный луч командира. Удар по площади."),1750,2.4f,100,225,360,FLinearColor(1,.2f,.2f)},
        {TEXT("ЭЛЕКТРИЧЕСКАЯ"),TEXT("Электрический луч M5. Одна наземная цель."),1650,1.15f,115,0,240,FLinearColor(.25f,.65f,1)},
        {TEXT("ПУЛЕМЁТ «ТРАССЕР»"),TEXT("Новые пули. Для сравнения с Guardian II."),1500,.14f,18,0,120,FLinearColor(1,.42f,.08f)},
        {TEXT("ОГНЕМЁТНАЯ"),TEXT("Короткая струя накрывает наземные цели в конусе."),1250,.22f,18,0,180,FLinearColor(1,.46f,.12f)}
    };
    static_assert(UE_ARRAY_COUNT(Specs)==TowerTypes);
    return Specs[FMath::Clamp(Kind,0,TowerTypes-1)];
}

namespace {
struct FCombatVertex {FVector3f Position,Normal;FVector2f UV;};
static_assert(sizeof(FCombatVertex)==32);
const FName FortressAccentSlotName(TEXT("FortressAccent"));

void LoadVehiclePivots(const TCHAR* Name, TArrayView<FVector> Pivots) {
    const FString Path=FPaths::ProjectContentDir()/TEXT("Art/TechFront")/Name;
    TArray<uint8> Bytes;
    const bool bLoaded=FFileHelper::LoadFileToArray(Bytes,*Path);
    checkf(bLoaded && Bytes.Num()==Pivots.Num()*sizeof(FVector3f),TEXT("Invalid vehicle pivots: %s"),*Path);
    for (int32 Index=0; Index<Pivots.Num(); ++Index) {
        FVector3f Pivot;
        FMemory::Memcpy(&Pivot,Bytes.GetData()+Index*sizeof(Pivot),sizeof(Pivot));
        Pivots[Index]=FVector(Pivot);
    }
}

struct FVehicleMeshPoses {
    TArray<FTransform> Current, Previous;

    void AddPart(const FTransform& Body, const FTransform& PreviousBody, const FVector& Pivot,
        const FQuat& Rotation, const FQuat& PreviousRotation) {
        Current.Emplace(Body.GetRotation()*Rotation,Body.TransformPosition(Pivot),Body.GetScale3D());
        Previous.Emplace(PreviousBody.GetRotation()*PreviousRotation,PreviousBody.TransformPosition(Pivot),
            PreviousBody.GetScale3D());
    }

    void Upload(UInstancedStaticMeshComponent* Component, TConstArrayView<float> CustomData={}) const {
        if (Component->GetInstanceCount()!=Current.Num()) {
            Component->ClearInstances();
            Component->AddInstances(Current,false,false,false);
        }
        if (Current.IsEmpty()) return;
        Component->BatchUpdateInstancesTransforms(0,Current,Previous);
        if (!CustomData.IsEmpty()) Component->SetCustomData(0,Current.Num()-1,CustomData);
        Component->MarkRenderInstancesDirty();
    }
};

void LoadCombatDescription(const FString& Path,FMeshDescription& Description,bool bSplitFortressAccent=false) {
    TArray<uint8> Bytes;
    if(!FFileHelper::LoadFileToArray(Bytes,*Path)) UE_LOG(LogTemp,Fatal,TEXT("Missing combat mesh %s"),*Path);
    check(Bytes.Num()>=12);uint32 Counts[3];FMemory::Memcpy(Counts,Bytes.GetData(),12);
    check(Counts[0]>0&&Counts[0]<1000000&&Counts[1]>0&&Counts[1]%3==0);
    check(uint64(Bytes.Num())==12+uint64(Counts[0])*32+uint64(Counts[1])*4);
    TArray<FCombatVertex> Source;Source.SetNumUninitialized(Counts[0]);
    TArray<uint32> Indices;Indices.SetNumUninitialized(Counts[1]);
    FMemory::Memcpy(Source.GetData(),Bytes.GetData()+12,Source.Num()*32);
    FMemory::Memcpy(Indices.GetData(),Bytes.GetData()+12+Source.Num()*32,Indices.Num()*4);
    FStaticMeshAttributes Attributes(Description);Attributes.Register();
    Attributes.GetVertexInstanceUVs().SetNumChannels(1);
    const FPolygonGroupID Group=Description.CreatePolygonGroup();
    FPolygonGroupID AccentGroup;
    if(bSplitFortressAccent) {
        AccentGroup=Description.CreatePolygonGroup();
        Attributes.GetPolygonGroupMaterialSlotNames()[AccentGroup]=FortressAccentSlotName;
    }
    TArray<FVertexID> Vertices;
    for(const auto& V:Source){auto ID=Description.CreateVertex();Vertices.Add(ID);Attributes.GetVertexPositions()[ID]=V.Position;}
    for(int32 I=0;I<Indices.Num();I+=3) {
        FVertexInstanceID Corners[3];
        bool bUpperInsert=bSplitFortressAccent;
        for(int32 J=0;J<3;++J) {
            const uint32 V=Indices[I+J];check(V<Counts[0]);
            // The A03 barrel mesh contains the flat top insert at 64.8 cm.
            bUpperInsert=bUpperInsert&&FMath::IsNearlyEqual(Source[V].Position.Z,64.8f,.02f);
            Corners[J]=Description.CreateVertexInstance(Vertices[V]);
            Attributes.GetVertexInstanceNormals()[Corners[J]]=Source[V].Normal;
            Attributes.GetVertexInstanceUVs().Set(Corners[J],0,Source[V].UV);
        }
        Description.CreatePolygon(bUpperInsert?AccentGroup:Group,Corners);
    }
    FStaticMeshOperations::ComputeTriangleTangentsAndNormals(Description);
    FStaticMeshOperations::ComputeTangentsAndNormals(Description,EComputeNTBsFlags::Tangents|EComputeNTBsFlags::UseMikkTSpace|EComputeNTBsFlags::IgnoreDegenerateTriangles);
}
#if WITH_EDITOR
void SplitHunterDetails(const FMeshDescription& Source, TConstArrayView<FVector> Headlamps,
    FMeshDescription& Body, FMeshDescription& Details, FMeshDescription& Barrel) {
    TArray<FBox3f, TInlineAllocator<2>> LampBounds;
    const FVector3f LampExtent(4.f, 1.1f, 1.05f);
    for (const FVector& Headlamp : Headlamps) {
        const FVector3f Centre(Headlamp);
        LampBounds.Emplace(Centre - LampExtent, Centre + LampExtent);
    }
    // Keep the sloped plate behind the lamps so a reduced nose cannot cover the lenses.
    const FBox3f ArmourBounds(FVector3f(2.5f, -8.7f, 9.8f), FVector3f(25.f, 8.7f, 15.f));
    // Reduce the barrel on its own so the narrow muzzle cannot collapse into the hull.
    const FBox3f BarrelBounds(FVector3f(3.75f, -3.1f, 14.8f), FVector3f(36.f, 3.1f, 22.5f));
    const auto Positions = FStaticMeshConstAttributes(Source).GetVertexPositions();
    TArray<FPolygonID> BodyPolygons, DetailPolygons, BarrelPolygons;
    for (FTriangleID Triangle : Source.Triangles().GetElementIDs()) {
        const auto Vertices = Source.GetTriangleVertices(Triangle);
        const auto Inside = [&](const FBox3f& Bounds) {
            return Bounds.IsInside(Positions[Vertices[0]]) && Bounds.IsInside(Positions[Vertices[1]]) &&
                Bounds.IsInside(Positions[Vertices[2]]);
        };
        const FPolygonID Polygon = Source.GetTrianglePolygon(Triangle);
        // Keep the rear edge through the center of the hull at distant zoom.
        const bool bRearEdge=Algo::AnyOf(Vertices,[&](FVertexID Vertex) {
            return Positions[Vertex].X < -35.1f && FMath::Abs(Positions[Vertex].Y) < .8f;
        });
        if (Inside(BarrelBounds))
            BarrelPolygons.Add(Polygon);
        else if (bRearEdge || Algo::AnyOf(LampBounds, Inside) || Inside(ArmourBounds))
            DetailPolygons.Add(Polygon);
        else
            BodyPolygons.Add(Polygon);
    }

    FElementIDRemappings Remappings;
    Body = Source;
    Body.DeletePolygons(DetailPolygons);
    Body.DeletePolygons(BarrelPolygons);
    Body.Compact(Remappings);

    Details = Source;
    Details.DeletePolygons(BodyPolygons);
    Details.DeletePolygons(BarrelPolygons);
    Details.Compact(Remappings);

    Barrel = Source;
    Barrel.DeletePolygons(BodyPolygons);
    Barrel.DeletePolygons(DetailPolygons);
    Barrel.Compact(Remappings);
}

void ReduceCombatMesh(const FMeshDescription& Source, FMeshDescription& Output, float Fraction, float& Deviation) {
    auto* Reducer=FModuleManager::LoadModuleChecked<IMeshReductionManagerModule>(TEXT("MeshReductionInterface")).GetStaticMeshReductionInterface();
    check(Reducer);
    FMeshReductionSettings Settings;
    Settings.PercentTriangles=Fraction;
    Settings.SilhouetteImportance=EMeshFeatureImportance::High;
    Settings.TextureImportance=EMeshFeatureImportance::High;
    Settings.bRecalculateNormals=false;
    FOverlappingCorners Corners;
    FStaticMeshOperations::FindOverlappingCorners(Corners,Source,.0001f);
    FStaticMeshAttributes(Output).Register();
    Reducer->ReduceMeshDescription(Output,Deviation,Source,Corners,Settings);
}

void SaveCombatDescription(const FString& Path,const FMeshDescription& Description) {
    FStaticMeshConstAttributes A(Description);TArray<FCombatVertex> Vertices;TArray<uint32> Indices;
    for(auto Triangle:Description.Triangles().GetElementIDs())for(auto VI:Description.GetTriangleVertexInstances(Triangle)) {
        FCombatVertex V;V.Position=A.GetVertexPositions()[Description.GetVertexInstanceVertex(VI)];
        V.Normal=A.GetVertexInstanceNormals()[VI];V.UV=A.GetVertexInstanceUVs().Get(VI,0);
        Indices.Add(Vertices.Num());Vertices.Add(V);
    }
    const uint32 Header[]={uint32(Vertices.Num()),uint32(Indices.Num()),1};TArray<uint8> Bytes;
    Bytes.Append(reinterpret_cast<const uint8*>(Header),12);
    Bytes.Append(reinterpret_cast<const uint8*>(Vertices.GetData()),Vertices.Num()*32);
    Bytes.Append(reinterpret_cast<const uint8*>(Indices.GetData()),Indices.Num()*4);
    check(FFileHelper::SaveArrayToFile(Bytes,*Path));
}
#endif
UStaticMesh* LoadCombatMesh(AActor* Owner,const TCHAR* Name,UMaterialInterface* Material,
    TConstArrayView<FVector> Headlamps,bool bHasAuthoredFarLOD=false) {
    const FString Root=FPaths::ProjectContentDir()/TEXT("Art/TechFront"),Base=Root/FString(Name);
    FMeshDescription Descriptions[3];LoadCombatDescription(Base+TEXT(".mesh"),Descriptions[0]);
    TArray<uint8> Original;check(FFileHelper::LoadFileToArray(Original,*(Base+TEXT(".mesh"))));
    uint8 Digest[20];FSHA1::HashBuffer(Original.GetData(),Original.Num(),Digest);
    const bool bHunter = !Headlamps.IsEmpty();
    const TCHAR* LODVersion=bHunter ? TEXT("TechFrontLOD6:") : TEXT("TechFrontLOD1:");
    const FString Signature=FString(LODVersion)+BytesToHex(Digest,20);FString Cached;
    const bool Fresh=FFileHelper::LoadFileToString(Cached,*(Base+TEXT("_LODs.hash")))&&Cached==Signature;
#if WITH_EDITOR
    FMeshDescription Body, Details, Barrel;
#endif
    for(int32 LOD=1;LOD<=2;++LOD) {
        const FString Path=Base+FString::Printf(TEXT("_LOD%d.mesh"),LOD);
        if ((bHasAuthoredFarLOD && LOD==2) || (Fresh && IFileManager::Get().FileExists(*Path)))
            LoadCombatDescription(Path,Descriptions[LOD]);
        else {
#if WITH_EDITOR
            float Deviation = 0;
            if (bHunter) {
                if (Barrel.Triangles().Num() == 0)
                    SplitHunterDetails(Descriptions[0], Headlamps, Body, Details, Barrel);
                ReduceCombatMesh(Body, Descriptions[LOD], LOD==1?.25f:.060f, Deviation);
                FMeshDescription ReducedBarrel;
                float BarrelDeviation = 0;
                ReduceCombatMesh(Barrel, ReducedBarrel, LOD==1?.44f:.30f, BarrelDeviation);
                FStaticMeshOperations::AppendMeshDescription(ReducedBarrel, Descriptions[LOD], {});
                FStaticMeshOperations::AppendMeshDescription(Details, Descriptions[LOD], {});
                Deviation = FMath::Max(Deviation, BarrelDeviation);
            } else {
                ReduceCombatMesh(Descriptions[0], Descriptions[LOD], LOD==1?.25f:.08f, Deviation);
            }
            check(Descriptions[LOD].Triangles().Num()>0);SaveCombatDescription(Path,Descriptions[LOD]);
            UE_LOG(LogTemp,Display,TEXT("TechFront prepared %s LOD%d: %d triangles (original %d), deviation %.3f"),Name,LOD,Descriptions[LOD].Triangles().Num(),Descriptions[0].Triangles().Num(),Deviation);
#else
            checkf(false,TEXT("Prepare TechFront LODs in an editor build before packaging"));
#endif
        }
    }
#if WITH_EDITOR
    if(!Fresh)check(FFileHelper::SaveStringToFile(Signature,*(Base+TEXT("_LODs.hash"))));
#endif
    auto* Mesh=NewObject<UStaticMesh>(Owner);Mesh->GetStaticMaterials().Add(FStaticMaterial(Material));
    Mesh->bAllowCPUAccess=bHunter;
    UStaticMesh::FBuildMeshDescriptionsParams Params;Params.bFastBuild=true;Params.bBuildSimpleCollision=false;Params.bCommitMeshDescription=false;
    check(Mesh->BuildFromMeshDescriptions({&Descriptions[0],&Descriptions[1],&Descriptions[2]},Params));
    if(bHunter) {
        // Cook the visible hull for local-space impact queries. Tank instances have world collision disabled.
        UBodySetup* Hull=Mesh->GetBodySetup();
        Hull->bMeshCollideAll=true;
        Hull->CollisionTraceFlag=CTF_UseComplexAsSimple;
        Hull->CreatePhysicsMeshes();
    }
    Mesh->GetRenderData()->ScreenSize[0].Default=1;
    // Keep Hunter's source geometry at normal map zoom and reduce it at long range.
    Mesh->GetRenderData()->ScreenSize[1].Default=bHunter?.042f:.12f;
    Mesh->GetRenderData()->ScreenSize[2].Default=bHunter?.027f:.055f;
    return Mesh;
}
}

void ASiegeGameMode::LoadTowerModels() {
    const FString Root=FPaths::ProjectContentDir()/TEXT("Art/TurretPack");
    // Pitch axes from the FBX barrel controls, in the baked turret mesh coordinates.
    const TMap<FString,FVector> BarrelPivots={
        {TEXT("A01"),FVector(0,0,31.308)}, {TEXT("A03"),FVector(0,0,30.465)},
        {TEXT("A05"),FVector(0,0,37.553)},
        {TEXT("B01"),FVector(0,0,37.263)}, {TEXT("C02"),FVector(0,0,62.742)},
        {TEXT("C03"),FVector(-3.735,0,67.738)}, {TEXT("D01"),FVector(.600,0,70.132)},
        {TEXT("D05"),FVector(0,0,65.686)},
    };
    TMap<FString, int32> Loaded;
    auto LoadPart=[&](const FString& ModelPath, const TCHAR* Part, UMaterialInterface* Material,bool bSplitFortressAccent=false) {
        FMeshDescription Description;
        LoadCombatDescription(ModelPath+Part+TEXT(".mesh"),Description,bSplitFortressAccent);
        auto* Mesh=NewObject<UStaticMesh>(this);
        Mesh->GetStaticMaterials().Add(FStaticMaterial(Material));
        if(bSplitFortressAccent)
            Mesh->GetStaticMaterials().Add(FStaticMaterial(Material,FortressAccentSlotName));
        UStaticMesh::FBuildMeshDescriptionsParams Params;
        Params.bFastBuild=true;
        Params.bBuildSimpleCollision=false;
        Params.bCommitMeshDescription=false;
        if(!Mesh->BuildFromMeshDescriptions({&Description},Params))
            UE_LOG(LogTemp,Fatal,TEXT("Could not build turret mesh %s%s"),*ModelPath,Part);
        Resources.Add(Mesh);
        return Mesh;
    };
    for(int32 Kind=0; Kind<TowerTypes; ++Kind) {
        const FString Id=TowerModelId(Kind);
        auto& Model=TowerModels[Kind];
        const FString Path=Root/(Id+TEXT("_"));
        auto* Material=TowerMaterials[Kind][0];
        if(const int32* Other=Loaded.Find(Id)) {
            Model=TowerModels[*Other];
            continue;
        }
        Model.Base=LoadPart(Path,TEXT("Base"),Material);
        Model.Head=LoadPart(Path,TEXT("Head"),Material);
        Model.Barrel=LoadPart(Path,Kind==FlamethrowerTower?TEXT("FlameBarrel"):TEXT("Barrel"),Material,Kind==FortressTower);
        Model.BarrelPivot=BarrelPivots.FindChecked(Id);

        TArray<uint8> Bytes;
        const bool bLoaded=FFileHelper::LoadFileToArray(Bytes,*(Path+TEXT("Muzzles.bin")));
        if(!bLoaded || Bytes.Num()==0 || Bytes.Num()>4*sizeof(FVector3f) || Bytes.Num()%sizeof(FVector3f)!=0)
            UE_LOG(LogTemp,Fatal,TEXT("Invalid muzzle positions for turret %s"),*Id);
        Model.Muzzles.SetNumUninitialized(Bytes.Num()/sizeof(FVector3f));
        FMemory::Memcpy(Model.Muzzles.GetData(),Bytes.GetData(),Bytes.Num());
        Loaded.Add(Id,Kind);
    }
}

void ASiegeGameMode::CreateCombatMeshes() {
    LoadTowerModels();
    // A closed 120-triangle solid, shared by every projectile and spark.
    FMeshDescription CoreDescription;FStaticMeshAttributes CoreAttributes(CoreDescription);CoreAttributes.Register();
    CoreAttributes.GetVertexInstanceUVs().SetNumChannels(1);const auto CoreGroup=CoreDescription.CreatePolygonGroup();
    auto Triangle=[&](FVector3f A,FVector3f B,FVector3f C) {
        FVertexInstanceID Corners[3];const FVector3f Points[]={A,B,C};
        for(int32 I=0;I<3;++I){auto V=CoreDescription.CreateVertex();CoreAttributes.GetVertexPositions()[V]=Points[I]*50;Corners[I]=CoreDescription.CreateVertexInstance(V);CoreAttributes.GetVertexInstanceNormals()[Corners[I]]=Points[I];CoreAttributes.GetVertexInstanceUVs().Set(Corners[I],0,FVector2f::ZeroVector);}
        CoreDescription.CreatePolygon(CoreGroup,Corners);
    };
    auto Sphere=[](int32 Ring,int32 Side){const float T=PI*Ring/6,P=2*PI*Side/12;return FVector3f(FMath::Sin(T)*FMath::Cos(P),FMath::Sin(T)*FMath::Sin(P),FMath::Cos(T));};
    for(int32 R=0;R<6;++R)for(int32 S=0;S<12;++S){if(R>0)Triangle(Sphere(R,S),Sphere(R+1,S),Sphere(R,S+1));if(R<5)Triangle(Sphere(R,S+1),Sphere(R+1,S),Sphere(R+1,S+1));}
    FStaticMeshOperations::ComputeTriangleTangentsAndNormals(CoreDescription);
    FStaticMeshOperations::ComputeTangentsAndNormals(CoreDescription,EComputeNTBsFlags::Tangents|EComputeNTBsFlags::UseMikkTSpace|EComputeNTBsFlags::IgnoreDegenerateTriangles);
    auto* CoreMesh=NewObject<UStaticMesh>(this);CoreMesh->GetStaticMaterials().Add(FStaticMaterial(ProjectileCores->GetMaterial(0)));
    UStaticMesh::FBuildMeshDescriptionsParams CoreParams;CoreParams.bFastBuild=true;CoreParams.bBuildSimpleCollision=false;CoreParams.bCommitMeshDescription=false;
    check(CoreMesh->BuildFromMeshDescriptions({&CoreDescription},CoreParams));Resources.Add(CoreMesh);ProjectileCores->SetStaticMesh(CoreMesh);
    ProjectileCores->AddInstance(FTransform(FRotator::ZeroRotator,FVector(100000,100000,0),FVector(1)));
    ProjectileCores->SetCustomDataValue(0,0,1,false);
    TArray<uint8> LampData;check(FFileHelper::LoadFileToArray(LampData,*(FPaths::ProjectContentDir()/TEXT("Art/TechFront/HunterHeadlights.lamps")))&&LampData.Num()==28);
    HeadlampOffsets.Reset();for(int32 Lamp=0;Lamp<2;++Lamp){FVector3f P;FMemory::Memcpy(&P,LampData.GetData()+4+Lamp*12,12);HeadlampOffsets.Add(FVector(P));}
    TArray<uint8> BurnPoints;
    const bool bLoadedBurnPoints=FFileHelper::LoadFileToArray(BurnPoints,*(FPaths::ProjectContentDir()/TEXT("Art/TechFront/HunterBurnPoints.bin")));
    check(bLoadedBurnPoints && BurnPoints.Num()==TankBurnPointCount*sizeof(FVector3f));
    // Engine compartment and wing roots of the EDF gunship, in local model units.
    const FVector3f CopterDamagePoints[TankBurnPointCount]={{-16,0,10},{0,-16,12},{0,16,12}};
    for (int32 Index=0; Index<UE_ARRAY_COUNT(HunterBurnPoints); ++Index) {
        FVector3f Point;
        FMemory::Memcpy(&Point,BurnPoints.GetData()+Index*sizeof(Point),sizeof(Point));
        HunterBurnPoints[Index]=FVector(Point);
        const FName Parameter(*FString::Printf(TEXT("BurnPoint%d"),Index+1));
        CombatModelMaterials[0]->SetVectorParameterValue(Parameter,FLinearColor(Point.X,Point.Y,Point.Z));
        const FVector3f& CopterPoint=CopterDamagePoints[Index];
        CombatModelMaterials[1]->SetVectorParameterValue(Parameter,FLinearColor(CopterPoint.X,CopterPoint.Y,CopterPoint.Z));
    }
    LoadVehiclePivots(TEXT("HunterAxles.bin"),HunterAxles);
    LoadVehiclePivots(TEXT("CopterRotorHubs.bin"),CopterRotorHubs);
    const auto SetModel=[&](UInstancedStaticMeshComponent* Component,const TCHAR* Name,int32 MaterialIndex,
        FVector2f PartLODSizes=FVector2f::ZeroVector) {
        auto* Material=CombatModelMaterials[MaterialIndex].Get();
        const auto Headlamps=Component==TankBodies ? TConstArrayView<FVector>(HeadlampOffsets) : TConstArrayView<FVector>();
        auto* Mesh=LoadCombatMesh(this,Name,Material,Headlamps,PartLODSizes.X>0);
        if (PartLODSizes.X>0) {
            Mesh->GetRenderData()->ScreenSize[1].Default=PartLODSizes.X;
            Mesh->GetRenderData()->ScreenSize[2].Default=PartLODSizes.Y;
        }
        Resources.Add(Mesh);
        Component->SetStaticMesh(Mesh);
        Component->SetMaterial(0,Material);
    };
    SetModel(TankBodies,TEXT("Hunter"),0);
    // The smaller bounds of the axle and blade meshes have smaller projected diameters.
    SetModel(HunterRoadWheels,TEXT("HunterRoadWheels"),0,{.016f,.010f});
    SetModel(HunterSprockets,TEXT("HunterSprockets"),0,{.016f,.010f});
    SetModel(Copters,TEXT("Copter"),1);
    SetModel(CopterUpperRotors,TEXT("CopterUpperRotor"),1,{.029f,.014f});
    SetModel(CopterLowerRotors,TEXT("CopterLowerRotor"),1,{.029f,.014f});
    SetModel(Missiles,TEXT("AAMissile"),2);
    auto* WreckMesh=LoadCombatMesh(this,TEXT("HunterWreck"),HunterWrecks->GetMaterial(0),{});
    Resources.Add(WreckMesh);
    HunterWrecks->SetStaticMesh(WreckMesh);
}

FVector ASiegeGameMode::EnemyLocation(const FSiegeOrc& O) const {
    if(O.Kind==2)return FVector(O.Position.X,O.Position.Y,CopterAltitude);
    return WorldAt(O.Position.X,O.Position.Y,IsTank(O.Kind)?5.f+48.f*VehicleScaleMultiplier:40.f);
}

FTransform ASiegeGameMode::TankTransform(const FSiegeOrc& Tank) const {
    const FVector2f P=Tank.Position;
    const FVector Up(Height(P.X-20,P.Y)-Height(P.X+20,P.Y),Height(P.X,P.Y-20)-Height(P.X,P.Y+20),40);
    const FVector Forward=Tank.Velocity.IsNearlyZero()?FVector::ForwardVector:FVector(Tank.Velocity.X,Tank.Velocity.Y,0);
    return FTransform(FRotationMatrix::MakeFromZX(Up,Forward).ToQuat(),WorldAt(P.X,P.Y,5),FVector(TankScale));
}

FVector ASiegeGameMode::LaserContact(const FSiegeOrc& Enemy,const FVector& Origin) const {
    const FVector Center=EnemyLocation(Enemy);
    if(!IsTank(Enemy.Kind))return Center;

    const UStaticMesh* Mesh=TankBodies->GetStaticMesh();
    const FTransform Hull=TankTransform(Enemy);
    const FVector Start=Hull.InverseTransformPosition(Origin);
    const FVector HullCenter=Mesh->GetBoundingBox().GetCenter();
    const UBodySetup* Body=Mesh->GetBodySetup();
    // A steep approach can miss the turret, so also try the middle of the hull.
    for(const FVector& Aim : {Hull.InverseTransformPosition(Center),HullCenter}) {
        const FVector Ray=Aim-Start;
        const double Length=Ray.Size();
        if(Length<=UE_SMALL_NUMBER)continue;
        const FVector Direction=Ray/Length;
        double Nearest=Length;
        bool Hit=false;
        for(const auto& Triangles:Body->TriMeshGeometries) {
            Chaos::FReal HitTime;
            Chaos::FVec3 HitPosition,HitNormal;
            int32 FaceIndex;
            if(Triangles->Raycast(Start,Direction,Nearest,0,HitTime,HitPosition,HitNormal,FaceIndex)&&HitTime>=0) {
                Nearest=HitTime;
                Hit=true;
            }
        }
        if(Hit)return Hull.TransformPosition(Start+Direction*Nearest);
    }
    return Hull.TransformPosition(HullCenter);
}

void ASiegeGameMode::AddTankWreck(const FSiegeOrc& Tank) {
    const FTransform Transform=TankTransform(Tank);
    TankWrecks.Add({Transform,GameTime+TankWreckBurnSeconds,Tank.Id});
    const int32 Index=HunterWrecks->AddInstance(Transform);
    HunterWrecks->SetCustomDataValue(Index,0,1.f);
}

void ASiegeGameMode::RefreshCombatMeshes() {
    FVehicleMeshPoses Tanks, RoadWheels, Sprockets, Air, UpperRotors, LowerRotors;
    TArray<FTransform> LensGlows;
    TArray<float> TankCustomData, CopterCustomData;
    const double WheelRadii[]={HunterRoadWheels->GetStaticMesh()->GetBounds().BoxExtent.X,
        HunterSprockets->GetStaticMesh()->GetBounds().BoxExtent.X};
    bTankRenderTransformsMoved=false;
    TArray<FSiegeTankBurnSprite> Fire;
    const FVector Eye=Camera->GetComponentLocation();
    const FVector ViewForward=Camera->GetForwardVector();
    const FVector ViewRight=Camera->GetRightVector(), ViewUp=Camera->GetUpVector();
    const FQuat Billboard=FRotationMatrix::MakeFromXY(ViewRight,-ViewUp).ToQuat();
    FVector2D ViewSize(1600,900);
    if (const auto* Viewport=GetWorld()->GetGameViewport()) Viewport->GetViewportSize(ViewSize);
    if (ViewSize.X<=0 || ViewSize.Y<=0) ViewSize=FVector2D(1600,900);
    const double HalfWidth=FMath::Tan(FMath::DegreesToRadians(Camera->FieldOfView*.5));
    const double HalfHeight=HalfWidth*ViewSize.Y/ViewSize.X;
    const double WorldUnitsPerPixelAtUnitDepth=2*HalfWidth/ViewSize.X;
    const auto AddBurnAt=[&](const FTransform& Transform,const UStaticMesh* Mesh,
        const FVector (&LocalPoints)[TankBurnPointCount],int32 TankId,FVector2f Velocity,float& NextSmokeTime,float Strength) {
        FVector Points[TankBurnPointCount];
        for (int32 Index=0; Index<TankBurnPointCount; ++Index) {
            Points[Index]=Transform.TransformPosition(LocalPoints[Index]);
        }
        const FBoxSphereBounds Bounds=Mesh->GetBounds();
        const FVector LocalView=Transform.InverseTransformVectorNoScale(ViewForward).GetAbs();
        const FVector HalfExtent=Bounds.BoxExtent*Transform.GetScale3D().GetAbs();
        const double FrontDepth=FVector::DotProduct(Transform.TransformPosition(Bounds.Origin)-Eye,ViewForward)
            - FVector::DotProduct(HalfExtent,LocalView);
        AddTankBurn(TankId,Velocity,NextSmokeTime,Points,Billboard,FrontDepth,Fire,Strength);
    };
    const float MaxTankHealth=BonusTankWave?BonusTankHealth:TankMaxHealth(Wave);
    const float CopterDamageHealth=(140.f+Wave*22.f)*3.f;
    for(auto& O:Orcs)if(O.Alive&&O.Kind>0) {
        const bool bScorched=IsTank(O.Kind) && O.Health>0 && O.Health*10.f<MaxTankHealth*3.f;
        const bool bBurning=!Finished && bScorched;
        const double PreviousTravel=O.LastVehicleRenderTransform.IsSet() ? O.LastRenderedTravelDistance : O.TravelDistance;
        if(O.Kind==1) {
            const FTransform& Tank=Tanks.Current.Add_GetRef(TankTransform(O));
            const FTransform& Previous=Tanks.Previous.Add_GetRef(O.LastVehicleRenderTransform.Get(Tank));
            bTankRenderTransformsMoved |= !Previous.Equals(Tank);
            O.LastVehicleRenderTransform=Tank;
            const double Scale=Tank.GetScale3D().X;
            // The bottom of the source belt spans 63.27 model units per U wrap.
            TankCustomData.Add(float(-FMath::Fmod(O.TravelDistance/(63.27*Scale),1.)));
            TankCustomData.Add(bScorched ? 1.f-.19f*O.Health/(MaxTankHealth*.3f) : 0.f);
            FQuat Roll[2], PreviousRoll[2];
            for (int32 Type=0; Type<2; ++Type) {
                const double Radius=WheelRadii[Type]*Scale;
                Roll[Type]=FQuat(FVector::RightVector,FMath::Fmod(O.TravelDistance/Radius,2.*PI));
                PreviousRoll[Type]=FQuat(FVector::RightVector,FMath::Fmod(PreviousTravel/Radius,2.*PI));
            }
            for (int32 Axle=0; Axle<UE_ARRAY_COUNT(HunterAxles); ++Axle) {
                const bool bSprocket=Axle==0 || Axle==UE_ARRAY_COUNT(HunterAxles)-1;
                auto& Poses=bSprocket ? Sprockets : RoadWheels;
                Poses.AddPart(Tank,Previous,HunterAxles[Axle],Roll[bSprocket],PreviousRoll[bSprocket]);
            }
            const FVector ToTank=Tank.GetLocation()-Eye;
            const double Depth=FVector::DotProduct(ToTank,ViewForward);
            if (Depth>0 && FMath::Abs(FVector::DotProduct(ToTank,ViewRight))<Depth*HalfWidth+100 &&
                FMath::Abs(FVector::DotProduct(ToTank,ViewUp))<Depth*HalfHeight+100) {
                const FVector Forward=Tank.GetUnitAxis(EAxis::X);
                const double Facing=FVector::DotProduct(Forward,-ToTank.GetSafeNormal());
                if (Facing>-.08) {
                    // The lens can be smaller than one pixel at map zoom. Keep its soft glow readable
                    // at that distance and taper it as the front of the tank turns away.
                    const double Diameter=FMath::Max(7.,Depth*WorldUnitsPerPixelAtUnitDepth*6.)
                        * FMath::SmoothStep(-.08,.24,Facing);
                    for (const FVector& Offset : HeadlampOffsets) {
                        const FVector Lens=Tank.TransformPosition(Offset)+Forward*.8;
                        LensGlows.Emplace(Billboard,Lens,FVector(Diameter/100.));
                    }
                }
            }
            if (bBurning) {
                AddBurnAt(Tank,TankBodies->GetStaticMesh(),HunterBurnPoints,O.Id,O.Velocity,O.NextBurnSmokeTime,1.f);
            }
        } else if (O.Kind==2) {
            CopterCustomData.Add(0.f);
            CopterCustomData.Add(O.Health*10.f<CopterDamageHealth?1.f:0.f);
            const FTransform& Copter=Air.Current.Emplace_GetRef(FQuat::Identity,EnemyLocation(O),FVector(CopterScale));
            const FTransform& Previous=Air.Previous.Add_GetRef(O.LastVehicleRenderTransform.Get(Copter));
            O.LastVehicleRenderTransform=Copter;
            // TechFront spins each pair of coaxial blades in opposite directions at 650 degrees/s.
            const double Spin=FMath::DegreesToRadians(650.)/CopterSpeed;
            const FQuat Rotor(FVector::UpVector,FMath::Fmod(O.TravelDistance*Spin,2.*PI));
            const FQuat PreviousRotor(FVector::UpVector,FMath::Fmod(PreviousTravel*Spin,2.*PI));
            UpperRotors.AddPart(Copter,Previous,CopterRotorHubs[0],Rotor,PreviousRotor);
            LowerRotors.AddPart(Copter,Previous,CopterRotorHubs[0],Rotor.Inverse(),PreviousRotor.Inverse());
            UpperRotors.AddPart(Copter,Previous,CopterRotorHubs[1],Rotor.Inverse(),PreviousRotor.Inverse());
            LowerRotors.AddPart(Copter,Previous,CopterRotorHubs[1],Rotor,PreviousRotor);
        }
        O.LastRenderedTravelDistance=O.TravelDistance;
        if (!bBurning) O.NextBurnSmokeTime=0;
    }
    // Wrecks are appended in simulation-time order, so expired entries form a prefix.
    int32 Expired=0;
    while (Expired<TankWrecks.Num() && GameTime>=TankWrecks[Expired].ExpiresAt) ++Expired;
    if (Expired>0) {
        TArray<int32> Removed;
        Removed.Reserve(Expired);
        for (int32 Index=Expired-1; Index>=0; --Index) Removed.Add(Index);
        HunterWrecks->RemoveInstances(Removed,true);
        TankWrecks.RemoveAt(0,Expired,EAllowShrinking::No);
    }
    // Positions on the wreck's engine deck and hull roof, in mesh space.
    static const FVector WreckBurnPoints[TankBurnPointCount]={{-15,-5,17},{2,5,22},{15,-3,17}};
    bool bWreckOpacityChanged=false;
    for (int32 Index=0; Index<TankWrecks.Num(); ++Index) {
        FSiegeTankWreck& Wreck=TankWrecks[Index];
        const float Remaining=Wreck.ExpiresAt-GameTime;
        const float Opacity=FMath::SmoothStep(0.f,TankWreckFadeSeconds,Remaining);
        if (HunterWrecks->PerInstanceSMCustomData[Index]!=Opacity) {
            HunterWrecks->SetCustomDataValue(Index,0,Opacity);
            bWreckOpacityChanged=true;
        }
        const float Strength=FMath::SmoothStep(0.f,3.f,Remaining);
        AddBurnAt(Wreck.Transform,HunterWrecks->GetStaticMesh(),WreckBurnPoints,Wreck.TankId,
            FVector2f::ZeroVector,Wreck.NextSmokeTime,Strength);
    }
    if (bWreckOpacityChanged) HunterWrecks->MarkRenderInstancesDirty();
    // Keep motion history with the unit when the CPU array compacts after a death.
    Tanks.Upload(TankBodies,TankCustomData);
    RoadWheels.Upload(HunterRoadWheels);
    Sprockets.Upload(HunterSprockets);
    Air.Upload(Copters,CopterCustomData);
    UpperRotors.Upload(CopterUpperRotors);
    LowerRotors.Upload(CopterLowerRotors);
    if (TankLensGlows->GetInstanceCount()!=LensGlows.Num()) {
        TankLensGlows->ClearInstances();
        TankLensGlows->AddInstances(LensGlows,false,false,false);
    } else if (!LensGlows.IsEmpty()) {
        TankLensGlows->BatchUpdateInstancesTransforms(0,LensGlows,false,true,true);
    }
    DrawTankBurn(Billboard,Fire);
}

void ASiegeGameMode::PutTankInLane(FSiegeOrc& Tank,int32 Lane) {
    Tank.TankLane=FMath::Clamp(Lane,0,2);Tank.Position.Y=(Tank.TankLane-1)*185.f;
    for(const auto& O:Orcs)if(O.Alive&&IsTank(O.Kind)&&O.TankLane==Tank.TankLane)
        Tank.Position.X=FMath::Min(Tank.Position.X,O.Position.X-TankGap);
    Tank.Velocity=FVector2f::ZeroVector;
    Tank.LastTrailX.Reset();
    Tank.LastVehicleRenderTransform.Reset();
}

void ASiegeGameMode::StartBonusTankWave() {
    if(Alive>0||WaveRemaining>0||Finished||Stress){Notice=TEXT("Дождитесь окончания текущей волны.");NoticeTime=3;return;}
    for(int32 I=0;I<12;++I) {
        FSiegeOrc O;O.Kind=1;O.Id=++TotalSpawned;O.Health=BonusTankHealth;O.Phase=I*.71f;O.Position=FVector2f(MapEntranceX+65,0);
        PutTankInLane(O,I%3);Orcs.Add(O);++Alive;
        const int32 Instance=Crowd->AddInstance(FTransform::Identity);Crowd->SetCustomDataValue(Instance,0,O.Phase,false);
    }
    BonusTankWave=true;SetPaused(false);Notice=TEXT("Дополнительная волна: 12 танков Hunter в трёх колоннах.");NoticeTime=7;
    UpdateCrowd();Crowd->MarkRenderStateDirty();
}
