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
constexpr double DesertViewScale = 1.35;

// The midpoint and rearward offset of EngineL and EngineR on the imported mesh.
const FVector CopterOutlet(-18.43f, 0.f, 11.8f);

struct FTankTrailPose {
    FVector2f Center, Forward, Right;
};

template<typename PointType>
void AddSample(TRingBuffer<PointType>& History, const PointType& Point, int32 Budget) {
    if (History.Num() == Budget) History.PopFront();
    History.Add(Point);
}

float Visibility(const FVector& Center, const FVector& Eye,double ViewScale) {
    return 1.f - float(FMath::SmoothStep(NearDistance, FarDistance, FVector::Dist(Center, Eye)/ViewScale));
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
    const bool Airborne = Unit.Kind == 2;
    const bool FollowsRoad = !Airborne && (IsRoadConvoy()||IsDesertMission());
    if (Advance < 0.f || (!FollowsRoad && NextPosition.Y != Previous.Y)) {
        Unit.LastTrailX.Reset();
        return;
    }
    if (Advance <= 0.f || Dt <= 0.f) return;

    const float Rear = Airborne ? -CopterOutlet.X * CopterScale : TankTrailRear;
    const float Left = Previous.X - Rear;
    const float Right = NextPosition.X - Rear;
    const float Elevation=Airborne?FlightAltitude():((IsDesertMission()||IsPassMission())?Height(Left,Previous.Y):0.f);
    const FVector Origin(Left, Previous.Y, Elevation);
    const double Cutoff=FarDistance*(IsDesertMission()?DesertViewScale:1.);
    if (FVector::DistSquared(Origin, Camera->GetComponentLocation()) >= FMath::Square(Cutoff)) {
        Unit.LastTrailX.Reset();
        return;
    }

    if (Airborne) {
        // Straight, constant-speed flight lets the whole ribbon be described by
        // its emitted range and last birth time, even after the copter is gone.
        auto& Trail = AirTrails.FindOrAdd(Unit.Id, FSiegeAirTrail{Origin, Left, VehicleTrailTime, Unit.Velocity.X});
        if (!FMath::IsNearlyEqual(Trail.End.X, double(Left), .05) || Trail.End.Y != Previous.Y) Trail.StartX = Left;
        Trail.End = FVector(Right, Previous.Y, FlightAltitude() + CopterOutlet.Z * CopterScale);
        Trail.EndTime = VehicleTrailTime;
        return;
    }

    float X = Unit.LastTrailX.Get(Left);
    const float Outer = TankTrackOuter;
    const float Inner = 21.f*HunterScaleMultiplier;
    const float Across[] = {-Outer, -Inner, Inner, Outer};
    const int32 Route=GroundRouteAt(Previous.X,Previous.Y);
    const float RoadOffset = FollowsRoad ? Previous.Y - RoadCenter(Previous.X,Route) : Previous.Y;
    const auto SampleHull = [this, FollowsRoad, RoadOffset, Route](float TrackX) {
        const float HullX = TrackX + TankTrailRear;
        if (!FollowsRoad) return FTankTrailPose{{HullX, RoadOffset}, {1.f, 0.f}, {0.f, 1.f}};

        // Use the road at the sample's X so adjacent segments meet across simulation ticks.
        const FVector2f Forward = FVector2f(2.f, RoadCenter(HullX + 1.f,Route) - RoadCenter(HullX - 1.f,Route)).GetSafeNormal();
        return FTankTrailPose{{HullX, RoadCenter(HullX,Route) + RoadOffset}, Forward, {-Forward.Y, Forward.X}};
    };
    while (X + SampleSpacing <= Right) {
        const float NextX = X + SampleSpacing;
        const double Age = Dt * double((Right - NextX) / Advance);
        const double Birth = VehicleTrailTime - Age;
        const FTankTrailPose Poses[] = {SampleHull(X), SampleHull(NextX)};
        FSiegeTankTrackSegment Track;
        Track.BirthTime = Birth;
        for (int32 Row = 0; Row < UE_ARRAY_COUNT(Poses); ++Row) {
            const auto& Pose = Poses[Row];
            const FVector2f RearCenter = Pose.Center - Pose.Forward * TankTrailRear;
            for (int32 Edge = 0; Edge < UE_ARRAY_COUNT(Across); ++Edge) {
                const FVector2f Corner = RearCenter + Pose.Right * Across[Edge];
                Track.Corners[Row * FSiegeTankTrackSegment::RowSize + Edge] = WorldAt(Corner.X, Corner.Y, 1.25f);
            }
        }
        AddSample(TankTracks, Track, 3072);

        // Emit beside both treads halfway along the hull, using the original track samples for timing and variation.
        if (FMath::FloorToInt(NextX / SampleSpacing) % 2 == 0) {
            const float Strength = FMath::SmoothStep(4.f, 88.f, Advance / Dt) * FMath::Lerp(1.f, .14f, SurfaceWetness);
            const auto& Pose = Poses[1];
            for (float Side : {-1.f, 1.f}) {
                const float TrackY = Pose.Center.Y + Pose.Right.Y * Side * (Inner + Outer) * .5f;
                const float Seed = FMath::Frac(FMath::Abs(NextX * .01587f + TrackY * .03471f));
                const FVector2f DustPosition = Pose.Center + Pose.Right * (Side * Outer);
                const FVector DustOrigin = WorldAt(DustPosition.X, DustPosition.Y, 10.f);
                AddSample(TankDust, {DustOrigin, Birth, Strength, Seed}, 512);
            }
        }
        X = NextX;
    }
    Unit.LastTrailX = X;
}

void ASiegeGameMode::DrawVehicleTrails() {
    const double ViewScale=IsDesertMission()?DesertViewScale:1.;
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
        const float Strength = Visibility(Trail.End, Eye,ViewScale);
        if (Strength <= 0.f) continue;
        const double Tail = FMath::Max(Trail.StartX - Trail.End.X, (Elapsed - AirLifetime) * Trail.Speed);
        const double Release = 1. - FMath::SmoothStep(0., .19, Elapsed);
        constexpr int32 Bands = 7;
        for (int32 I = 0; I <= Bands; ++I) {
            const double Offset = Tail * (1. - double(I) / Bands);
            const double Age = (Elapsed - Offset / Trail.Speed) / AirLifetime;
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
        const float Strength = Visibility(Track.Corners[0], Eye,ViewScale);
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
        const float Strength = Puff.Strength * Visibility(Puff.Origin, Eye,ViewScale);
        if (Strength <= .002f) continue;
        const double Age = FMath::Clamp((VehicleTrailTime - Puff.BirthTime) / DustLifetime, 0., 1.);
        const double Spread = FMath::Sqrt(Age);
        const FVector Center = Puff.Origin + FVector(-24. * Spread, (Puff.Seed - .27) * 55. * Spread, 31. * Age);
        const FVector View = (Eye - Center).GetSafeNormal();
        const FVector Side = FVector::CrossProduct(FVector::UpVector, View).GetSafeNormal(UE_SMALL_NUMBER, Camera->GetRightVector());
        const FVector Up = FVector::CrossProduct(View, Side);
        const double Radius = FMath::Lerp(17., 57., Spread) * FMath::Lerp(.8, 1.2, Puff.Seed);
        const FVector Width = Side * Radius;
        const FVector Height = Up * Radius * .79;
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
