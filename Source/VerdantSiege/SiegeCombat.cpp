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
        {TEXT("ЛАЗЕР «ГИГАНТ»"),TEXT("Фиолетовый луч. Одна наземная цель."),1800,1.8f,155,0,260,FLinearColor(.75f,.25f,1)},
        {TEXT("ПВО EDF"),TEXT("Ракета крейсера EDF. Только воздушные цели."),1650,.85f,100,0,200,FLinearColor(1,.65f,.24f)},
        {TEXT("ЛАЗЕР «КРЕПОСТЬ»"),TEXT("Голубой луч. Одна наземная цель."),1900,2.1f,215,0,320,FLinearColor(.3f,.7f,1)},
        {TEXT("ОСАДНЫЙ ЛАЗЕР EDF"),TEXT("Красный луч командира. Удар по площади."),1750,2.4f,100,225,360,FLinearColor(1,.2f,.2f)},
        {TEXT("ЭЛЕКТРИЧЕСКАЯ"),TEXT("Электрический луч M5. Одна наземная цель."),1650,1.15f,115,0,240,FLinearColor(.25f,.65f,1)},
        {TEXT("ПУЛЕМЁТ «ТРАССЕР»"),TEXT("Новые пули. Для сравнения с Guardian II."),1500,.14f,18,0,120,FLinearColor(1,.42f,.08f)}
    };
    return Specs[FMath::Clamp(Kind,0,TowerTypes-1)];
}

