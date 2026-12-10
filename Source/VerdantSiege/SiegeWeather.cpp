#include "SiegeWorld.h"
#include "Algo/BinarySearch.h"
#include "Components/AudioComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/SkyLight.h"
#include "Engine/TextureCube.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "Sound/SoundWave.h"

namespace
{
struct FRainSound
{
    const TCHAR* Asset;
    float Volume;
};

constexpr FRainSound LightRainSounds[] = {
    {TEXT("/Game/WeatherAudio/A_SC_Rain_Light_01.A_SC_Rain_Light_01"), .30f},
    {TEXT("/Game/WeatherAudio/A_SC_Rain_Light_02.A_SC_Rain_Light_02"), .18f},
    {TEXT("/Game/WeatherAudio/A_SC_Rain_Splashes_01.A_SC_Rain_Splashes_01"), .078f},
};

constexpr float DaySkyIntensity = .53f;
constexpr float RainSkyIntensity = 1.09f;
constexpr float AncientSunIntensity = 3.65f;
constexpr float AncientSkyIntensity = 2.25f;
const FLinearColor AncientSunColor(1.f,.90f,.80f);
const FLinearColor AncientSkyColor(.88f,.91f,1.f);
constexpr float RockyDesertSunIntensity = 4.006f;
constexpr float RockyDesertSunTemperature = 2877.14f;
constexpr float RockyDesertSkyIntensity = 1.55f;
const FLinearColor RockyDesertSunColor=FMath::Lerp(FLinearColor::White,
    FLinearColor::MakeFromColorTemperature(RockyDesertSunTemperature),.68f);
const FLinearColor RockyDesertSkyColor(1.f,.92f,.84f);

struct FPuddleSurface
{
    const TArray<FVector>& Vertices;
    int32 Stride;

    int32 Index(FIntPoint Point) const { return Point.Y * Stride + Point.X; }
    float Height(FIntPoint Point) const { return Vertices[Index(Point)].Z; }
};

struct FPuddleBasin
{
    TArray<FIntPoint> WetVertices;
    float Level = 0.f;
    float DrainDepth = 0.f;
};

// Match the edges and diagonal used by each pair of terrain triangles.
const FIntPoint TerrainNeighbors[] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, 1}, {1, -1}};

bool IsLocalMinimum(const FPuddleSurface& Terrain, FIntPoint Point, int32 Radius)
{
    const float Elevation = Terrain.Height(Point);
    bool bHasRise = false;
    for (FIntPoint Direction : TerrainNeighbors)
    {
        const float Neighbor = Terrain.Height(Point + Direction * Radius);
        if (Neighbor < Elevation)
            return false;
        bHasRise |= Neighbor > Elevation + .2f;
    }
    return bHasRise;
}

FPuddleBasin FloodPuddle(const FPuddleSurface& Terrain, FIntPoint Seed, FIntPoint HalfSize, float MaxDepth)
{
    struct FFrontierVertex
    {
        FIntPoint Point;
        float RequiredLevel;
    };
    const FIntPoint Min = Seed - HalfSize;
    const FIntPoint Max = Seed + HalfSize;
    const int32 Width = Max.X - Min.X + 1;
    TBitArray<> Discovered(false, Width * (Max.Y - Min.Y + 1));
    TArray<FFrontierVertex> Frontier;
    TArray<FFrontierVertex> Reachable;
    const auto LowerLevel = [](const FFrontierVertex& A, const FFrontierVertex& B)
    {
        return A.RequiredLevel < B.RequiredLevel;
    };
    auto Push = [&](FIntPoint Point, float RequiredLevel)
    {
        const int32 Index = (Point.Y - Min.Y) * Width + Point.X - Min.X;
        if (Discovered[Index])
            return;
        Discovered[Index] = true;
        Frontier.HeapPush(FFrontierVertex{Point, FMath::Max(RequiredLevel, Terrain.Height(Point))}, LowerLevel);
    };

    float Bottom = Terrain.Height(Seed);
    float Level = Bottom + MaxDepth;
    Push(Seed, Bottom);
    // Visit the lowest reachable ground first. The first path to the
    // boundary gives the spill height for this depression.
    while (!Frontier.IsEmpty())
    {
        FFrontierVertex At;
        Frontier.HeapPop(At, LowerLevel, EAllowShrinking::No);
        if (At.RequiredLevel >= Level)
            break;
        if (At.Point.X == Min.X || At.Point.X == Max.X || At.Point.Y == Min.Y || At.Point.Y == Max.Y)
        {
            Level = At.RequiredLevel - .18f;
            break;
        }

        Bottom = FMath::Min(Bottom, Terrain.Height(At.Point));
        Reachable.Add(At);
        for (FIntPoint Direction : TerrainNeighbors)
            Push(At.Point + Direction, At.RequiredLevel);
    }

    FPuddleBasin Basin;
    Basin.Level = FMath::Min(Level, Bottom + MaxDepth);
    Basin.DrainDepth = Basin.Level - Bottom + .5f;
    for (const FFrontierVertex& At : Reachable)
    {
        if (At.RequiredLevel + .05f < Basin.Level)
            Basin.WetVertices.Add(At.Point);
    }
    return Basin;
}
}

