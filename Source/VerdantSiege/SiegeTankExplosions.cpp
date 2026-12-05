#include "SiegeWorld.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/HeterogeneousVolumeComponent.h"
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
constexpr float ArtilleryRefractionRadius = 105.f;
constexpr float ArtilleryExplosionScale = .5f;
const FVector ArtilleryGroundWaveScale(.11, .11, .05);
constexpr float ArtilleryEmissionWindow = .55f;
constexpr float ArtilleryImpactLifetime = .66f;
constexpr float HellcoreWaveLifetime = 18.f / 1.25f / 30.f;
constexpr float ArtilleryDustScale = .43f;
constexpr float VeteranArtilleryDustScale = .33f;
constexpr float CopterExplosionScale = .17f;
constexpr float CopterMissileImpactScale = .075f;
constexpr float CopterBurstDuration = .68f;
constexpr float CopterMissileBurstDuration = .46f;
constexpr float CopterExplosionPlaybackRate = 3.f;
constexpr float CopterMissilePlaybackRate = 4.f;
constexpr float ElectricImpactScale = .22f; // Scales emitter positions. Sprite sizes are authored in the impact assets.
constexpr float ElectricImpactEmissionWindow = .24f;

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
    CopterExplosionRandom.GenerateNewSeed();
    TankExplosionSystems = {
        LoadExplosion(TEXT("/Game/NiagaraExplosion01/Hunter/NS_HunterDeath.NS_HunterDeath")),
        LoadExplosion(TEXT("/Game/NiagaraExplosion01/Hunter/NS_HunterDeathAlternate.NS_HunterDeathAlternate"))
    };
    ArtilleryExplosion = LoadExplosion(TEXT("/Game/NiagaraExplosion01/Niagaras/Air/NS_ArtilleryAmberImpact.NS_ArtilleryAmberImpact"));
    ArtilleryGroundWave = LoadExplosion(TEXT("/Game/NiagaraExplosion01/Niagaras/Ground/NS_ArtilleryGroundWave.NS_ArtilleryGroundWave"));
    VeteranArtilleryExplosion = LoadExplosion(TEXT("/Game/NiagaraExplosion01/Niagaras/Air/NS_ArtilleryVeteranImpact.NS_ArtilleryVeteranImpact"));
    ArtilleryDustClass = LoadClass<AActor>(nullptr,
        TEXT("/Game/DustExplosionsVDB/Blueprints/BP_DustExplosion01.BP_DustExplosion01_C"));
    if (ensureMsgf(ArtilleryDustClass, TEXT("Cannot load the artillery impact dust Blueprint"))) {
        // Use the archive's white directional light for the dust's lighting channel.
        ArtilleryDustLight = NewObject<UDirectionalLightComponent>(this);
        ArtilleryDustLight->SetMobility(EComponentMobility::Movable);
        ArtilleryDustLight->SetWorldRotation(FRotator(-49.5171, -10.3086, 112.3607));
        ArtilleryDustLight->SetIntensity(6.f);
        ArtilleryDustLight->SetLightingChannels(false, true, false);
        ArtilleryDustLight->SetVolumetricScatteringIntensity(1.f);
        ArtilleryDustLight->SetCastVolumetricShadow(true);
        ArtilleryDustLight->SetVisibility(false);
        ArtilleryDustLight->RegisterComponent();
    }
    CopterFireball = LoadExplosion(TEXT("/Game/NiagaraExplosion01/Niagaras/Air/NS_CopterAirBurstNoRefraction.NS_CopterAirBurstNoRefraction"));
    CopterFireballAlternate = LoadExplosion(TEXT("/Game/NiagaraExplosion01/Niagaras/Air/NS_CopterAirBurstAlternateNoRefraction.NS_CopterAirBurstAlternateNoRefraction"));
    CopterMissileFireball = LoadExplosion(TEXT("/Game/NiagaraExplosion01/Niagaras/Air/NS_CopterMissileBurstNoRefraction.NS_CopterMissileBurstNoRefraction"));
    ElectricImpactBlue = LoadExplosion(TEXT("/Game/NiagaraExplosion01/Niagaras/Air/NS_ElectricImpactBlue.NS_ElectricImpactBlue"));
    ElectricImpactOrange = LoadExplosion(TEXT("/Game/NiagaraExplosion01/Niagaras/Air/NS_ElectricImpactOrange.NS_ElectricImpactOrange"));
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
                                  ArtilleryExplosion.Get(), ArtilleryGroundWave.Get(), VeteranArtilleryExplosion.Get(),
                                  CopterFireball.Get(), CopterFireballAlternate.Get(),
                                  CopterMissileFireball.Get(), ElectricImpactBlue.Get(), ElectricImpactOrange.Get()}) {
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
    const bool bAlternate = CopterExplosionRandom.FRand() < .4f;
    SpawnCombatExplosion(bAlternate ? CopterFireballAlternate.Get() : CopterFireball.Get(), Position);
    PlayCombatSound(CopterDeathSound, Position, .7f);
}

