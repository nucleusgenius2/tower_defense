#include "SiegeWorld.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundConcurrency.h"
#include "Sound/SoundWave.h"
#include "TimerManager.h"
#include <initializer_list>

namespace {
constexpr float HunterEmissionWindow = 12.f;
constexpr float HunterAlternateScale = 1.2f * 256.f / 216.f; // Tech Front enlarges the alternate and compensates for atlas padding.
constexpr float ArtilleryShockwaveRadius = 105.f;
constexpr float ArtilleryShockwaveScale = .5f;
constexpr float ArtilleryEmissionWindow = .55f;
constexpr float CopterEmissionWindow = 1.2f;

UNiagaraSystem* LoadExplosion(const TCHAR* Path) {
    auto* System = LoadObject<UNiagaraSystem>(nullptr, Path);
    ensureMsgf(System, TEXT("Cannot load the combat explosion %s"), Path);
    return System;
}

USoundWave* LoadTechFrontSound(const TCHAR* Directory, const TCHAR* Name) {
    const FString Path = FString::Printf(TEXT("/Game/TechFrontAudio/%s/%s.%s"), Directory, Name, Name);
    auto* Sound = LoadObject<USoundWave>(nullptr, *Path);
    ensureMsgf(Sound, TEXT("Cannot load the combat sound %s"), *Path);
    return Sound;
}
}

void ASiegeGameMode::LoadCombatExplosions() {
    TankExplosionRandom.GenerateNewSeed();
    TankExplosionSystems = {
        LoadExplosion(TEXT("/Game/NiagaraExplosion01/Hunter/NS_HunterDeath.NS_HunterDeath")),
        LoadExplosion(TEXT("/Game/NiagaraExplosion01/Hunter/NS_HunterDeathAlternate.NS_HunterDeathAlternate"))
    };
    ArtilleryExplosion = LoadExplosion(TEXT("/Game/NiagaraExplosion01/Niagaras/Air/NS_ArtilleryGroundImpact.NS_ArtilleryGroundImpact"));
    CopterFireball = LoadExplosion(TEXT("/Game/NiagaraExplosion01/Hunter/NS_CopterFireball.NS_CopterFireball"));
    for (const TCHAR* Name : {TEXT("destroy_unit_medium"), TEXT("destroy_unit_medium_2"), TEXT("destroy_unit_medium_3"), TEXT("destroy_unit_medium_4")}) {
        TankDeathSounds.Add(LoadTechFrontSound(TEXT("Explosions"), Name));
    }
    ArtilleryImpactSound = LoadTechFrontSound(TEXT("Explosions"), TEXT("explosion_6"));
    AirDefenseImpactSound = LoadTechFrontSound(TEXT("Explosions"), TEXT("AirDefense_Impact"));
    LaserImpactSound = LoadTechFrontSound(TEXT("Explosions"), TEXT("Laser_Impact"));
    ElectricImpactSound = LoadTechFrontSound(TEXT("Explosions"), TEXT("Electric_Impact"));
    InfantryDeathSound = LoadTechFrontSound(TEXT("Explosions"), TEXT("Infantry_Death"));
    CopterDeathSound = LoadTechFrontSound(TEXT("Explosions"), TEXT("Copter_Death"));
    ExplosionSoundAttenuation = NewObject<USoundAttenuation>(this);
    ExplosionSoundAttenuation->Attenuation.AttenuationShapeExtents = FVector(1000.f, 0.f, 0.f);
    ExplosionSoundAttenuation->Attenuation.FalloffDistance = 9500.f;
    ExplosionSoundConcurrency = NewObject<USoundConcurrency>(this);
    ExplosionSoundConcurrency->Concurrency.MaxCount = 8;
    ExplosionSoundConcurrency->Concurrency.ResolutionRule = EMaxConcurrentResolutionRule::StopQuietest;
    LoadTowerShotSounds();
#if WITH_EDITOR
    // Older Niagara assets defer compilation until used. Issue those requests
    // during the loading screen, so the first tank can explode immediately.
    CombatExplosionsCompiling();
#endif
}