void ASiegeGameMode::SetRainyWeather(bool bRain)
{
    if (IsRainyWeather() != bRain)
        WeatherCycleElapsed = bRain ? DayWeatherSeconds : 0.0;
}

void ASiegeGameMode::CreateWeather()
{
    auto* Sun = GetWorld()->SpawnActor<ADirectionalLight>();
    WeatherSun = CastChecked<UDirectionalLightComponent>(Sun->GetLightComponent());
    WeatherSun->SetMobility(EComponentMobility::Movable);
    // Keep the sun selected for forward lighting while the artillery dust light is active.
    WeatherSun->SetForwardShadingPriority(1);
    // Keep the demo's azimuth and raise the sun above the opposite ridge to light both routes.
    Sun->SetActorRotation(IsRockyDesert()?FRotator(-33.f,-104.850f,0):IsSnowMission()?FRotator(-29.f,-52.f,0):
        IsAncientValley()?FRotator(-52.f,-58,0):FRotator(-41,-37,0));
    WeatherSun->SetIntensity(IsRockyDesert()?RockyDesertSunIntensity:IsSnowMission()?2.45f:IsAncientValley()?AncientSunIntensity:3.5f);
    const FLinearColor DaySun=IsRockyDesert()?RockyDesertSunColor:IsSnowMission()?FLinearColor(.79f,.87f,.98f):
        IsAncientValley()?AncientSunColor:FLinearColor(1.f,.96f,.87f);
    WeatherSun->SetLightColor(DaySun);
    WeatherSun->DynamicShadowDistanceMovableLight = IsDesertMission()?16000:11000;
    WeatherSun->DynamicShadowCascades = 4;
    WeatherSun->ShadowBias = .22f;
    WeatherSun->SetVolumetricScatteringIntensity(0.f);
    if(IsDesertMission()) {
        auto* Atmosphere=GetWorld()->SpawnActor<ASkyAtmosphere>();
        Atmosphere->GetComponent()->SetMieScatteringScale(.88f);
        // Let atmospheric transmittance color the sky without dimming the
        // directional light that exposes the terrain for gameplay.
        WeatherSun->SetAtmosphereSunLight(false);
        auto* SkySun=GetWorld()->SpawnActor<ADirectionalLight>();
        SkySun->SetActorRotation(Sun->GetActorRotation());
        auto* SkyLight=CastChecked<UDirectionalLightComponent>(SkySun->GetLightComponent());
        SkyLight->SetMobility(EComponentMobility::Movable);
        SkyLight->SetIntensity(6.5f);
        SkyLight->SetLightColor(IsRockyDesert()?RockyDesertSunColor:AncientSunColor);
        SkyLight->SetLightingChannels(false,false,false);
        SkyLight->SetCastShadows(false);
        SkyLight->SetAtmosphereSunLight(true);
    }

    auto* Sky = GetWorld()->SpawnActor<ASkyLight>();
    WeatherSky = Sky->GetLightComponent();
    WeatherSky->SetMobility(EComponentMobility::Movable);
    WeatherSky->SourceType = SLS_SpecifiedCubemap;
    auto* AmbientSky = LoadObject<UTextureCube>(nullptr, TEXT("/Engine/EngineResources/GrayLightTextureCube.GrayLightTextureCube"));
    auto* DaylightSky = LoadObject<UTextureCube>(nullptr, TEXT("/Engine/MapTemplates/Sky/DaylightAmbientCubemap.DaylightAmbientCubemap"));
    for (const auto* Cubemap : {AmbientSky, DaylightSky})
        check(Cubemap && Cubemap->GetSizeX() <= 2048 && Cubemap->GetSizeY() <= 2048);
    // Keep an ambient fill on the terrain while adding direction to reflections.
    WeatherSky->SetCubemapBlend(AmbientSky, DaylightSky, .35f);
    WeatherSky->SetLowerHemisphereColor(IsSnowMission()?FLinearColor(.24f,.31f,.40f):
        IsAncientValley()?FLinearColor(.29f,.22f,.17f):IsRockyDesert()?FLinearColor(.119f,.112f,.100f):FLinearColor(.060f,.057f,.052f));
    WeatherSky->SetIntensity(IsRockyDesert()?RockyDesertSkyIntensity:IsSnowMission()?1.65f:IsAncientValley()?AncientSkyIntensity:DaySkyIntensity);
    WeatherSky->SetLightColor(IsRockyDesert()?RockyDesertSkyColor:IsSnowMission()?FLinearColor(.83f,.91f,1.f):
        IsAncientValley()?AncientSkyColor:FLinearColor(.77f,.85f,1.f));
    WeatherSky->RecaptureSky();

    WeatherFog = GetWorld()->SpawnActor<AExponentialHeightFog>()->GetComponent();
    WeatherFog->SetFogDensity(IsSnowMission()?.0012f:IsDesertMission()?.0035f:.000001f);
    WeatherFog->SetFogInscatteringColor(IsSnowMission()?FLinearColor(.62f,.72f,.84f):IsAncientValley()?FLinearColor(.72f,.42f,.29f):IsDesertMission()?FLinearColor(.65f,.50f,.35f):FLinearColor(.39f,.45f,.51f));
    WeatherFog->SetFogMaxOpacity(IsAncientValley()?.30f:IsSnowMission()?.31f:.36f);
    WeatherFog->SetVolumetricFog(true);
    WeatherFog->SetVolumetricFogDistance(14000);
    WeatherFog->SetVolumetricFogScatteringDistribution(.1f);
    WeatherFog->SetVolumetricFogAlbedo(FColor(180, 180, 180));

    RainMesh = NewObject<UProceduralMeshComponent>(this);
    RainMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    RainMesh->SetCanEverAffectNavigation(false);
    RainMesh->SetCastShadow(false);
    RainMesh->SetBoundsScale(2.f); // Include the height and sideways drift from the material.
    RainMesh->SetVisibility(false);
    RainMesh->SetMaterial(0, RainMaterial);
    RainMaterial->SetScalarParameterValue(TEXT("Snowfall"),IsSnowMission()?1.f:0.f);

    constexpr int32 DropCount = 4800;
    TArray<FVector> Vertices;
    TArray<int32> Indices;
    TArray<FVector2D> Corners, DropParameters;
    Vertices.Reserve(DropCount * 4);
    Corners.Reserve(DropCount * 4);
    DropParameters.Reserve(DropCount * 4);
    Indices.Reserve(DropCount * 6);
    FRandomStream Random(79831);
    // Keep roots in world space so the fall stays in place while the camera pans.
    const FVector2D Quad[] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
    for (int32 Drop = 0; Drop < DropCount; ++Drop)
    {
        const float X = Random.FRandRange(-2600.f, 7400.f);
        const float Y = Random.FRandRange(-4000.f, 4000.f);
        const FVector Root = WorldAt(X, Y, 20.f);
        const FVector2D Parameters(Random.FRand(), Random.FRand());
        const int32 First = Vertices.Num();
        for (const FVector2D& Corner : Quad)
        {
            Vertices.Add(Root + FVector(Corner.X, Corner.Y, 0));
            Corners.Add(Corner);
            DropParameters.Add(Parameters);
        }
        Indices.Append({First, First + 2, First + 1, First + 1, First + 2, First + 3});
    }
    RainMesh->CreateMeshSection_LinearColor(0, Vertices, Indices, {}, Corners, DropParameters, {}, {}, {}, {}, false);
    RainMesh->RegisterComponent();

    for (const FRainSound& Layer : LightRainSounds)
    {
        auto* Sound = LoadObject<USoundWave>(nullptr, Layer.Asset);
        TObjectPtr<UAudioComponent>& Audio = RainAudioLayers.AddDefaulted_GetRef();
        if (!ensureMsgf(Sound, TEXT("Cannot load rain audio %s"), Layer.Asset))
            continue;
        Sound->bLooping = true;
        Audio = NewObject<UAudioComponent>(this);
        AddInstanceComponent(Audio);
        Audio->bAutoActivate = false;
        Audio->bAllowSpatialization = false;
        Audio->bStopWhenOwnerDestroyed = true;
        Audio->SetSound(Sound);
        Audio->SetVolumeMultiplier(0.f);
        Audio->RegisterComponent();
    }
}