void ASiegeGameMode::SpawnCopterMissileImpact(FVector Position) {
    SpawnCombatExplosion(CopterMissileFireball, Position);
}

void ASiegeGameMode::SpawnElectricImpact(FVector Position, bool bVeteran) {
    SpawnCombatExplosion(bVeteran ? ElectricImpactOrange.Get() : ElectricImpactBlue.Get(), Position);
    PlayCombatSound(ElectricImpactSound, Position, .75f);
}

void ASiegeGameMode::SpawnArtilleryExplosion(FVector Position, bool bVeteran, float WaveAge) {
    SpawnCombatExplosion(bVeteran ? VeteranArtilleryExplosion.Get() : ArtilleryExplosion.Get(), Position);
    if (!bVeteran) SpawnCombatExplosion(ArtilleryGroundWave, WorldAt(Position.X, Position.Y, 6.f));
    SpawnArtilleryDust(Position, WaveAge, bVeteran);
    PlayCombatSound(ArtilleryImpactSound, Position, .85f);
    const float WaveLifetime = bVeteran ? HellcoreWaveLifetime : ArtilleryImpactLifetime;
    if (WaveAge < WaveLifetime) {
        auto& Pressure = Effects.Add_GetRef({Position, Position, WaveLifetime - WaveAge, WaveLifetime,
            FSiegeEffect::ArtilleryWave, 0, 0, TowerSpec(1).Splash});
        Pressure.VeteranArtillery = bVeteran;
    }
}

void ASiegeGameMode::SpawnArtilleryDust(FVector Position, float Age, bool bVeteran) {
    if (!ArtilleryDustClass) return;
    const FVector Ground = WorldAt(Position.X, Position.Y, 0.f);
    AActor* Burst = GetWorld()->SpawnActor<AActor>(ArtilleryDustClass, Ground, FRotator::ZeroRotator);
    if (!Burst) return;
    UHeterogeneousVolumeComponent* Dust = Burst->FindComponentByClass<UHeterogeneousVolumeComponent>();
    if (!ensure(Dust) || Age * Dust->FrameRate >= Dust->EndFrame + 1.f) {
        Burst->Destroy();
        return;
    }
    // Keep the original component synchronized with the game's pause and speed controls.
    Dust->SetPlaying(false);
    Dust->SetFrame(FMath::FloorToFloat(Age * Dust->FrameRate));
    const FTransform Authored = Dust->GetRelativeTransform();
    const float Scale = bVeteran ? VeteranArtilleryDustScale : ArtilleryDustScale;
    Dust->SetWorldTransform(FTransform(Authored.GetRotation(), Ground + Authored.GetLocation() * Scale,
        Authored.GetScale3D() * Scale));
    Dust->SetLightingChannels(false, true, false);
    if (ActiveArtilleryDust.IsEmpty()) ArtilleryDustLight->SetVisibility(true);
    ActiveArtilleryDust.Add(Dust, Age);
}