#if WITH_EDITOR
bool ASiegeGameMode::CombatExplosionsCompiling() {
    bool bPending = false;
    for (UNiagaraSystem* System : {TankExplosionSystems[0].Get(), TankExplosionSystems[1].Get(),
                                  ArtilleryExplosion.Get(), CopterFireball.Get()}) {
        if (!System) continue;
        System->PollForCompilationComplete();
        bPending |= System->HasOutstandingCompilationRequests(true);
    }
    return bPending;
}
#endif

void ASiegeGameMode::SpawnTankExplosion(const FSiegeOrc& Tank) {
    const int32 Variant = TankExplosionRandom.FRand() < .4f ? 1 : 0;
    const FVector Position = WorldAt(Tank.Position.X, Tank.Position.Y, 6.f);
    SpawnCombatExplosion(TankExplosionSystems[Variant], EnemyLocation(Tank));
    PlayCombatSound(TankDeathSounds[NextTankDeathSound], Position, .85f);
    NextTankDeathSound = (NextTankDeathSound + 1) % TankDeathSounds.Num();
}

void ASiegeGameMode::SpawnCopterExplosion(FVector Position) {
    SpawnCombatExplosion(CopterFireball, Position);
    PlayCombatSound(CopterDeathSound, Position, .7f);
}

void ASiegeGameMode::SpawnArtilleryExplosion(FVector Position) {
    SpawnCombatExplosion(ArtilleryExplosion, Position);
    PlayCombatSound(ArtilleryImpactSound, Position, .85f);
}

void ASiegeGameMode::PlayCombatSound(USoundWave* Sound, FVector Position, float Volume) const {
    if (!Sound) return;
    UGameplayStatics::PlaySoundAtLocation(this, Sound, Position, FRotator::ZeroRotator, Volume,
        1.f, 0.f, ExplosionSoundAttenuation, ExplosionSoundConcurrency);
}

void ASiegeGameMode::LoadTowerShotSounds() {
    auto LoadShots = [this](int32 Kind, std::initializer_list<const TCHAR*> Names) {
        auto& Variants = TowerShotSounds.Add(Kind).Variants;
        for (const TCHAR* Name : Names) {
            if (auto* Sound = LoadTechFrontSound(TEXT("TowerShots"), Name)) {
                Variants.Add(Sound);
            }
        }
    };
    LoadShots(0, {TEXT("SMG_Shot_1"), TEXT("SMG_Shot_3"), TEXT("SMG_Shot_4"),
        TEXT("SMG_Shot_6"), TEXT("SMG_Shot_7"), TEXT("SMG_Shot_10")});
    LoadShots(1, {TEXT("Artillery_Battleship"), TEXT("Artillery_Field"), TEXT("Artillery_Stationary")});
    LoadShots(2, {TEXT("Giant_Laser")});
    LoadShots(3, {TEXT("AirDefense_1"), TEXT("AirDefense_2")});
    LoadShots(4, {TEXT("Fortress_Laser")});
    LoadShots(5, {TEXT("Siege_Laser")});
    LoadShots(6, {TEXT("Electric_Beam")});
    LoadShots(7, {TEXT("SMG_Shot_6"), TEXT("SMG_Shot_7"), TEXT("SMG_Shot_10"),
        TEXT("SMG_Shot_1"), TEXT("SMG_Shot_3"), TEXT("SMG_Shot_4")});

    TowerShotConcurrency = NewObject<USoundConcurrency>(this);
    MachineGunShotConcurrency = NewObject<USoundConcurrency>(this);
    for (auto* Concurrency : {TowerShotConcurrency.Get(), MachineGunShotConcurrency.Get()}) {
        Concurrency->Concurrency.MaxCount = 12;
        Concurrency->Concurrency.ResolutionRule = EMaxConcurrentResolutionRule::StopQuietest;
    }
}

void ASiegeGameMode::PlayTowerShot(FSiegePad& Pad, FVector Muzzle) const {
    const auto* Shots = TowerShotSounds.Find(Pad.Kind);
    if (!Shots || Shots->Variants.IsEmpty()) return;

    USoundWave* Sound = Shots->Variants[Pad.NextShotSound];
    Pad.NextShotSound = (Pad.NextShotSound + 1) % Shots->Variants.Num();
    const bool bMachineGun = Pad.Kind == 0 || Pad.Kind == 7;
    UGameplayStatics::PlaySoundAtLocation(this, Sound, Muzzle, FRotator::ZeroRotator, bMachineGun ? .45f : 1.f,
        1.f, 0.f, ExplosionSoundAttenuation, bMachineGun ? MachineGunShotConcurrency.Get() : TowerShotConcurrency.Get());
}

