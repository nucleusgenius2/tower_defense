#include "SiegeWorld.h"
#include "Camera/CameraComponent.h"
#include "Components/AudioComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Math/RandomStream.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"

namespace {
constexpr float ShotInterval = 1.45f;
constexpr float BlackSunLaserTimingJitter = .012f;
constexpr float BlackSunLaserTrailScaleMultiplier = .8f;
constexpr float FireLaserMeshScale = .4f;

UNiagaraSystem* LoadFireLaserSystem(const TCHAR* Name) {
    const FString Path = FString::Printf(TEXT("/Game/CinematicFX/Niagara/%s.%s"), Name, Name);
    return LoadObject<UNiagaraSystem>(nullptr, *Path);
}
}

UStaticMeshComponent* ASiegeGameMode::CreateFireLaserCore(UStaticMesh* Mesh, UMaterialInterface* Material, FName Name) {
    auto* Core = NewObject<UStaticMeshComponent>(this, Name);
    Core->SetMobility(EComponentMobility::Movable);
    Core->SetStaticMesh(Mesh);
    Core->SetMaterial(0, Material);
    Core->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Core->SetGenerateOverlapEvents(false);
    Core->SetCastShadow(false);
    Core->SetVisibility(false);
    Core->RegisterComponent();
    return Core;
}

void ASiegeGameMode::LoadFireLaserPreview() {
    FireLaserProjectile = LoadFireLaserSystem(TEXT("NS_Projectile"));
    FireLaserSmoke = LoadFireLaserSystem(TEXT("NS_Smoke"));
    FireLaserSparks = LoadFireLaserSystem(TEXT("NS_SparksAndDebris"));
    FireLaserImpact = LoadFireLaserSystem(TEXT("NS_Explosion_03"));
    BlackSunLaserImpact = LoadFireLaserSystem(TEXT("NS_BlackSunImpact"));
    BlackSunOverheadBeam = LoadObject<UNiagaraSystem>(nullptr,
        TEXT("/Game/BeamPack/Niagara/LaserBeam/NS_Laser_Beam6_Continuous.NS_Laser_Beam6_Continuous"));
    BlackSunOverheadHit = LoadObject<UNiagaraSystem>(nullptr,
        TEXT("/Game/BeamPack/Niagara/HitPoint/NS_Beam_Hit1.NS_Beam_Hit1"));
    BlackSunBeamParameters = LoadObject<UMaterialParameterCollection>(nullptr,
        TEXT("/Game/BeamPack/Materials/MPC_BlackSunBeam.MPC_BlackSunBeam"));
    FireLaserShockwave = LoadFireLaserSystem(TEXT("NS_Shockwave_03"));
    auto* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/CinematicFX/Meshes/S_Projectile.S_Projectile"));
    auto* Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/CinematicFX/Material/M_Projectile.M_Projectile"));
    BlackSunLaserCoreMaterial = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/CinematicFX/Material/M_BlackSunProjectile.M_BlackSunProjectile"));
    if (!ensureMsgf(Mesh && Material && FireLaserProjectile && FireLaserSmoke && FireLaserSparks &&
        FireLaserImpact && FireLaserShockwave,
        TEXT("Cinematic Fire Laser preview assets failed to load"))) return;
    ensureMsgf(BlackSunLaserImpact && BlackSunLaserCoreMaterial,
        TEXT("The Black Sun projectile material or compact explosion failed to load"));
    ensureMsgf(BlackSunOverheadBeam && BlackSunOverheadHit && BlackSunBeamParameters,
        TEXT("The Black Sun overhead beam and hit assets failed to load"));
    FireLaserCore = CreateFireLaserCore(Mesh, Material, TEXT("FireLaserPreviewCore"));

#if WITH_EDITOR
    // Prime the mesh, sprites and ribbons behind the loading screen.
    const FVector WarmupPosition = WorldAt(TerrainCenterX, 0.f, 120.f);
    FireLaserCore->SetWorldTransform(FTransform(FRotator::ZeroRotator, WarmupPosition, FVector(FireLaserMeshScale * FireLaserEffectScale)));
    FireLaserCore->SetVisibility(true);
    for (auto* System : {FireLaserProjectile.Get(), FireLaserSmoke.Get(), FireLaserSparks.Get(),
                         FireLaserImpact.Get(), FireLaserShockwave.Get()})
        SpawnFireLaserEffect(System, WarmupPosition, FRotator::ZeroRotator, FireLaserEffectScale, .5f);
    if (BlackSunLaserImpact)
        SpawnFireLaserEffect(BlackSunLaserImpact, WarmupPosition, FRotator::ZeroRotator,
            BlackSunLaserEffectScale * BlackSunLaserParticleScaleMultiplier * FireLaserImpactScaleMultiplier, .5f);
#endif
}

