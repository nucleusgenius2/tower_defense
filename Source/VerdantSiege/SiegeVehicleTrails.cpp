#include "SiegeWorld.h"
#include "Camera/CameraComponent.h"
#include "ProceduralMeshComponent.h"

namespace {
constexpr float SampleSpacing = 12.f;
constexpr float AirLifetime = 2.45f;
constexpr float TrackLifetime = 18.f;
constexpr float DustLifetime = 1.65f;
constexpr double NearDistance = 6800.;
constexpr double FarDistance = 11500.;
constexpr float HunterRear = 62.f;

// The midpoint and rearward offset of EngineL and EngineR on the imported mesh.
const FVector CopterOutlet(-18.43f, 0.f, 11.8f);

template<typename PointType>
void AddSample(TRingBuffer<PointType>& History, const PointType& Point, int32 Budget) {
    if (History.Num() == Budget) History.PopFront();
    History.Add(Point);
}

float Visibility(const FVector& Center, const FVector& Eye) {
    return 1.f - float(FMath::SmoothStep(NearDistance, FarDistance, FVector::Dist(Center, Eye)));
}

struct FTrailGeometry {
    TArray<FVector> Vertices;
    TArray<FVector2D> UV, Settings;
    TArray<int32> Indices;

    void AddVertex(const FVector& Position, FVector2D Coordinates, double Age, double Strength) {
        Vertices.Add(Position);
        UV.Add(Coordinates);
        Settings.Emplace(Age, Strength);
    }

    void AddQuad(int32 A, int32 B, int32 C, int32 D) {
        Indices.Append({A, C, B, B, C, D});
    }

    void Upload(UProceduralMeshComponent& Mesh) const {
        const auto* Existing = Mesh.GetProcMeshSection(0);
        if (Vertices.IsEmpty()) {
            if (Existing && !Existing->ProcVertexBuffer.IsEmpty()) Mesh.ClearMeshSection(0);
        } else if (Existing && Existing->ProcVertexBuffer.Num() == Vertices.Num()) {
            Mesh.UpdateMeshSection_LinearColor(0, Vertices, {}, UV, Settings, {}, {}, {}, {});
        } else {
            Mesh.CreateMeshSection_LinearColor(0, Vertices, Indices, {}, UV, Settings, {}, {}, {}, {}, false);
        }
    }
};
}

void ASiegeGameMode::PrimeVehicleTrailMaterials() {
    FTrailGeometry Geometry;
    const FVector Origin(2400, 0, 500);
    Geometry.AddVertex(Origin, {-1., -1.}, .35, 0.);
    Geometry.AddVertex(Origin + FVector(12, 0, 0), {1., -1.}, .35, 0.);
    Geometry.AddVertex(Origin + FVector(0, 0, 12), {-1., 1.}, .35, 0.);
    Geometry.AddVertex(Origin + FVector(12, 0, 12), {1., 1.}, .35, 0.);
    Geometry.AddQuad(0, 1, 2, 3);
    for (auto* Mesh : {AirTrailMesh.Get(), TankTrackMesh.Get(), TankDustMesh.Get()}) Geometry.Upload(*Mesh);
}