void ASiegeGameMode::SpawnCombatExplosion(UNiagaraSystem* System, FVector Position) {
    if (!System) return;

    float Scale = 1.f;
    if (System == TankExplosionSystems[1]) Scale = HunterAlternateScale;
    if (System == ArtilleryExplosion) Scale = ArtilleryShockwaveScale;
    UNiagaraComponent* Component = UNiagaraFunctionLibrary::SpawnSystemAtLocation(
        this, System, Position, FRotator::ZeroRotator, FVector(Scale),
        true, false, ENCPoolMethod::AutoRelease);
    if (!Component) return;

    // The refraction materials read the center and visual radius from primitive data.
    if (System == ArtilleryExplosion) {
        Component->SetCustomPrimitiveDataVector4(0, FVector4(Position.X, Position.Y, ArtilleryShockwaveRadius, 0.));
    }
    FTimerHandle& StopTimer = ActiveCombatExplosions.Add(Component);
    float EmissionWindow = HunterEmissionWindow;
    if (System == ArtilleryExplosion) EmissionWindow = ArtilleryEmissionWindow;
    if (System == CopterFireball) EmissionWindow = CopterEmissionWindow;
    GetWorldTimerManager().SetTimer(StopTimer, Component, &UNiagaraComponent::Deactivate,
        EmissionWindow / Speed, false);
    if (Paused || MenuOpen) GetWorldTimerManager().PauseTimer(StopTimer);
    Component->OnSystemFinished.AddDynamic(this, &ASiegeGameMode::OnCombatExplosionFinished);
    Component->SetCustomTimeDilation(Speed);
    Component->Activate();
    Component->SetPaused(Paused || MenuOpen);
}

void ASiegeGameMode::SetPaused(bool bPaused) {
    Paused = bPaused;
    UpdateCombatExplosionClock();
}

void ASiegeGameMode::UpdateCombatExplosionClock(float PreviousSpeed) {
    FTimerManager& Timers = GetWorldTimerManager();
    const bool bPaused = Paused || MenuOpen;
    // Applying pause or time dilation can finish a Niagara system synchronously.
    TArray<TObjectPtr<UNiagaraComponent>> Components;
    ActiveCombatExplosions.GenerateKeyArray(Components);
    for (UNiagaraComponent* Component : Components) {
        FTimerHandle* StopTimer = ActiveCombatExplosions.Find(Component);
        if (!StopTimer) continue;
        if (PreviousSpeed > 0.f) {
            const float Remaining = Timers.GetTimerRemaining(*StopTimer);
            if (Remaining > 0.f) Timers.SetTimer(*StopTimer, Component, &UNiagaraComponent::Deactivate,
                Remaining * PreviousSpeed / Speed, false);
        }
        if (bPaused) Timers.PauseTimer(*StopTimer);
        else Timers.UnPauseTimer(*StopTimer);
        Component->SetCustomTimeDilation(Speed);
        if (ActiveCombatExplosions.Contains(Component)) Component->SetPaused(bPaused);
    }
}

void ASiegeGameMode::OnCombatExplosionFinished(UNiagaraComponent* Component) {
    Component->OnSystemFinished.RemoveDynamic(this, &ASiegeGameMode::OnCombatExplosionFinished);
    if (FTimerHandle* StopTimer = ActiveCombatExplosions.Find(Component)) GetWorldTimerManager().ClearTimer(*StopTimer);
    ActiveCombatExplosions.Remove(Component);
}

void ASiegeGameMode::ClearCombatExplosions() {
    for (auto& [Component, StopTimer] : ActiveCombatExplosions) {
        Component->OnSystemFinished.RemoveDynamic(this, &ASiegeGameMode::OnCombatExplosionFinished);
        GetWorldTimerManager().ClearTimer(StopTimer);
        Component->DeactivateImmediate();
    }
    ActiveCombatExplosions.Reset();
}

void ASiegeGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason) {
    ClearCombatExplosions();
    Super::EndPlay(EndPlayReason);
}