void ASiegeGameMode::CreatePuddles(const TArray<float>& Columns,const TArray<float>& Rows,const TArray<FVector>& Surface)
{
    if(IsSnowMission())return;
    const FPuddleSurface Terrain{Surface, Columns.Num()};
    struct FSeed
    {
        FIntPoint Point;
        bool bRoad;
    };
    TArray<FSeed> Seeds;
    const int32 FirstColumn = Algo::LowerBound(Columns, -1750.f);
    const int32 LastColumn = Algo::UpperBound(Columns, 6500.f);
    const int32 FirstRow = Algo::LowerBound(Rows, -3575.f);
    const int32 LastRow = Algo::UpperBound(Rows, 3575.f);
    for (int32 Row = FirstRow; Row < LastRow; Row += 2)
    {
        for (int32 Column = FirstColumn; Column < LastColumn; Column += 2)
        {
            const FIntPoint Point(Column, Row);
            const float Elevation = Terrain.Height(Point);
            const bool bRoad = Elevation < 60.f && FMath::Abs(Rows[Row] - RoadCenter(Columns[Column])) < 210.f;
            if (!bRoad && (((Row - FirstRow) % 4) || ((Column - FirstColumn) % 4)))
                continue;
            if (!IsLocalMinimum(Terrain, Point, bRoad ? 2 : 4))
                continue;

            FIntPoint Seed = Point;
            for (int32 Y = -1; Y <= 1; ++Y)
            {
                for (int32 X = -1; X <= 1; ++X)
                {
                    const FIntPoint Neighbor = Point + FIntPoint(X, Y);
                    if (Terrain.Height(Neighbor) < Terrain.Height(Seed))
                        Seed = Neighbor;
                }
            }
            Seeds.Add({Seed, bRoad});
        }
    }
    Seeds.Sort([&](const FSeed& A, const FSeed& B) { return Terrain.Height(A.Point) < Terrain.Height(B.Point); });

    TArray<FVector> Vertices;
    TArray<int32> Indices;
    TArray<FVector2D> Depths;
    TBitArray<> Filled(false, Surface.Num());
    int32 RoadPuddles = 0, MountainPuddles = 0, OtherPuddles = 0;
    for (const FSeed& Seed : Seeds)
    {
        if (Filled[Terrain.Index(Seed.Point)])
            continue;
        const FIntPoint HalfSize = Seed.bRoad ? FIntPoint(40, 24) : FIntPoint(28, 28);
        const FPuddleBasin Basin = FloodPuddle(Terrain, Seed.Point, HalfSize, Seed.bRoad ? 6.5f : 7.5f);
        constexpr int32 MinWetVertices = 8; // Suppress depressions smaller than a few screen pixels.
        if (Basin.WetVertices.Num() < MinWetVertices
            || Basin.WetVertices.ContainsByPredicate([&](FIntPoint Point) { return Filled[Terrain.Index(Point)]; }))
            continue;

        TSet<FIntPoint> Wet;
        TSet<FIntPoint> Cells;
        for (FIntPoint Point : Basin.WetVertices)
        {
            Wet.Add(Point);
            Filled[Terrain.Index(Point)] = true;
            Cells.Add(Point);
            Cells.Add(Point + FIntPoint(-1, 0));
            Cells.Add(Point + FIntPoint(0, -1));
            Cells.Add(Point + FIntPoint(-1, -1));
        }

        TMap<FIntPoint, int32> WaterVertices;
        auto VertexAt = [&](FIntPoint Point)
        {
            int32& Index = WaterVertices.FindOrAdd(Point, INDEX_NONE);
            if (Index == INDEX_NONE)
            {
                const FVector Ground = Surface[Terrain.Index(Point)];
                Index = Vertices.Add(FVector(Ground.X, Ground.Y, Basin.Level));
                Depths.Add(FVector2D(Basin.DrainDepth, 0));
            }
            return Index;
        };
        auto CellCoverage = [&](FIntPoint A)
        {
            const FIntPoint B = A + FIntPoint(1, 0);
            const FIntPoint C = A + FIntPoint(0, 1);
            const bool bSharedEdge = Wet.Contains(B) || Wet.Contains(C);
            return (bSharedEdge || Wet.Contains(A) ? 1 : 0)
                | (bSharedEdge || Wet.Contains(A + FIntPoint(1, 1)) ? 2 : 0);
        };
        TArray<FIntPoint> OrderedCells = Cells.Array();
        OrderedCells.Sort([](FIntPoint A, FIntPoint B) { return A.Y == B.Y ? A.X < B.X : A.Y < B.Y; });
        for (int32 Cell = 0; Cell < OrderedCells.Num();)
        {
            const FIntPoint A = OrderedCells[Cell++];
            const int32 Coverage = CellCoverage(A);
            int32 EndX = A.X + 1;
            // Merge flat runs across the pool. Partial cells at the shoreline
            // keep their original terrain diagonal.
            if (Coverage == 3)
            {
                while (Cell < OrderedCells.Num() && OrderedCells[Cell] == FIntPoint(EndX, A.Y)
                    && CellCoverage(OrderedCells[Cell]) == 3)
                {
                    ++Cell;
                    ++EndX;
                }
            }
            const FIntPoint B(EndX, A.Y);
            const FIntPoint C = A + FIntPoint(0, 1);
            const FIntPoint D(EndX, A.Y + 1);
            if (Coverage & 1)
                Indices.Append({VertexAt(A), VertexAt(C), VertexAt(B)});
            if (Coverage & 2)
                Indices.Append({VertexAt(B), VertexAt(C), VertexAt(D)});
        }

        if (Seed.bRoad)
            ++RoadPuddles;
        else if (FMath::Abs(Rows[Seed.Point.Y]) > 1500.f && Basin.Level > 210.f)
            ++MountainPuddles;
        else
            ++OtherPuddles;
    }

    PuddleMesh = NewObject<UProceduralMeshComponent>(this);
    PuddleMesh->ComponentTags.Add(TEXT("PuddleWater"));
    PuddleMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    PuddleMesh->SetCanEverAffectNavigation(false);
    PuddleMesh->SetCastShadow(false);
    // Register the lowered mesh during loading so the water pass can warm up.
    PuddleMesh->SetMaterial(0, PuddleMaterial);
    PuddleMesh->CreateMeshSection_LinearColor(0, Vertices, Indices, {}, Depths, {}, {}, false);
    PuddleMesh->RegisterComponent();
    UE_LOG(LogTemp, Display, TEXT("Rain puddles: %d in road ruts, %d on higher ground, %d in other hollows (%d water triangles)."),
        RoadPuddles, MountainPuddles, OtherPuddles, Indices.Num() / 3);
}

