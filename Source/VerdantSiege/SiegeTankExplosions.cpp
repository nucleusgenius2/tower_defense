#include "SiegeWorld.h"
#include "Components/AudioComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/HeterogeneousVolumeComponent.h"
#include "Engine/Texture2D.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundConcurrency.h"
#include "Sound/SoundCue.h"
#include "Sound/SoundNodeWavePlayer.h"
#include "Sound/SoundWave.h"
#include "TimerManager.h"
#include <initializer_list>

namespace {
constexpr float HunterEmissionWindow = 12.f;
constexpr float HunterAlternateScale = 1.2f * 256.f / 216.f; // Tech Front enlarges the alternate and compensates for atlas padding.
constexpr float TowerExplosionScale = 3.12f;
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
    PulseImpactRandom.GenerateNewSeed();
    TankExplosionSystems = {
        LoadExplosion(TEXT("/Game/NiagaraExplosion01/Hunter/NS_HunterDeath.NS_HunterDeath")),
        LoadExplosion(TEXT("/Game/NiagaraExplosion01/Hunter/NS_HunterDeathAlternate.NS_HunterDeathAlternate"))
    };
    // Keep the 8x8 atlases resident so the short-lived fireball can use the full-resolution frames.
    for (const TCHAR* Path : {
        TEXT("/Game/NiagaraExplosion01/Textures/T_Explosion_SubUV_8x8_015.T_Explosion_SubUV_8x8_015"),
        TEXT("/Game/NiagaraExplosion01/Textures/T_Explosion_SubUV_8x8_015_E.T_Explosion_SubUV_8x8_015_E")
    }) {
        if (auto* Atlas = LoadObject<UTexture2D>(nullptr, Path); Atlas && !Atlas->NeverStream) {
            Atlas->NeverStream = true;
            Atlas->UpdateResource();
        }
    }
    TowerExplosion = LoadExplosion(TEXT("/Game/NiagaraExplosion01/Niagaras/Ground/NS_TowerDeathPetals.NS_TowerDeathPetals"));
    LoadFireLaserPreview();
    KronexExplosionSystems={
        LoadExplosion(TEXT("/Game/NiagaraExplosion01/Niagaras/Air/N_ExplosionAir_003.N_ExplosionAir_003")),
        LoadExplosion(TEXT("/Game/NiagaraExplosion01/Niagaras/Air/N_ExplosionAir_004.N_ExplosionAir_004"))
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
    for (const TCHAR* Name : {TEXT("destroy_unit_medium"), TEXT("destroy_unit_medium_2"), TEXT("destroy_unit_medium_3"), TEXT("destroy_unit_medium_4")}) {
        TankDeathSounds.Add(LoadTechFrontSound(TEXT("Explosions"), Name));
    }
    ArtilleryImpactSound = LoadTechFrontSound(TEXT("Explosions"), TEXT("explosion_6"));
    AirDefenseImpactSound = LoadTechFrontSound(TEXT("Explosions"), TEXT("AirDefense_Impact"));
    LaserImpactSound = LoadTechFrontSound(TEXT("Explosions"), TEXT("Laser_Impact"));
    ElectricImpactSound = LoadTechFrontSound(TEXT("Explosions"), TEXT("Electric_Impact"));
    InfantryDeathSound = LoadTechFrontSound(TEXT("Explosions"), TEXT("Infantry_Death"));
    CopterDeathSound = LoadTechFrontSound(TEXT("Explosions"), TEXT("Copter_Death"));
    BombReleaseSound=LoadTechFrontSound(TEXT("SupportStrikes"),TEXT("BombRelease"));
    BombImpactSound=LoadTechFrontSound(TEXT("SupportStrikes"),TEXT("BombImpact"));
    BlackSunChargeSound=LoadTechFrontSound(TEXT("SupportStrikes"),TEXT("BlackSunCharge"));
    BlackSunImpactSound=LoadTechFrontSound(TEXT("SupportStrikes"),TEXT("BlackSunImpact"));
    if(auto* BeamSound=LoadTechFrontSound(TEXT("TowerShots"),TEXT("Electric_Beam"))) {
        BlackSunOverheadLoop=NewObject<USoundCue>(this);
        auto* Player=NewObject<USoundNodeWavePlayer>(BlackSunOverheadLoop);
        Player->SetSoundWave(BeamSound);
        Player->bLooping=true;
        BlackSunOverheadLoop->FirstNode=Player;
        BlackSunOverheadLoop->Duration=INDEFINITELY_LOOPING_DURATION;
        BlackSunOverheadLoop->VirtualizationMode=EVirtualizationMode::PlayWhenSilent;
    }
    BlackSunOverheadExplosionSounds={
        LoadTechFrontSound(TEXT("Explosions"),TEXT("explosion_8_small")),
        LoadTechFrontSound(TEXT("Explosions"),TEXT("explosion_9"))
    };
    BlackSunFinalExplosionSound=LoadTechFrontSound(TEXT("Explosions"),TEXT("destroy_unit_big_2"));
    KronexBeamLoop=LoadTechFrontSound(TEXT("TowerShots"),TEXT("Mentaris_BuildBeam"));
    if(KronexBeamLoop)KronexBeamLoop->bLooping=true;
    ExplosionSoundAttenuation = NewObject<USoundAttenuation>(this);
    ExplosionSoundAttenuation->Attenuation.AttenuationShapeExtents = FVector(1000.f, 0.f, 0.f);
    ExplosionSoundAttenuation->Attenuation.FalloffDistance = 9500.f;
    ExplosionSoundConcurrency = NewObject<USoundConcurrency>(this);
    ExplosionSoundConcurrency->Concurrency.MaxCount = 8;
    ExplosionSoundConcurrency->Concurrency.ResolutionRule = EMaxConcurrentResolutionRule::StopQuietest;
    LoadTowerShotSounds();
#if WITH_EDITOR
    // Older Niagara assets defer compilation until used. Issue those requests
    // during the loading screen, so the first destruction can play immediately.
    CombatExplosionsCompiling();
#endif
}

#if WITH_EDITOR
bool ASiegeGameMode::CombatExplosionsCompiling() {
    bool bPending = false;
    for (UNiagaraSystem* System : {TankExplosionSystems[0].Get(), TankExplosionSystems[1].Get(),
                                  TowerExplosion.Get(),
                                  ArtilleryExplosion.Get(), ArtilleryGroundWave.Get(), VeteranArtilleryExplosion.Get(),
                                  CopterFireball.Get(), CopterFireballAlternate.Get(),
                                  CopterMissileFireball.Get(), FireLaserProjectile.Get(), FireLaserSmoke.Get(), FireLaserSparks.Get(),
                                  FireLaserImpact.Get(), BlackSunLaserImpact.Get(), BlackSunOverheadBeam.Get(),
                                  BlackSunOverheadHit.Get(), FireLaserShockwave.Get(),
                                  KronexExplosionSystems[0].Get(),KronexExplosionSystems[1].Get()}) {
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
    SpawnGroundCrater(Position,82.f);
    SpawnCombatExplosion(TankExplosionSystems[Variant], EnemyLocation(Tank));
    PlayCombatSound(TankDeathSounds[NextTankDeathSound], Position, .85f);
    NextTankDeathSound = (NextTankDeathSound + 1) % TankDeathSounds.Num();
}

void ASiegeGameMode::SpawnTowerExplosion(const FSiegePad& Tower) {
    const FVector FoundationTop = Tower.Position + FVector(0, 0, 16);
    SpawnCombatExplosion(TowerExplosion, FoundationTop, TowerExplosionScale);
}

void ASiegeGameMode::SpawnKronexExplosion(const FSiegeOrc& Unit) {
    const FVector Body=EnemyLocation(Unit);
    SpawnGroundCrater(Body,172.f);
    const auto* Pose=KronexLastPose.Find(Unit.Id);
    const FVector Forward=Pose?(*Pose)[2].GetUnitAxis(EAxis::X):FVector::ForwardVector;
    SpawnCombatExplosion(KronexExplosionSystems[0],Body-Forward*58.+FVector(0,0,25),.36f);
    SpawnCombatExplosion(KronexExplosionSystems[1],Body+Forward*77.+FVector(0,0,56),.31f);
    PlayCombatSound(ArtilleryImpactSound,Body,1.f);
}

void ASiegeGameMode::SpawnCopterExplosion(FVector Position) {
    const bool bAlternate = CopterExplosionRandom.FRand() < .4f;
    SpawnCombatExplosion(bAlternate ? CopterFireballAlternate.Get() : CopterFireball.Get(), Position);
    PlayCombatSound(CopterDeathSound, Position, .7f);
}

void ASiegeGameMode::SpawnCopterMissileImpact(FVector Position) {
    SpawnCombatExplosion(CopterMissileFireball, Position);
}

void ASiegeGameMode::SpawnPulseImpact(FVector Position,float Age) {
    constexpr float ImpactGrowth=1.2f;
    constexpr float BlastScale=.075f*ImpactGrowth;
    constexpr float DustScale=.17f*ImpactGrowth;
    constexpr float DustPlaybackRate=1.5f;
    auto* Fireball=PulseImpactRandom.FRand()<.5f?CopterFireball.Get():CopterFireballAlternate.Get();
    SpawnCombatExplosion(Fireball,Position,BlastScale,0.f,CopterMissileBurstDuration);
    SpawnArtilleryDust(Position,Age,false,DustScale,DustPlaybackRate,false);
    PlayCombatSound(ArtilleryImpactSound,Position,.35f);
}

void ASiegeGameMode::SpawnArtilleryExplosion(FVector Position, bool bVeteran, float WaveAge) {
    SpawnGroundCrater(Position,bVeteran?111.f:71.f);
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

void ASiegeGameMode::SpawnSupportImpact(ESiegeAbility Ability,FVector Position,int32 Index) {
    const bool Artillery=Ability==ESiegeAbility::Artillery;
    const bool HeavyBomb=Index%3==0;
    auto* Fireball=TankExplosionSystems[Index%2].Get();
    const float FireballScale=Artillery?(Index==1?1.85f:2.25f):(HeavyBomb?1.95f:1.58f);
    SpawnCombatExplosion(Fireball,Position+FVector(0,0,18),FireballScale,.72f,4.5f);
    if(Artillery||HeavyBomb) {
        const FVector Offset=Index%2==0?FVector(44,-28,17):FVector(-52,30,12);
        const FVector Lobe=WorldAt(Position.X+Offset.X,Position.Y+Offset.Y,Offset.Z);
        SpawnCombatExplosion(TowerExplosion,Lobe,Artillery?4.9f:4.05f,.71f,3.4f);
    }
    SpawnCombatExplosion(ArtilleryGroundWave,Position,Artillery?2.75f:2.20f,.76f,1.30f);
    SpawnArtilleryDust(Position,0.f,false,Artillery?1.15f:(HeavyBomb?.98f:.78f),.58f);
    PlayCombatSound(Artillery?ArtilleryImpactSound.Get():BombImpactSound.Get(),Position,Artillery?1.f:.85f);
}

void ASiegeGameMode::SpawnSunContact(FVector Position,int32 Index,bool bOrbital,float Strength,bool bViolet) {
    // Alternate the broad Hunter fireball, the longer layered Hunter burst and the tower petals.
    constexpr float Scales[]={.96f,1.10f,2.95f};
    const int32 Style=Index%UE_ARRAY_COUNT(Scales);
    auto* System=Style==2?TowerExplosion.Get():TankExplosionSystems[Style].Get();
    const float Scale=Scales[Style]*(bOrbital?FMath::Lerp(.47f,.76f,Strength):1.f);
    SpawnCombatExplosion(System,Position+FVector(0,0,bOrbital?15.f:25.f),Scale,.88f,1.45f,bViolet);
    if(!bOrbital&&Index%3==0)SpawnCombatExplosion(ArtilleryGroundWave,Position,1.30f,.88f,.70f);
    if(!bOrbital&&Index%9==0)SpawnArtilleryDust(Position,0.f,false,.57f,.72f);
    if(!bOrbital&&(Index==0||Index==16||Index==33||Index==49))
        PlayCombatSound(TankDeathSounds[Index%TankDeathSounds.Num()],Position,.69f);
}

void ASiegeGameMode::SpawnArtilleryDust(FVector Position,float Age,bool bVeteran,float ScaleOverride,float PlaybackRate,bool bGrounded) {
    if (!ArtilleryDustClass) return;
    const FVector Origin=bGrounded?WorldAt(Position.X,Position.Y,0.f):Position;
    AActor* Burst = GetWorld()->SpawnActor<AActor>(ArtilleryDustClass, Origin, FRotator::ZeroRotator);
    if (!Burst) return;
    UHeterogeneousVolumeComponent* Dust = Burst->FindComponentByClass<UHeterogeneousVolumeComponent>();
    if (!ensure(Dust) || Age * (Dust->FrameRate*PlaybackRate) >= Dust->EndFrame + 1.f) {
        Burst->Destroy();
        return;
    }
    // Keep the original component synchronized with the game's pause and speed controls.
    Dust->SetPlaying(false);
    Dust->SetFrameRate(Dust->FrameRate*PlaybackRate);
    Dust->SetFrame(FMath::FloorToFloat(Age * Dust->FrameRate));
    const FTransform Authored = Dust->GetRelativeTransform();
    const float Scale = ScaleOverride>0.f?ScaleOverride:bVeteran?VeteranArtilleryDustScale:ArtilleryDustScale;
    Dust->SetWorldTransform(FTransform(Authored.GetRotation(), Origin + Authored.GetLocation() * Scale,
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

bool ASiegeGameMode::PlayBlackSunPreviewExplosion(USoundWave* Sound,FVector Position,float Volume) {
    const double AudioNow=GetWorld()->GetAudioTimeSeconds();
    if(!Sound||AudioNow<BlackSunNextExplosionAudioTime)return false;
    // Both phases share the audio clock so game speed cannot stack the samples.
    BlackSunNextExplosionAudioTime=AudioNow+Sound->GetDuration()+.04;
    PlayCombatSound(Sound,Position,Volume);
    return true;
}

void ASiegeGameMode::UpdateBlackSunOverheadAudio(const FVector& Contact,float Strength) {
    const float Volume=.65f*Strength;
    if(BlackSunOverheadAudio) {
        BlackSunOverheadAudio->SetWorldLocation(Contact);
        BlackSunOverheadAudio->SetVolumeMultiplier(Volume);
    } else if(BlackSunOverheadLoop&&!Paused&&!MenuOpen) {
        BlackSunOverheadAudio=UGameplayStatics::SpawnSoundAtLocation(this,BlackSunOverheadLoop,Contact,
            FRotator::ZeroRotator,Volume,1.f,0.f,ExplosionSoundAttenuation,nullptr,false);
    }
}

void ASiegeGameMode::UpdateKronexBeamAudio(int32 UnitId,const FVector& Muzzle) {
    if(!KronexBeamLoop)return;
    if(auto* Existing=KronexBeamAudio.Find(UnitId)) {
        (*Existing)->SetWorldLocation(Muzzle);
        return;
    }
    if(Paused||MenuOpen||Finished)return;
    auto* Audio=NewObject<UAudioComponent>(this);
    AddInstanceComponent(Audio);
    Audio->bAutoActivate=false;
    Audio->bStopWhenOwnerDestroyed=true;
    Audio->AttenuationSettings=ExplosionSoundAttenuation;
    Audio->SetSound(KronexBeamLoop);
    Audio->SetWorldLocation(Muzzle);
    Audio->RegisterComponent();
    Audio->FadeIn(.045f,.87f);
    KronexBeamAudio.Add(UnitId,Audio);
}

void ASiegeGameMode::StopKronexBeamAudio(TConstArrayView<int32> Keep) {
    for(auto It=KronexBeamAudio.CreateIterator();It;++It) {
        if(Keep.Contains(It.Key()))continue;
        It.Value()->Stop();
        It.Value()->DestroyComponent();
        It.RemoveCurrent();
    }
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
    LoadShots(GuardianTower, {TEXT("SMG_Shot_1"), TEXT("SMG_Shot_3"), TEXT("SMG_Shot_4"),
        TEXT("SMG_Shot_6"), TEXT("SMG_Shot_7"), TEXT("SMG_Shot_10")});
    LoadShots(1, {TEXT("Artillery_Battleship"), TEXT("Artillery_Field"), TEXT("Artillery_Stationary")});
    LoadShots(FortressTower, {TEXT("Fortress_Laser")});
    VioletLaserShot=LoadTechFrontSound(TEXT("TowerShots"),TEXT("Giant_Laser"));
    LoadShots(3, {TEXT("AirDefense_1"), TEXT("AirDefense_2")});
    LoadShots(SiegeLaserTower, {TEXT("Siege_Laser")});
    LoadShots(TeslaTower, {TEXT("Electric_Beam")});
    LoadShots(TracerTower, {TEXT("SMG_Shot_6"), TEXT("SMG_Shot_7"), TEXT("SMG_Shot_10"),
        TEXT("SMG_Shot_1"), TEXT("SMG_Shot_3"), TEXT("SMG_Shot_4")});

    TowerShotConcurrency = NewObject<USoundConcurrency>(this);
    MachineGunShotConcurrency = NewObject<USoundConcurrency>(this);
    for (auto* Concurrency : {TowerShotConcurrency.Get(), MachineGunShotConcurrency.Get()}) {
        Concurrency->Concurrency.MaxCount = 12;
        Concurrency->Concurrency.ResolutionRule = EMaxConcurrentResolutionRule::StopQuietest;
    }
}

void ASiegeGameMode::PlayTowerShot(FSiegePad& Pad, FVector Muzzle) const {
    const bool bPulse = Pad.Kind == PulseTower;
    const int32 ShotProfile = TowerShotProfile(Pad);
    const auto* Shots = TowerShotSounds.Find(bPulse ? 1 : ShotProfile);
    if (!Shots || Shots->Variants.IsEmpty()) return;

    USoundWave* Sound = Shots->Variants[Pad.NextShotSound];
    Pad.NextShotSound = (Pad.NextShotSound + 1) % Shots->Variants.Num();
    if(Pad.Kind==FortressTower&&IsVeteran(Pad)&&VioletLaserShot)Sound=VioletLaserShot;
    const bool bMachineGun = ShotProfile == GuardianTower || ShotProfile == TracerTower;
    const float Volume = bMachineGun ? .45f : bPulse ? .48f : 1.f;
    UGameplayStatics::PlaySoundAtLocation(this, Sound, Muzzle, FRotator::ZeroRotator, Volume,
        1.f, 0.f, ExplosionSoundAttenuation, bMachineGun ? MachineGunShotConcurrency.Get() : TowerShotConcurrency.Get());
}

void ASiegeGameMode::SpawnCombatExplosion(UNiagaraSystem* System,FVector Position,float ScaleOverride,
    float PlaybackOverride,float EmissionOverride,bool bVioletSunContact) {
    if (!System) return;

    float Scale = 1.f;
    if (System == TankExplosionSystems[1]) Scale = HunterAlternateScale;
    const bool bArtillery = System == ArtilleryExplosion || System == VeteranArtilleryExplosion;
    const bool bGroundWave = System == ArtilleryGroundWave;
    const bool bCopterExplosion = System == CopterFireball || System == CopterFireballAlternate;
    const bool bCopterMissileImpact = System == CopterMissileFireball;
    if (bArtillery) Scale = ArtilleryExplosionScale;
    if (bCopterExplosion) Scale = CopterExplosionScale;
    if (bCopterMissileImpact) Scale = CopterMissileImpactScale;
    if (ScaleOverride>0.f) Scale=ScaleOverride;
    UNiagaraComponent* Component = UNiagaraFunctionLibrary::SpawnSystemAtLocation(
        this, System, Position, FRotator::ZeroRotator, bGroundWave ? ArtilleryGroundWaveScale*Scale : FVector(Scale),
        true, false, ENCPoolMethod::AutoRelease);
    if (!Component) return;

    // The refraction materials read the center and visual radius from primitive data.
    if (bArtillery) {
        Component->SetCustomPrimitiveDataVector4(0,FVector4(Position.X,Position.Y,ArtilleryRefractionRadius*Scale/ArtilleryExplosionScale,0.));
    }
    if (System == TankExplosionSystems[0] || System == TankExplosionSystems[1] || System == TowerExplosion) {
        // Reset the palette on every spawn because Niagara can reuse the previous contact's component.
        Component->SetCustomPrimitiveDataFloat(SunContactTintDataIndex,bVioletSunContact?1.f:0.f);
    }
    float EmissionWindow = HunterEmissionWindow;
    if (bArtillery || bGroundWave) EmissionWindow = ArtilleryEmissionWindow;
    if (bCopterExplosion) EmissionWindow = CopterBurstDuration;
    if (bCopterMissileImpact) EmissionWindow = CopterMissileBurstDuration;
    if(EmissionOverride>0.f)EmissionWindow=EmissionOverride;
    const float PlaybackRate=PlaybackOverride>0.f?PlaybackOverride:
        bCopterMissileImpact?CopterMissilePlaybackRate:bCopterExplosion?CopterExplosionPlaybackRate:1.f;
    ActivateCombatExplosion(Component, EmissionWindow, PlaybackRate, bCopterExplosion || bCopterMissileImpact);
}

void ASiegeGameMode::ActivateCombatExplosion(UNiagaraComponent* Component, float EmissionWindow,
    float PlaybackRate, bool bStopImmediately) {
    FTimerHandle& StopTimer = ActiveCombatExplosions.Add(Component);
    // Some archive emitters persist after deactivation. Bound their lifetime so the pool can reclaim them.
    const auto Stop = bStopImmediately ? &UNiagaraComponent::DeactivateImmediate : &UNiagaraComponent::Deactivate;
    GetWorldTimerManager().SetTimer(StopTimer, Component, Stop, EmissionWindow / Speed, false);
    if (Paused || MenuOpen) GetWorldTimerManager().PauseTimer(StopTimer);
    Component->OnSystemFinished.AddDynamic(this, &ASiegeGameMode::OnCombatExplosionFinished);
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
    for(const auto& Entry:KronexBeamAudio) Entry.Value->SetPaused(bPaused);
    if(BlackSunOverheadAudio)BlackSunOverheadAudio->SetPaused(bPaused);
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
    if (FireLaserShot.Trail.Get() == Component) FireLaserShot.Trail.Reset();
    if (Component->GetAsset() == FireLaserProjectile) {
        for (auto& Shot : BlackSunLaserShots)
            if (Shot.Trail.Get() == Component) Shot.Trail.Reset();
    }
    Component->OnSystemFinished.RemoveDynamic(this, &ASiegeGameMode::OnCombatExplosionFinished);
    if (FTimerHandle* StopTimer = ActiveCombatExplosions.Find(Component)) GetWorldTimerManager().ClearTimer(*StopTimer);
    ActiveCombatExplosions.Remove(Component);
}

void ASiegeGameMode::ClearCombatExplosions() {
    ClearFireLaserPreview();
    ClearTankShotPreview();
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
    HideMissionLoadingOverlay();
    StopKronexBeamAudio();
    ClearCombatExplosions();
    ClearGroundCraters();
    Super::EndPlay(EndPlayReason);
}