bool ASiegeGameMode::CanPreviewFireLaser() const {
    return FireLaserCore && Camera && FireLaserAge < 0.f && !Paused && !MenuOpen && !Finished;
}

UNiagaraComponent* ASiegeGameMode::SpawnFireLaserEffect(UNiagaraSystem* System, const FVector& Position,
    const FRotator& Rotation, float Scale, float EmissionWindow, bool bViolet) {
    auto* Component = UNiagaraFunctionLibrary::SpawnSystemAtLocation(
        this, System, Position, Rotation, FVector::OneVector, true, false, ENCPoolMethod::AutoRelease);
    if (Component) {
        if (System == FireLaserProjectile)
            Component->SetEmitterEnable(TEXT("Light"), !bViolet);
        if (System == FireLaserImpact)
            Component->SetEmitterEnable(TEXT("Light"), true);
        if (System == FireLaserProjectile)
            Component->SetEmitterEnable(TEXT("Fuel"), true);
        if (System == FireLaserImpact)
            Component->SetEmitterEnable(TEXT("Fuel001"), true);
        if (System == BlackSunLaserImpact) {
            Component->SetEmitterEnable(TEXT("Light"), false);
            Component->SetEmitterEnable(TEXT("Fuel001"), false);
        }
        if (System == BlackSunLaserImpact || System == FireLaserSparks || System == FireLaserShockwave ||
            System == FireLaserProjectile) {
            Component->SetCustomPrimitiveDataFloat(SunContactTintDataIndex, bViolet ? 1.f : 0.f);
        }
        Component->SetVariableFloat(TEXT("User.Scaler"), Scale);
        ActivateCombatExplosion(Component, EmissionWindow, 1.f);
    }
    return Component;
}

ASiegeGameMode::FFireLaserShot ASiegeGameMode::LaunchFireLaserShot(const FVector& Start, const FVector& End,
    const FVector& Impact, float LaunchAge, float Scale, float TrailScaleMultiplier, bool bViolet) {
    const FRotator Heading = (End - Start).Rotation();
    return {Start, End, Impact, Heading, LaunchAge, Scale,
        SpawnFireLaserEffect(FireLaserProjectile, Start, Heading, Scale * TrailScaleMultiplier, ShotInterval, bViolet)};
}

bool ASiegeGameMode::AdvanceFireLaserShot(FFireLaserShot& Shot, float Age, bool bCompactImpact) {
    if (auto* Trail = Shot.Trail.Get()) Trail->SetWorldLocation(Shot.PositionAt(Age));
    if (Age < Shot.LaunchAge + FireLaserFlightDuration) return true;

    if (auto* Trail = Shot.Trail.Get()) {
        if (bCompactImpact) Trail->SetCustomPrimitiveDataFloat(SunContactTintDataIndex, 0.f);
        Trail->Deactivate();
    }
    Shot.Trail.Reset();
    SpawnFireLaserImpact(Shot, bCompactImpact);
    return false;
}