void ASiegeGameMode::RecordVehicleTrail(FSiegeOrc& Unit, const FVector2f& NextPosition, float Dt) {
    const FVector2f Previous = Unit.Position;
    const float Advance = NextPosition.X - Previous.X;
    if (NextPosition.Y != Previous.Y || Advance < 0.f) {
        Unit.LastTrailX.Reset();
        return;
    }
    if (Advance <= 0.f || Dt <= 0.f) return;

    const bool Airborne = Unit.Kind == 2;
    const float Rear = Airborne ? -CopterOutlet.X * CopterScale : HunterRear;
    const float Left = Previous.X - Rear;
    const float Right = NextPosition.X - Rear;
    const FVector Origin(Left, Previous.Y, Airborne ? CopterAltitude : 0.f);
    if (FVector::DistSquared(Origin, Camera->GetComponentLocation()) >= FMath::Square(FarDistance)) {
        Unit.LastTrailX.Reset();
        return;
    }

    if (Airborne) {
        // Straight, constant-speed flight lets the whole ribbon be described by
        // its emitted range and last birth time, even after the copter is gone.
        auto& Trail = AirTrails.FindOrAdd(Unit.Id, FSiegeAirTrail{Origin, Left, VehicleTrailTime});
        if (!FMath::IsNearlyEqual(Trail.End.X, double(Left), .05) || Trail.End.Y != Previous.Y) Trail.StartX = Left;
        Trail.End = FVector(Right, Previous.Y, CopterAltitude + CopterOutlet.Z * CopterScale);
        Trail.EndTime = VehicleTrailTime;
        return;
    }

    float X = Unit.LastTrailX.Get(Left);
    const float Outer = 41.f;
    const float Inner = 21.f;
    const float Across[] = {-Outer, -Inner, Inner, Outer};
    const float DustStrength = FMath::SmoothStep(4.f, 88.f, Advance / Dt) * FMath::Lerp(1.f, .14f, SurfaceWetness);
    while (X + SampleSpacing <= Right) {
        const float NextX = X + SampleSpacing;
        const double Age = Dt * double((Right - NextX) / Advance);
        const double Birth = VehicleTrailTime - Age;
        FSiegeTankTrackSegment Track;
        Track.BirthTime = Birth;
        for (int32 Row = 0; Row < 2; ++Row) {
            const float RowX = Row == 0 ? X : NextX;
            for (int32 Edge = 0; Edge < UE_ARRAY_COUNT(Across); ++Edge)
                Track.Corners[Row * FSiegeTankTrackSegment::RowSize + Edge] = WorldAt(RowX, Previous.Y + Across[Edge], 1.25f);
        }
        AddSample(TankTracks, Track, 3072);

        // Stagger the puffs between the two track centers under the hull.
        if (DustStrength > .002f) {
            const int32 Step = FMath::FloorToInt(NextX / SampleSpacing);
            const float Side = Step % 2 == 0 ? -1.f : 1.f;
            const float Y = Previous.Y + Side * (Inner + Outer) * .5f;
            const float Seed = FRandomStream(HashCombineFast(GetTypeHash(Unit.Id), GetTypeHash(Step))).GetFraction();
            const FVector OriginAtBirth = WorldAt(NextX + HunterRear, Y, 15.f);
            const float LateralDrift = Side * FMath::Lerp(7.f, 18.f, Seed);
            AddSample(TankDust, {OriginAtBirth, Birth, DustStrength, Seed, LateralDrift}, 512);
        }
        X = NextX;
    }
    Unit.LastTrailX = X;
}