void ASiegeGameMode::UpdateWeather(float DeltaSeconds)
{
    if(IsSnowMission()) {
        ApplyWeather(IsRainyWeather()?.68:.30,0.0);
        return;
    }
    double TransitionSeconds = DeltaSeconds;
    if (!Paused && !MenuOpen && !Finished)
    {
        WeatherCycleElapsed += DeltaSeconds;
        if (WeatherCycleElapsed >= WeatherCycleSeconds)
            WeatherCycleElapsed = FMath::Fmod(WeatherCycleElapsed, WeatherCycleSeconds);
        // A tick crossing the phase boundary only advances the new transition after that boundary.
        const double PhaseElapsed = WeatherCycleElapsed - (IsRainyWeather() ? DayWeatherSeconds : 0.0);
        TransitionSeconds = FMath::Min(TransitionSeconds, PhaseElapsed);
    }

    const bool bRain = IsRainyWeather();
    const double RainRate = bRain ? 1.0 / RainBuildUpSeconds : -.8;
    const double WetnessRate = bRain ? 1.0 / SurfaceSoakSeconds : -.32;
    ApplyWeather(FMath::Clamp(RainAmount + RainRate * TransitionSeconds, 0.0, 1.0),
        FMath::Clamp(SurfaceWetness + WetnessRate * TransitionSeconds, 0.0, 1.0));
}