void ASiegeGameMode::SpawnFireLaserImpact(const FFireLaserShot& Shot, bool bCompactImpact) {
    if (bCompactImpact) {
        const bool bGround = Shot.GroundRay != INDEX_NONE;
        const float ImpactScale = Shot.Scale * BlackSunLaserParticleScaleMultiplier;
        const float Height = bGround ? 50.f * ImpactScale : 0.f;
        const float Scale = ImpactScale * (bGround ? FireLaserImpactScaleMultiplier : BlackSunAirImpactScaleMultiplier);
        SpawnFireLaserEffect(BlackSunLaserImpact, Shot.Impact + FVector(0, 0, Height),
            FRotator::ZeroRotator, Scale, bGround ? .78f : .55f);
        if (BlackSunLaserAge >= 0.f)
            PlayBlackSunPreviewExplosion(BlackSunFinalExplosionSound, Shot.Impact, .88f);
        if (bGround && Shot.GroundRay % 3 == 0) {
            SpawnFireLaserEffect(FireLaserShockwave, Shot.Impact, FRotator::ZeroRotator, ImpactScale, .85f);
            SpawnFireLaserEffect(FireLaserSparks, Shot.Impact, FRotator::ZeroRotator, ImpactScale, .85f);
        }
        if (bGround && Shot.GroundRay % 8 == 0)
            SpawnFireLaserEffect(FireLaserSmoke, Shot.Impact, FRotator::ZeroRotator, ImpactScale, 1.f);
        return;
    }
    const FVector Core = Shot.Impact + FVector(0, 0, 50.f * Shot.Scale);
    SpawnFireLaserEffect(FireLaserImpact, Core, FRotator::ZeroRotator, Shot.Scale * FireLaserImpactScaleMultiplier, 1.8f);
    SpawnFireLaserEffect(FireLaserShockwave, Shot.Impact, FRotator::ZeroRotator, Shot.Scale, 1.2f);
    SpawnFireLaserEffect(FireLaserSparks, Shot.Impact, FRotator::ZeroRotator, Shot.Scale, 1.2f);
    SpawnFireLaserEffect(FireLaserSmoke, Shot.Impact, FRotator::ZeroRotator, Shot.Scale, 1.5f);
}

void ASiegeGameMode::DrawFireLaserShot(UStaticMeshComponent& Core, const FFireLaserShot& Shot, float Age) {
    Core.SetWorldTransform(FTransform(Shot.Heading, Shot.PositionAt(Age), FVector(FireLaserMeshScale * Shot.Scale)));
    Core.SetVisibility(true);
}

void ASiegeGameMode::PreviewFireLaser() {
    if (!CanPreviewFireLaser()) return;

    const FVector Target = WorldAt(TerrainCenterX, 0.f, 35.f);
    const FVector StartXY = Target - Camera->GetRightVector().GetSafeNormal2D() * 1520.;
    const FVector Start = WorldAt(StartXY.X, StartXY.Y, 510.f);
    const FVector Impact = Target - FVector(0, 0, 25.f);
    FireLaserAge = 0.f;
    FireLaserShot = LaunchFireLaserShot(Start, Target, Impact, FireLaserAge, FireLaserEffectScale);
    DrawFireLaserShot(*FireLaserCore, FireLaserShot, FireLaserAge);
}

void ASiegeGameMode::UpdateFireLaserPreview(float Dt) {
    if (FireLaserAge < 0.f) return;

    const float PreviousAge = FireLaserAge;
    FireLaserAge += Dt;
    if (PreviousAge < FireLaserFlightDuration) {
        if (AdvanceFireLaserShot(FireLaserShot, FireLaserAge))
            DrawFireLaserShot(*FireLaserCore, FireLaserShot, FireLaserAge);
        else
            FireLaserCore->SetVisibility(false);
    }
    if (FireLaserAge >= ShotInterval) FireLaserAge = -1.f;
}

void ASiegeGameMode::ClearFireLaserPreview() {
    if (FireLaserCore) FireLaserCore->SetVisibility(false);
    FireLaserShot.Trail.Reset();
    FireLaserAge = -1.f;
    for (const auto& Core : BlackSunLaserCores) Core->SetVisibility(false);
    BlackSunLaserShots.Reset();
    BlackSunLaserAge = -1.f;
    ClearBlackSunOverheadBeams();
}