void ASiegeGameMode::DrawVehicleTrails() {
    while (!TankTracks.IsEmpty() && VehicleTrailTime - TankTracks.First().BirthTime >= TrackLifetime)
        TankTracks.PopFront();
    while (!TankDust.IsEmpty() && VehicleTrailTime - TankDust.First().BirthTime >= DustLifetime)
        TankDust.PopFront();

    const FVector Eye = Camera->GetComponentLocation();
    FTrailGeometry Air;
    for (auto It = AirTrails.CreateIterator(); It; ++It) {
        const auto& Trail = It.Value();
        const double Elapsed = VehicleTrailTime - Trail.EndTime;
        if (Elapsed >= AirLifetime) {
            It.RemoveCurrent();
            continue;
        }
        const float Strength = Visibility(Trail.End, Eye);
        if (Strength <= 0.f) continue;
        const double Tail = FMath::Max(Trail.StartX - Trail.End.X, (Elapsed - AirLifetime) * CopterSpeed);
        const double Release = 1. - FMath::SmoothStep(0., .19, Elapsed);
        constexpr int32 Bands = 7;
        for (int32 I = 0; I <= Bands; ++I) {
            const double Offset = Tail * (1. - double(I) / Bands);
            const double Age = (Elapsed - Offset / CopterSpeed) / AirLifetime;
            const FVector Center = Trail.End + FVector(Offset, 11. * Age, 17. * FMath::Square(Age));
            const FVector Side = FVector::CrossProduct(Eye - Center, FVector::ForwardVector)
                .GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
            const FVector Radius = Side * FMath::Lerp(14., 42., Age);
            const double Cap = 1. - (1. - Release) * FMath::SmoothStep(-28., 0., Offset);
            const int32 At = Air.Vertices.Num();
            Air.AddVertex(Center - Radius, {-1., 0.}, Age, Strength * Cap);
            Air.AddVertex(Center + Radius, {1., 0.}, Age, Strength * Cap);
            if (I > 0) Air.AddQuad(At - 2, At - 1, At, At + 1);
        }
    }
    Air.Upload(*AirTrailMesh);

    FTrailGeometry Tracks;
    constexpr int32 RowSize = FSiegeTankTrackSegment::RowSize;
    constexpr double Across[RowSize] = {.065, .37, .63, .935};
    for (const auto& Track : TankTracks) {
        const float Strength = Visibility(Track.Corners[0], Eye);
        if (Strength <= 0.f) continue;
        const int32 At = Tracks.Vertices.Num();
        const double Age = (VehicleTrailTime - Track.BirthTime) / TrackLifetime;
        for (int32 Corner = 0; Corner < RowSize * 2; ++Corner) {
            const FVector& Point = Track.Corners[Corner];
            Tracks.AddVertex(Point, {Point.X / 150., Across[Corner % RowSize]}, Age, Strength);
        }
        for (int32 Edge = 0; Edge < RowSize - 1; ++Edge)
            Tracks.AddQuad(At + Edge, At + Edge + 1, At + Edge + RowSize, At + Edge + RowSize + 1);
    }
    Tracks.Upload(*TankTrackMesh);

    FTrailGeometry Dust;
    for (const auto& Puff : TankDust) {
        const float Strength = Puff.Strength * Visibility(Puff.Origin, Eye);
        if (Strength <= .002f) continue;
        const double Age = FMath::Clamp((VehicleTrailTime - Puff.BirthTime) / DustLifetime, 0., 1.);
        const double Spread = 1. - FMath::Square(1. - Age);
        const FVector Center = Puff.Origin + FVector(-42. * Spread, Puff.LateralDrift * Spread, 20. * Age);
        const FVector View = (Eye - Center).GetSafeNormal();
        const FVector Along = FVector::VectorPlaneProject(FVector::ForwardVector, View)
            .GetSafeNormal(UE_SMALL_NUMBER, Camera->GetRightVector());
        const FVector AcrossView = FVector::CrossProduct(View, Along);
        const double Size = FMath::Lerp(.85, 1.15, Puff.Seed);
        const FVector Width = Along * (FMath::Lerp(28., 76., Spread) * Size);
        const FVector Height = AcrossView * (FMath::Lerp(17., 59., Spread) * Size);
        const int32 At = Dust.Vertices.Num();
        Dust.AddVertex(Center - Width - Height, {-1., -1.}, Age, Strength);
        Dust.AddVertex(Center + Width - Height, {1., -1.}, Age, Strength);
        Dust.AddVertex(Center - Width + Height, {-1., 1.}, Age, Strength);
        Dust.AddVertex(Center + Width + Height, {1., 1.}, Age, Strength);
        Dust.AddQuad(At, At + 1, At + 2, At + 3);
    }
    Dust.Upload(*TankDustMesh);
}

void ASiegeGameMode::ClearVehicleTrails() {
    AirTrails.Reset();
    TankTracks.Reset();
    TankDust.Reset();
    VehicleTrailTime = 0;
    for (auto* Mesh : {AirTrailMesh.Get(), TankTrackMesh.Get(), TankDustMesh.Get()}) Mesh->ClearAllMeshSections();
}