void ASiegeGameMode::ApplyWeather(double NewRainAmount, double NewSurfaceWetness)
{
    if (RainAmount != NewRainAmount)
    {
        RainAmount = NewRainAmount;
        const float Overcast = FMath::SmoothStep(0.f, 1.f, static_cast<float>(RainAmount));
        WeatherSun->SetIntensity(FMath::Lerp(IsRockyDesert()?RockyDesertSunIntensity:IsSnowMission()?2.45f:
            IsAncientValley()?AncientSunIntensity:3.5f,.48f,Overcast));
        const FLinearColor DaySun=IsRockyDesert()?RockyDesertSunColor:IsSnowMission()?FLinearColor(.79f,.87f,.98f):
            IsAncientValley()?AncientSunColor:FLinearColor(1.f,.96f,.87f);
        WeatherSun->SetLightColor(FMath::Lerp(DaySun,FLinearColor(.82f,.89f,1.f),Overcast));
        WeatherSky->SetIntensity(FMath::Lerp(IsRockyDesert()?RockyDesertSkyIntensity:IsSnowMission()?1.65f:
            IsAncientValley()?AncientSkyIntensity:DaySkyIntensity,RainSkyIntensity,Overcast));
        const FLinearColor ClearSky=IsRockyDesert()?RockyDesertSkyColor:IsSnowMission()?FLinearColor(.83f,.91f,1.f):FLinearColor(.77f,.85f,1.f);
        WeatherSky->SetLightColor(FMath::Lerp(ClearSky,FLinearColor(.81f,.89f,1.f),Overcast));
        WeatherFog->SetFogDensity(FMath::Lerp(IsSnowMission()?.0012f:IsDesertMission()?.0035f:.000001f,.022f,Overcast));
        RainMaterial->SetScalarParameterValue(TEXT("RainAmount"), Overcast);
        PuddleMaterial->SetScalarParameterValue(TEXT("RainAmount"), Overcast);
        RainMesh->SetVisibility(RainAmount > 0.f);
        for (int32 Index = 0; Index < RainAudioLayers.Num(); ++Index)
        {
            if (auto* Audio = RainAudioLayers[Index].Get())
            {
                if(IsSnowMission()) {
                    if(Audio->IsPlaying())Audio->Stop();
                } else {
                    Audio->SetVolumeMultiplier(LightRainSounds[Index].Volume * Overcast);
                    if (RainAmount > 0.f && !Audio->IsPlaying())Audio->Play();
                    else if (RainAmount == 0.f && Audio->IsPlaying())Audio->Stop();
                }
            }
        }
        if (Paused || MenuOpen || Finished)
            UpdateTankHeadlights();
    }

    if (SurfaceWetness != NewSurfaceWetness)
    {
        SurfaceWetness = NewSurfaceWetness;
        const float Wetness = static_cast<float>(SurfaceWetness);
        for (auto* Material : {GroundMaterial.Get(), RockMaterial.Get(), ConcreteMaterial.Get(), CombatModelMaterials[0].Get()})
            Material->SetScalarParameterValue(TEXT("Wetness"), Wetness);
        for (const auto& Material : KronexMaterials)
            Material->SetScalarParameterValue(TEXT("Wetness"), Wetness);
        const float Fill = FMath::SmoothStep(.2f, .96f, Wetness);
        PuddleMaterial->SetScalarParameterValue(TEXT("Fill"), Fill);
        if(PuddleMesh)PuddleMesh->SetVisibility(Fill > 0.f);
    }
}