bool ASiegeGameMode::CanPreviewBlackSunLaser() const {
    return FireLaserCore && BlackSunLaserCoreMaterial && BlackSunLaserImpact &&
        BlackSunOverheadBeam && BlackSunOverheadHit && BlackSunBeamParameters && StrikeVisuals && Camera &&
        BlackSunLaserAge < 0.f && !Paused && !MenuOpen && !Finished;
}

void ASiegeGameMode::PreviewBlackSunLaser() {
    if (!CanPreviewBlackSunLaser()) return;

    const FVector2D Center(CameraFocus);
    BlackSunLaserArea = {ESiegeAbility::BlackSun, Center, float(GetWorld()->GetRealTimeSeconds()), 0, true};
    BlackSunLaserArea.bExpandedSun = true;
    BlackSunNextAirRay = BlackSunNextGroundRay = 0;
    BlackSunNextOverheadSound = 0;
    BlackSunLaserAge = 0.f;
}

void ASiegeGameMode::ClearBlackSunOverheadBeams() {
    if (BlackSunOverheadAudio) {
        BlackSunOverheadAudio->Stop();
        BlackSunOverheadAudio->DestroyComponent();
        BlackSunOverheadAudio = nullptr;
    }
    for (auto* Components : {&BlackSunOverheadBeams, &BlackSunOverheadHits}) {
        for (const auto& Component : *Components) {
            Component->SetVisibility(false);
            Component->DeactivateImmediate();
            Component->DestroyComponent();
        }
        Components->Reset();
    }
}

void ASiegeGameMode::DrawBlackSunOverheadBeams() {
    using namespace SiegeStrike;
    if (BlackSunLaserAge < 0.f || BlackSunLaserAge >= SunCharge || Finished) {
        ClearBlackSunOverheadBeams();
        return;
    }

    const FVector2D Center = BlackSunLaserArea.Center;
    const double SkyZ = WorldAt(Center.X, Center.Y, 15.f).Z + SunBeamSkyHeight;
    const float Charge = BlackSunLaserAge / SunCharge;
    auto* Parameters = GetWorld()->GetParameterCollectionInstance(BlackSunBeamParameters);
    for (int32 Index = 0; Index < SunBeamCount; ++Index) {
        float Opacity;
        const FVector2D XY = SunBeamContact(Center, Charge, Index, Opacity);
        // All six contacts share the same fade as their common spiral radius closes.
        if (Index == 0) {
            const float CoreOpacity = Opacity * FMath::SmoothStep(.22f, .58f, Opacity);
            Parameters->SetScalarParameterValue(TEXT("BeamOpacity"), CoreOpacity);
        }
        if (Opacity <= .003f) {
            ClearBlackSunOverheadBeams();
            return;
        }
        const FVector Source(XY.X, XY.Y, SkyZ);
        const FVector Surface = WorldAt(XY.X, XY.Y);
        if (Index == 0) UpdateBlackSunOverheadAudio(Surface, Opacity);
        const FVector Axis = Surface - FVector(0, 0, BlackSunBeamGroundDepth) - Source;
        const double Length = Axis.Size();
        const FRotator Rotation = FRotationMatrix::MakeFromZ(Axis).Rotator();
        // Niagara samples the mesh length at spawn. The component scale keeps the live tip on the terrain.
        constexpr double BeamMeshLength = 13.377907;
        const bool bNewBeam = Index == BlackSunOverheadBeams.Num();
        if (bNewBeam) {
            auto* Beam = BlackSunOverheadBeams.Add_GetRef(NewObject<UNiagaraComponent>(this)).Get();
            Beam->SetAsset(BlackSunOverheadBeam);
            Beam->SetAutoActivate(false);
            Beam->SetForceSolo(true);
            Beam->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);
            Beam->SetLockDesiredAgeDeltaTimeToSeekDelta(false);
            Beam->SetCanRenderWhileSeeking(true);
            Beam->SetVariableFloat(TEXT("User.Z_Mesh Scale"), SunBeamSkyHeight / BeamMeshLength);
            Beam->SetSystemFixedBounds(FBox(FVector(-256.), FVector(256., 256., SunBeamSkyHeight + 256.)));

            auto* Hit = BlackSunOverheadHits.Add_GetRef(NewObject<UNiagaraComponent>(this)).Get();
            Hit->SetAsset(BlackSunOverheadHit);
            Hit->SetAutoActivate(false);
            Hit->SetForceSolo(true);
            Hit->SetEmitterEnable(TEXT("refr"), false);
            Hit->SetCustomPrimitiveDataFloat(SunContactTintDataIndex, 1.f);
        }
        auto* Beam = BlackSunOverheadBeams[Index].Get();
        auto* Hit = BlackSunOverheadHits[Index].Get();
        Beam->SetWorldTransform(FTransform(Rotation, Source, FVector(1., 1., Length / SunBeamSkyHeight)));
        Beam->SetDesiredAge(BlackSunLaserAge);

        constexpr float NormalSample = 16.f;
        const FVector GroundNormal(Height(XY.X - NormalSample, XY.Y) - Height(XY.X + NormalSample, XY.Y),
            Height(XY.X, XY.Y - NormalSample) - Height(XY.X, XY.Y + NormalSample), 2.f * NormalSample);
        Hit->SetWorldLocationAndRotation(Surface, FRotationMatrix::MakeFromZ(GroundNormal).Rotator());
        Hit->SetCustomTimeDilation(Speed);
        if (bNewBeam) {
            Beam->RegisterComponent();
            Beam->Activate(true);
            Hit->RegisterComponent();
            Hit->Activate(true);
        }
        const bool bPaused = Paused || MenuOpen || Finished;
        Beam->SetPaused(bPaused);
        Hit->SetPaused(bPaused);
    }
}