namespace {
struct FCombatVertex {FVector3f Position,Normal;FVector2f UV;};
static_assert(sizeof(FCombatVertex)==32);
void LoadCombatDescription(const FString& Path,FMeshDescription& Description) {
    TArray<uint8> Bytes;
    checkf(FFileHelper::LoadFileToArray(Bytes,*Path),TEXT("Missing TechFront mesh %s"),*Path);
    check(Bytes.Num()>=12);uint32 Counts[3];FMemory::Memcpy(Counts,Bytes.GetData(),12);
    check(Counts[0]>0&&Counts[0]<1000000&&Counts[1]>0&&Counts[1]%3==0);
    check(uint64(Bytes.Num())==12+uint64(Counts[0])*32+uint64(Counts[1])*4);
    TArray<FCombatVertex> Source;Source.SetNumUninitialized(Counts[0]);
    TArray<uint32> Indices;Indices.SetNumUninitialized(Counts[1]);
    FMemory::Memcpy(Source.GetData(),Bytes.GetData()+12,Source.Num()*32);
    FMemory::Memcpy(Indices.GetData(),Bytes.GetData()+12+Source.Num()*32,Indices.Num()*4);
    FStaticMeshAttributes Attributes(Description);Attributes.Register();
    Attributes.GetVertexInstanceUVs().SetNumChannels(1);
    const FPolygonGroupID Group=Description.CreatePolygonGroup();TArray<FVertexID> Vertices;
    for(const auto& V:Source){auto ID=Description.CreateVertex();Vertices.Add(ID);Attributes.GetVertexPositions()[ID]=V.Position;}
    for(int32 I=0;I<Indices.Num();I+=3) {
        FVertexInstanceID Corners[3];
        for(int32 J=0;J<3;++J) {
            const uint32 V=Indices[I+J];check(V<Counts[0]);
            Corners[J]=Description.CreateVertexInstance(Vertices[V]);
            Attributes.GetVertexInstanceNormals()[Corners[J]]=Source[V].Normal;
            Attributes.GetVertexInstanceUVs().Set(Corners[J],0,Source[V].UV);
        }
        Description.CreatePolygon(Group,Corners);
    }
    FStaticMeshOperations::ComputeTriangleTangentsAndNormals(Description);
    FStaticMeshOperations::ComputeTangentsAndNormals(Description,EComputeNTBsFlags::Tangents|EComputeNTBsFlags::UseMikkTSpace|EComputeNTBsFlags::IgnoreDegenerateTriangles);
}
#if WITH_EDITOR
void SplitHunterDetails(const FMeshDescription& Source, TConstArrayView<FVector> Headlamps,
    FMeshDescription& Body, FMeshDescription& Front, FMeshDescription& Barrel) {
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
    TArray<FPolygonID> BodyPolygons, FrontPolygons, BarrelPolygons;
    for (FTriangleID Triangle : Source.Triangles().GetElementIDs()) {
        const auto Vertices = Source.GetTriangleVertices(Triangle);
        const auto Inside = [&](const FBox3f& Bounds) {
            return Bounds.IsInside(Positions[Vertices[0]]) && Bounds.IsInside(Positions[Vertices[1]]) &&
                Bounds.IsInside(Positions[Vertices[2]]);
        };
        const FPolygonID Polygon = Source.GetTrianglePolygon(Triangle);
        if (Inside(BarrelBounds))
            BarrelPolygons.Add(Polygon);
        else if (Algo::AnyOf(LampBounds, Inside) || Inside(ArmourBounds))
            FrontPolygons.Add(Polygon);
        else
            BodyPolygons.Add(Polygon);
    }

    FElementIDRemappings Remappings;
    Body = Source;
    Body.DeletePolygons(FrontPolygons);
    Body.DeletePolygons(BarrelPolygons);
    Body.Compact(Remappings);

    Front = Source;
    Front.DeletePolygons(BodyPolygons);
    Front.DeletePolygons(BarrelPolygons);
    Front.Compact(Remappings);

    Barrel = Source;
    Barrel.DeletePolygons(BodyPolygons);
    Barrel.DeletePolygons(FrontPolygons);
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
    TConstArrayView<FVector> Headlamps) {
    const FString Root=FPaths::ProjectContentDir()/TEXT("Art/TechFront"),Base=Root/FString(Name);
    FMeshDescription Descriptions[3];LoadCombatDescription(Base+TEXT(".mesh"),Descriptions[0]);
    TArray<uint8> Original;check(FFileHelper::LoadFileToArray(Original,*(Base+TEXT(".mesh"))));
    uint8 Digest[20];FSHA1::HashBuffer(Original.GetData(),Original.Num(),Digest);
    const bool bHunter = !Headlamps.IsEmpty();
    const FString Signature=FString(bHunter?TEXT("TechFrontLOD4:"):TEXT("TechFrontLOD1:"))+BytesToHex(Digest,20);FString Cached;
    const bool Fresh=FFileHelper::LoadFileToString(Cached,*(Base+TEXT("_LODs.hash")))&&Cached==Signature;
#if WITH_EDITOR
    FMeshDescription Body, Front, Barrel;
#endif
    for(int32 LOD=1;LOD<=2;++LOD) {
        const FString Path=Base+FString::Printf(TEXT("_LOD%d.mesh"),LOD);
        if(Fresh&&IFileManager::Get().FileExists(*Path))LoadCombatDescription(Path,Descriptions[LOD]);
        else {
#if WITH_EDITOR
            float Deviation = 0;
            if (bHunter) {
                if (Barrel.Triangles().Num() == 0)
                    SplitHunterDetails(Descriptions[0], Headlamps, Body, Front, Barrel);
                ReduceCombatMesh(Body, Descriptions[LOD], LOD==1?.25f:.065f, Deviation);
                FMeshDescription ReducedBarrel;
                float BarrelDeviation = 0;
                ReduceCombatMesh(Barrel, ReducedBarrel, LOD==1?.44f:.30f, BarrelDeviation);
                FStaticMeshOperations::AppendMeshDescription(ReducedBarrel, Descriptions[LOD], {});
                FStaticMeshOperations::AppendMeshDescription(Front, Descriptions[LOD], {});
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
    UStaticMesh::FBuildMeshDescriptionsParams Params;Params.bFastBuild=true;Params.bBuildSimpleCollision=false;Params.bCommitMeshDescription=false;
    check(Mesh->BuildFromMeshDescriptions({&Descriptions[0],&Descriptions[1],&Descriptions[2]},Params));
    Mesh->GetRenderData()->ScreenSize[0].Default=1;
    // Keep Hunter's source geometry at normal map zoom and reduce it at long range.
    Mesh->GetRenderData()->ScreenSize[1].Default=bHunter?.042f:.12f;
    Mesh->GetRenderData()->ScreenSize[2].Default=bHunter?.027f:.055f;
    return Mesh;
}
}

void ASiegeGameMode::CreateCombatMeshes() {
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
    for (int32 Index=0; Index<UE_ARRAY_COUNT(HunterBurnPoints); ++Index) {
        FVector3f Point;
        FMemory::Memcpy(&Point,BurnPoints.GetData()+Index*sizeof(Point),sizeof(Point));
        HunterBurnPoints[Index]=FVector(Point);
    }
    int32 I=0;
    for(auto* Component:{TankBodies.Get(),Copters.Get(),Missiles.Get()}) {
        const TCHAR* Names[]={TEXT("Hunter"),TEXT("Copter"),TEXT("AAMissile")};
        const auto Headlamps = I == 0 ? TConstArrayView<FVector>(HeadlampOffsets) : TConstArrayView<FVector>();
        auto* Mesh=LoadCombatMesh(this,Names[I],CombatModelMaterials[I],Headlamps);Resources.Add(Mesh);
        Component->SetStaticMesh(Mesh);Component->SetMaterial(0,CombatModelMaterials[I]);++I;
    }
    auto* WreckMesh=LoadCombatMesh(this,TEXT("HunterWreck"),HunterWrecks->GetMaterial(0),{});
    Resources.Add(WreckMesh);
    HunterWrecks->SetStaticMesh(WreckMesh);
}

FVector ASiegeGameMode::EnemyLocation(const FSiegeOrc& O) const {
    if(O.Kind==2)return FVector(O.Position.X,O.Position.Y,CopterAltitude);
    return WorldAt(O.Position.X,O.Position.Y,IsTank(O.Kind)?53:40);
}

FTransform ASiegeGameMode::TankTransform(const FSiegeOrc& Tank) const {
    const FVector2f P=Tank.Position;
    const FVector Up(Height(P.X-20,P.Y)-Height(P.X+20,P.Y),Height(P.X,P.Y-20)-Height(P.X,P.Y+20),40);
    const FVector Forward=Tank.Velocity.IsNearlyZero()?FVector::ForwardVector:FVector(Tank.Velocity.X,Tank.Velocity.Y,0);
    return FTransform(FRotationMatrix::MakeFromZX(Up,Forward).ToQuat(),WorldAt(P.X,P.Y,5),FVector(2.5));
}

void ASiegeGameMode::AddTankWreck(const FSiegeOrc& Tank) {
    const FTransform Transform=TankTransform(Tank);
    TankWrecks.Add({Transform,GameTime+TankWreckBurnSeconds,Tank.Id});
    HunterWrecks->AddInstance(Transform);
}

void ASiegeGameMode::SetHunterDetailEnabled(bool bEnabled) {
    if (TankBodies->bRenderCustomDepth != bEnabled) {
        TankBodies->SetRenderCustomDepth(bEnabled);
        Camera->AddOrUpdateBlendable(HunterDetailMaterial.Get(), bEnabled ? 1.f : 0.f);
    }
}

void ASiegeGameMode::RefreshCombatMeshes() {
    TArray<FTransform> Tanks,PreviousTanks,Air,LensGlows;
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
    for(auto& O:Orcs)if(O.Alive&&O.Kind>0) {
        const bool bBurning=!Finished && IsTank(O.Kind) && O.Health>0 && O.Health*10.f<MaxTankHealth*3.f;
        if(O.Kind==1) {
            const FTransform& Tank=Tanks.Add_GetRef(TankTransform(O));
            const FTransform& Previous=O.LastTankRenderTransform.Get(Tank);
            PreviousTanks.Add(Previous);
            bTankRenderTransformsMoved |= !Previous.Equals(Tank);
            O.LastTankRenderTransform=Tank;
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
        } else if(O.Kind==2)Air.Emplace(FQuat::Identity,EnemyLocation(O),FVector(CopterScale));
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
    for (FSiegeTankWreck& Wreck : TankWrecks) {
        const float Strength=FMath::SmoothStep(0.f,3.f,Wreck.ExpiresAt-GameTime);
        AddBurnAt(Wreck.Transform,HunterWrecks->GetStaticMesh(),WreckBurnPoints,Wreck.TankId,
            FVector2f::ZeroVector,Wreck.NextSmokeTime,Strength);
    }
    auto Upload=[](UInstancedStaticMeshComponent* C,const TArray<FTransform>& Instances){
        if(C->GetInstanceCount()==Instances.Num()) {if(!Instances.IsEmpty())C->BatchUpdateInstancesTransforms(0,Instances,false,true,true);}
        else {C->ClearInstances();C->AddInstances(Instances,false,false,false);}
    };
    // Keep motion history with the unit when the CPU array compacts after a death.
    if(TankBodies->GetInstanceCount()!=Tanks.Num()) {
        TankBodies->ClearInstances();
        TankBodies->AddInstances(Tanks,false,false,false);
    }
    if(!Tanks.IsEmpty()) {
        TankBodies->BatchUpdateInstancesTransforms(0,Tanks,PreviousTanks);
        TankBodies->MarkRenderInstancesDirty();
    }
    SetHunterDetailEnabled(bTankRenderTransformsMoved && !Paused && !MenuOpen && !Finished);
    Upload(Copters,Air);Upload(TankLensGlows,LensGlows);
    DrawTankBurn(Billboard,Fire);
}

void ASiegeGameMode::PutTankInLane(FSiegeOrc& Tank,int32 Lane) {
    Tank.TankLane=FMath::Clamp(Lane,0,2);Tank.Position.Y=(Tank.TankLane-1)*185.f;
    for(const auto& O:Orcs)if(O.Alive&&IsTank(O.Kind)&&O.TankLane==Tank.TankLane)
        Tank.Position.X=FMath::Min(Tank.Position.X,O.Position.X-TankGap);
    Tank.Velocity=FVector2f::ZeroVector;
    Tank.LastTrailX.Reset();
    Tank.LastTankRenderTransform.Reset();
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