void ASiegeGameMode::UpdateArtilleryDust(float Dt) {
    if (Paused || MenuOpen || ActiveArtilleryDust.IsEmpty()) return;
    for (auto It = ActiveArtilleryDust.CreateIterator(); It; ++It) {
        UHeterogeneousVolumeComponent* Dust = It.Key();
        It.Value() += Dt;
        const float Frame = FMath::FloorToFloat(It.Value() * Dust->FrameRate);
        if (Frame > Dust->EndFrame) {
            Dust->GetOwner()->Destroy();
            It.RemoveCurrent();
        } else {
            Dust->SetFrame(Frame);
        }
    }
    if (ActiveArtilleryDust.IsEmpty()) ArtilleryDustLight->SetVisibility(false);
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
    const bool bArtillery = System == ArtilleryExplosion || System == VeteranArtilleryExplosion;
    const bool bGroundWave = System == ArtilleryGroundWave;
    const bool bElectricImpact = System == ElectricImpactBlue || System == ElectricImpactOrange;
    const bool bCopterExplosion = System == CopterFireball || System == CopterFireballAlternate;
    const bool bCopterMissileImpact = System == CopterMissileFireball;
    if (bArtillery) Scale = ArtilleryExplosionScale;
    if (bElectricImpact) Scale = ElectricImpactScale;
    if (bCopterExplosion) Scale = CopterExplosionScale;
    if (bCopterMissileImpact) Scale = CopterMissileImpactScale;
    UNiagaraComponent* Component = UNiagaraFunctionLibrary::SpawnSystemAtLocation(
        this, System, Position, FRotator::ZeroRotator, bGroundWave ? ArtilleryGroundWaveScale : FVector(Scale),
        true, false, ENCPoolMethod::AutoRelease);
    if (!Component) return;

    // The refraction materials read the center and visual radius from primitive data.
    if (bArtillery) {
        Component->SetCustomPrimitiveDataVector4(0, FVector4(Position.X, Position.Y, ArtilleryRefractionRadius, 0.));
    }
    float EmissionWindow = HunterEmissionWindow;
    if (bArtillery || bGroundWave) EmissionWindow = ArtilleryEmissionWindow;
    if (bCopterExplosion) EmissionWindow = CopterBurstDuration;
    if (bCopterMissileImpact) EmissionWindow = CopterMissileBurstDuration;
    if (bElectricImpact) EmissionWindow = ElectricImpactEmissionWindow;
    FTimerHandle& StopTimer = ActiveCombatExplosions.Add(Component);
    // Some archive emitters persist after deactivation. Bound their lifetime so the pool can reclaim them.
    const auto Stop = bCopterExplosion || bCopterMissileImpact ? &UNiagaraComponent::DeactivateImmediate : &UNiagaraComponent::Deactivate;
    GetWorldTimerManager().SetTimer(StopTimer, Component, Stop, EmissionWindow / Speed, false);
    if (Paused || MenuOpen) GetWorldTimerManager().PauseTimer(StopTimer);
    Component->OnSystemFinished.AddDynamic(this, &ASiegeGameMode::OnCombatExplosionFinished);
    const float PlaybackRate = bCopterMissileImpact ? CopterMissilePlaybackRate : bCopterExplosion ? CopterExplosionPlaybackRate : 1.f;
    Component->SetCustomTimeDilation(Speed * PlaybackRate);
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
            if (Remaining > 0.f) {
                const UNiagaraSystem* System = Component->GetAsset();
                const bool bCopter = System == CopterFireball || System == CopterFireballAlternate || System == CopterMissileFireball;
                const auto Stop = bCopter ? &UNiagaraComponent::DeactivateImmediate : &UNiagaraComponent::Deactivate;
                Timers.SetTimer(*StopTimer, Component, Stop, Remaining * PreviousSpeed / Speed, false);
            }
        }
        if (bPaused) Timers.PauseTimer(*StopTimer);
        else Timers.UnPauseTimer(*StopTimer);
        if (PreviousSpeed > 0.f) Component->SetCustomTimeDilation(Component->GetCustomTimeDilation() * Speed / PreviousSpeed);
        if (ActiveCombatExplosions.Contains(Component)) Component->SetPaused(bPaused);
    }
}

void ASiegeGameMode::OnCombatExplosionFinished(UNiagaraComponent* Component) {
    Component->OnSystemFinished.RemoveDynamic(this, &ASiegeGameMode::OnCombatExplosionFinished);
    if (FTimerHandle* StopTimer = ActiveCombatExplosions.Find(Component)) GetWorldTimerManager().ClearTimer(*StopTimer);
    ActiveCombatExplosions.Remove(Component);
}

void ASiegeGameMode::ClearCombatExplosions() {
    for (const auto& [Dust, Age] : ActiveArtilleryDust) Dust->GetOwner()->Destroy();
    ActiveArtilleryDust.Reset();
    if (ArtilleryDustLight) ArtilleryDustLight->SetVisibility(false);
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