void ASiegeGameMode::LaunchBlackSunLaser(const FVector& Origin, const FVector& Target,
    float LaunchAge, int32 GroundRay) {
    const FVector Offset = Target - Origin;
    const double RayLength = Offset.Size();
    if (RayLength <= UE_SMALL_NUMBER) return;
    const bool bAirborne = GroundRay == INDEX_NONE;
    const float CoreRadius = SiegeStrike::SunCoreRadius(1.f);
    const FVector Start = Origin + Offset * FMath::Min((bAirborne ? .80f : 1.f) * CoreRadius / RayLength, .85);
    const FVector End = Target + FVector(0, 0, bAirborne ? 0.f : 25.f * BlackSunLaserEffectScale / FireLaserEffectScale);
    auto& Shot = BlackSunLaserShots.Add_GetRef(LaunchFireLaserShot(Start, End, Target, LaunchAge,
        BlackSunLaserEffectScale, BlackSunLaserTrailScaleMultiplier, true));
    Shot.GroundRay = GroundRay;
}

void ASiegeGameMode::UpdateBlackSunLaserPreview(float Dt) {
    using namespace SiegeStrike;
    if (BlackSunLaserAge < 0.f) return;

    BlackSunLaserAge += Dt;
    const float Age = BlackSunLaserAge;
    SpawnSunBeamBursts(BlackSunLaserArea, Age, true);
    const FVector2D Center = BlackSunLaserArea.Center;
    const FVector Orb = WorldAt(Center.X, Center.Y, BlackSunLaserCoreHeight);
    const double Phase = FMath::Sin(Center.X * .012 + Center.Y * .019) * UE_PI;
    const uint32 PreviewSeed = GetTypeHash(BlackSunLaserArea.StartedAt);
    for (int32 Shot = BlackSunNextAirRay + BlackSunNextGroundRay; Shot < BlackSunLaserRayCount; ++Shot) {
        // Recreate this shot's variation when the current frame hasn't reached its launch time.
        FRandomStream Variation(int32(HashCombineFast(PreviewSeed, uint32(Shot))));
        const float Jitter = Variation.FRandRange(-BlackSunLaserTimingJitter, BlackSunLaserTimingJitter);
        const float TimeOffset = Shot > 0 && Shot < BlackSunLaserRayCount-1 ? Jitter : 0.f;
        const float Launch = SunImpact + Shot * BlackSunLaserLaunchInterval + TimeOffset;
        if (Age < Launch) break;

        // Stagger the two sets and vary each direction within its sector.
        const int32 AirShotsScheduled = FMath::DivideAndRoundUp((Shot+1) * BlackSunLaserAirRayCount, BlackSunLaserRayCount);
        const double SectorOffset = Variation.FRandRange(-.22f, .22f);
        if (BlackSunNextAirRay < AirShotsScheduled) {
            const int32 Ray = BlackSunNextAirRay++;
            const int32 Sector = (Ray * 5) % BlackSunLaserAirRayCount;
            const double Angle = Phase + UE_TWO_PI * (Sector + SectorOffset) / BlackSunLaserAirRayCount;
            const double Elevation = FMath::Lerp(.16, .86, Ray / double(BlackSunLaserAirRayCount-1))
                + Variation.FRandRange(-.035f, .035f);
            const double Horizontal = FMath::Sqrt(1. - Elevation * Elevation);
            const FVector Direction(FMath::Cos(Angle) * Horizontal, FMath::Sin(Angle) * Horizontal, Elevation);
            // Keep the airborne endpoint inside the usual view so its final burst is visible.
            const double RayLength = SunOriginalRadius * Variation.FRandRange(1.55f, 1.85f);
            LaunchBlackSunLaser(Orb, Orb + Direction * RayLength, Launch, INDEX_NONE);
        } else {
            const int32 Ray = BlackSunNextGroundRay++;
            const int32 Sector = (Ray * 9) % BlackSunLaserGroundRayCount;
            const double Angle = Phase + UE_TWO_PI * (Sector + .5 + SectorOffset) / BlackSunLaserGroundRayCount;
            const double Fraction = Ray / double(BlackSunLaserGroundRayCount-1);
            const double RadialOffset = Variation.FRandRange(-.033f, .033f) * 4. * Fraction * (1. - Fraction);
            const double Radius = FMath::Sqrt(FMath::Lerp(.077 * FMath::Square(double(SunOriginalRadius)),
                FMath::Square(double(SunRadius)), Fraction + RadialOffset));
            const FVector2D Target = Center + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius;
            LaunchBlackSunLaser(Orb, SunRayContact(Orb, Target), Launch, Ray);
        }
    }
    for (int32 Index = BlackSunLaserShots.Num()-1; Index >= 0; --Index) {
        auto& Shot = BlackSunLaserShots[Index];
        if (!AdvanceFireLaserShot(Shot, Age, true)) {
            if (Shot.GroundRay == 0)
                SpawnGroundCrater(WorldAt(Center.X, Center.Y, 12.f), SunCraterRadius);
            BlackSunLaserShots.RemoveAtSwap(Index, EAllowShrinking::No);
        }
    }
    if (!Finished && BlackSunLaserArea.ImpactsDone == 0 && BlackSunLaserShots.IsEmpty() &&
        BlackSunNextAirRay + BlackSunNextGroundRay == BlackSunLaserRayCount) {
        ApplySunBlastDamage(BlackSunLaserArea, Center, SunRadius, 1.f);
        ++BlackSunLaserArea.ImpactsDone;
    }
    if (Age >= SunImpact + BlackSunLaserDarkenEnd + SunHold + SunFade) BlackSunLaserAge = -1.f;
}

void ASiegeGameMode::DrawBlackSunLaserCores() {
    while (BlackSunLaserCores.Num() < BlackSunLaserShots.Num())
        BlackSunLaserCores.Add(CreateFireLaserCore(FireLaserCore->GetStaticMesh(), BlackSunLaserCoreMaterial, NAME_None));

    for (int32 Index = 0; Index < BlackSunLaserCores.Num(); ++Index) {
        auto& Core = *BlackSunLaserCores[Index];
        if (BlackSunLaserShots.IsValidIndex(Index))
            DrawFireLaserShot(Core, BlackSunLaserShots[Index], BlackSunLaserAge);
        else
            Core.SetVisibility(false);
    }
}

