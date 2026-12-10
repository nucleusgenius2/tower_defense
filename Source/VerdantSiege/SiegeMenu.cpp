#include "SiegeWorld.h"
#include "SiegeMissionLoading.h"
#include "SiegeSaveGame.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"

namespace {
constexpr int32 LegacyTankKind=3;
constexpr int32 LegacyArtilleryMuzzleEffect=17;
constexpr int32 LegacyTracerMuzzleEffect=19;
constexpr int32 FirstLegacyLaserTankImpact=20;
constexpr int32 LastLegacyLaserTankImpact=22;
constexpr int32 LegacyGiantTower=2;
constexpr int32 LegacyFortressTower=4;
constexpr int32 LegacyPulseShotsPerBarrel=3;
constexpr double LegacyDesertMaxCameraZoom=13500.;

bool UsesPreviousWavePlan(const USiegeSaveGame& Save) {
    return Save.Version<USiegeSaveGame::TutorialWavePlanVersion||Save.PreviousWavePlan;
}

bool UsesPreviousWaveBalance(const USiegeSaveGame& Save) {
    return Save.Version<USiegeSaveGame::WaveBalanceVersion||Save.PreviousWaveBalance;
}

bool ValidSave(const USiegeSaveGame* Save,int32 PadCount) {
    if(!Save||Save->Version<1||Save->Version>USiegeSaveGame::CurrentVersion||Save->Pads.Num()!=PadCount||Save->Orcs.Num()>16000||
        (Save->Version>=USiegeSaveGame::MissionVersion&&(!ASiegeGameMode::IsAvailableMission(Save->Mission)||
            (Save->Mission==ASiegeGameMode::SnowMissionNumber&&Save->Version<USiegeSaveGame::SnowMissionVersion)))||
        Save->Effects.Num()>32000||Save->Gold<0||Save->Lives<0||
        Save->Wave<0||Save->Wave>(Save->Version<7||Save->LegacyWaveSpawns?10:ASiegeGameMode::TutorialWaveCount)||
        Save->WaveRemaining<0||Save->WaveRemaining>(Save->Version<7||Save->LegacyWaveSpawns?
            10000:ASiegeGameMode::TutorialWaveSize(Save->Wave,UsesPreviousWavePlan(*Save),UsesPreviousWaveBalance(*Save)))||
        Save->LastCopterColumn<INDEX_NONE||Save->LastCopterColumn>=ASiegeGameMode::CopterColumns||
        !FMath::IsFinite(Save->LastCopterRowX)||
        Save->Kills<0||Save->TotalSpawned<0||Save->Leaks<0||
        !FMath::IsFinite(Save->GameTime)||Save->GameTime<0||
        !FMath::IsFinite(Save->WeatherCycleElapsed)||Save->WeatherCycleElapsed<0||Save->WeatherCycleElapsed>=ASiegeGameMode::WeatherCycleSeconds||
        (Save->Speed!=1&&Save->Speed!=2&&Save->Speed!=3)||
        !FMath::IsFinite(Save->SpawnClock)||Save->SpawnClock<0||!FMath::IsFinite(Save->WaveEntryX)||
        !FMath::IsFinite(Save->Intermission)||Save->Intermission<0||
        Save->CameraFocus.ContainsNaN()||Save->CameraOrbit.ContainsNaN()||
        !FMath::IsFinite(Save->CameraZoom)||Save->CameraZoom<ASiegeGameMode::MinCameraZoom||
        Save->CameraZoom>(Save->Mission==3?LegacyDesertMaxCameraZoom:ASiegeGameMode::MaxCameraZoom))return false;
    if(Save->Version>=USiegeSaveGame::AbilityVersion&&!Save->AbilityProgress.IsValid(Save->GameTime,Save->Kills))return false;
    const bool HasPulseTower=Save->Version>=USiegeSaveGame::PulseTowerVersion;
    const int32 TowerCount=HasPulseTower?ASiegeGameMode::TowerTypes:
        ASiegeGameMode::PulseTower+int32(Save->Version<USiegeSaveGame::UnifiedLaserVersion);
    const int32 PulseMuzzleStates=ASiegeGameMode::PulseBarrelCount*
        (Save->Version<USiegeSaveGame::PulseSingleShotVersion?LegacyPulseShotsPerBarrel:1);
    for(const auto& P:Save->Pads) {
        const int32 MuzzleStates=HasPulseTower&&P.Kind==ASiegeGameMode::PulseTower?PulseMuzzleStates:4;
        if(P.Kind< -1||P.Kind>=TowerCount||P.Level<1||P.Level>ASiegeGameMode::MaxTowerLevel||
            !FMath::IsFinite(P.Cooldown)||!FMath::IsFinite(P.Aim)||P.BarrelAim.ContainsNaN()||
            P.NextMuzzle<0||P.NextMuzzle>=MuzzleStates)return false;
    }
    if(Save->Version>=9)for(const auto& P:Save->Pads) {
        if(!FMath::IsFinite(P.Health)||P.Health<=0.f||P.Health>FSiegePad::MaxHealth||
           (P.Repairing&&(P.Kind<0||P.Health>=FSiegePad::MaxHealth))||
           (P.Kind<0&&P.Health!=FSiegePad::MaxHealth))return false;
    }
    if(Save->Version>=4&&(!FMath::IsFinite(Save->RainAmount)||Save->RainAmount<0.0||Save->RainAmount>1.0||
        !FMath::IsFinite(Save->SurfaceWetness)||Save->SurfaceWetness<0.0||Save->SurfaceWetness>1.0))return false;
    if(Save->Version>=3) {
        if(Save->NextTowerId<1)return false;
        TSet<int32> TowerIds;
        for(const auto& P:Save->Pads) {
            if(P.Experience<0||P.Experience>ASiegeGameMode::VeteranKills||P.TowerId<0)return false;
            if(P.Kind<0){if(P.TowerId!=0||P.Experience!=0)return false;continue;}
            if(P.TowerId==0||P.TowerId>=Save->NextTowerId||TowerIds.Contains(P.TowerId))return false;
            TowerIds.Add(P.TowerId);
        }
        for(const auto& E:Save->Effects)if(E.SourceTowerId<0||E.SourceTowerId>=Save->NextTowerId||(E.VeteranBeam&&E.Kind!=13))return false;
    }
    const int32 MaxKind=Save->Version>=USiegeSaveGame::KronexVersion?FSiegeOrc::KronexKind:LegacyTankKind;
    for(const auto& O:Save->Orcs)if(O.Position.ContainsNaN()||O.Velocity.ContainsNaN()||
        FMath::Abs(O.Position.X)>30000||FMath::Abs(O.Position.Y)>30000||
        !FMath::IsFinite(O.Health)||!FMath::IsFinite(O.Phase)||!FMath::IsFinite(O.Slow)||
        (O.Alive&&O.Health<=0)||O.Kind<0||O.Kind>MaxKind||O.TankLane< -1||O.TankLane>2||(Save->Version>=2&&O.Id<=0)||
        (O.Kind==FSiegeOrc::KronexKind&&(!FMath::IsFinite(O.KronexTravelDistance)||O.KronexTravelDistance<0.)))return false;
    if(Save->Version>=USiegeSaveGame::KronexWeaponVersion)for(const auto& O:Save->Orcs) {
        if(O.Kind!=FSiegeOrc::KronexKind)continue;
        if(!FMath::IsFinite(O.KronexResumeDistance)||O.KronexResumeDistance<0.||
            !FMath::IsFinite(O.BossMaxHealth)||O.BossMaxHealth<=0.f||O.Health>O.BossMaxHealth||
            O.KronexTargetTowerId<0||O.KronexTargetTowerId>=Save->NextTowerId||
            O.KronexTowersBurned<0||O.KronexTowersBurned>ASiegeGameMode::KronexTowerLimit||
            (O.KronexTowersBurned==ASiegeGameMode::KronexTowerLimit&&O.KronexTargetTowerId>0)||
            !FMath::IsFinite(O.KronexWalkBlend)||O.KronexWalkBlend<0.f||O.KronexWalkBlend>1.f)return false;
        if(Save->Version>=USiegeSaveGame::KronexScanVersion) {
            const float MaxScanTime=O.KronexTargetTowerId==0?FKronexBoss::ScanSeconds:
                (Save->Version>=USiegeSaveGame::KronexTargetScanVersion?FKronexBoss::TargetScanSeconds:0.f);
            if(!FMath::IsFinite(O.KronexScanElapsed)||O.KronexScanElapsed<0.f||O.KronexScanElapsed>MaxScanTime||
                !FMath::IsFinite(O.KronexAimYaw)||FMath::Abs(O.KronexAimYaw)>180.01f||
                !FMath::IsFinite(O.KronexAimPitch)||FMath::Abs(O.KronexAimPitch)>90.01f||
                (O.KronexFiring&&(O.KronexTargetTowerId==0||O.KronexScanElapsed>0.f)))return false;
        }
    }
    if(Save->Version>=13)for(const auto& O:Save->Orcs) {
        if(!FMath::IsFinite(O.BurnUntil)||O.BurnUntil<0.f||(O.Kind!=0&&O.BurnUntil!=0.f))return false;
    }
    if(Save->Version>=USiegeSaveGame::ArmorVersion)for(const auto& O:Save->Orcs) {
        if(!FMath::IsFinite(O.NextStunTime)||O.NextStunTime<0.f||O.NextStunTime>Save->GameTime+FSiegeOrc::StunInterval||
            O.TeslaCharge>=FSiegeOrc::TeslaHitsToStun||
            (O.Kind!=FSiegeOrc::KronexKind&&(O.TeslaCharge!=0||O.NextStunTime!=0.f))||
            (O.TeslaCharge!=0&&O.NextStunTime>Save->GameTime))return false;
    }
    for(const auto& E:Save->Effects) {
        const bool PulseShell=HasPulseTower&&(E.Kind==FSiegeEffect::PulseShell||E.Kind==FSiegeEffect::BluePulseShell);
        if(E.A.ContainsNaN()||E.B.ContainsNaN()||E.Kind<0||(E.Kind>FSiegeEffect::VeteranElectricImpact&&!PulseShell)||
            !FMath::IsFinite(E.Life)||E.Life<=0||!FMath::IsFinite(E.MaxLife)||E.MaxLife<=0||
            !FMath::IsFinite(E.Damage)||E.Damage<0||!FMath::IsFinite(E.Radius)||E.Radius<0||E.Radius>2000)return false;
    }
    for(const auto& E:Save->Effects)if(E.VeteranArtillery&&E.Kind!=1&&E.Kind!=FSiegeEffect::ArtilleryWave&&E.Kind!=FSiegeEffect::ArtilleryWake)return false;
    if(Save->Version>=6)for(const auto& E:Save->Effects) {
        const bool SustainedLaser=(E.Kind==FSiegeEffect::VioletLaserBeam||E.Kind==FSiegeEffect::BlueLaserBeam)&&E.Damage>0;
        if(E.RetargetInfantry&&!SustainedLaser)return false;
        if(SustainedLaser&&(E.SourceTowerId==0||E.MaxLife!=ASiegeGameMode::LaserDuration||E.Life>E.MaxLife))return false;
    }
    for(const auto& T:Save->Corpses)if(T.ContainsNaN())return false;
    if(Save->Version>=12) {
        if(Save->Corpses.Num()>Save->Kills||Save->CorpseExpirations.Num()!=Save->Corpses.Num())return false;
        for(float Expiry:Save->CorpseExpirations)if(!FMath::IsFinite(Expiry)||Expiry<0.f)return false;
    } else if(Save->Corpses.Num()>600)return false;
    if(Save->Version>=13) {
        if(Save->CorpseBurnExpirations.Num()!=Save->Corpses.Num())return false;
        for(int32 I=0;I<Save->CorpseBurnExpirations.Num();++I) {
            const float Expiry=Save->CorpseBurnExpirations[I];
            if(!FMath::IsFinite(Expiry)||Expiry<0.f||Expiry>Save->CorpseExpirations[I])return false;
        }
    }
    if(Save->TankWrecks.Num()>Save->Kills)return false;
    float PreviousExpiry=0.f;
    for(const auto& Wreck:Save->TankWrecks) {
        if(Wreck.Transform.ContainsNaN()||Wreck.TankId<=0||
            Wreck.KronexDamageStage<INDEX_NONE||Wreck.KronexDamageStage>FKronexBoss::DamageStageCount||
            !FMath::IsFinite(Wreck.ExpiresAt)||Wreck.ExpiresAt<PreviousExpiry)return false;
        PreviousExpiry=Wreck.ExpiresAt;
    }
    const uint64 DetachableParts=FKronexBoss::DetachedParts(FKronexBoss::DamageStageCount);
    TSet<uint64> DebrisIds;
    for(const auto& Debris:Save->KronexDebris) {
        if(Debris.Piece<0||Debris.Piece>=64||!(DetachableParts&(1ull<<Debris.Piece))||
            Debris.BossId<=0||Debris.BossId>Save->TotalSpawned||Debris.Pose.ContainsNaN()||
            !Debris.Pose.GetRotation().IsNormalized()||Debris.Velocity.ContainsNaN()||!Debris.SpinAxis.IsNormalized()||
            !FMath::IsFinite(Debris.SettleRemaining)||Debris.SettleRemaining<0.f||
            Debris.SettleRemaining>FSiegeKronexDebris::SettleDuration||(Debris.Settled&&Debris.SettleRemaining>0.f))return false;
        bool Duplicate=false;
        DebrisIds.Add((uint64(Debris.BossId)<<32)|uint32(Debris.Piece),&Duplicate);
        if(Duplicate)return false;
    }
    return true;
}

USiegeSaveGame* ReadSave(const FString& Path,int32 PadCount) {
    const int64 Size=IFileManager::Get().FileSize(*Path);
    if(Size<64||Size>16*1024*1024)return nullptr;
    TArray<uint8> Bytes;
    if(!FFileHelper::LoadFileToArray(Bytes,*Path))return nullptr;
    // Reject damaged/truncated snapshots before Unreal deserializes array sizes.
    uint8 Digest[16];const int32 PayloadSize=Bytes.Num()-16;
    FMD5 Hash;Hash.Update(Bytes.GetData(),PayloadSize);Hash.Final(Digest);
    if(Bytes[0]!='G'||Bytes[1]!='V'||Bytes[2]!='A'||Bytes[3]!='S'||
        FMemory::Memcmp(Digest,Bytes.GetData()+PayloadSize,16)!=0)return nullptr;
    Bytes.SetNum(PayloadSize,EAllowShrinking::No);
    auto* Save=Cast<USiegeSaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    if(Save) {
        Save->Effects.RemoveAll([](const FSiegeSavedEffect& Effect) {
            return Effect.Kind==LegacyArtilleryMuzzleEffect||Effect.Kind==LegacyTracerMuzzleEffect||
                (Effect.Kind>=FirstLegacyLaserTankImpact&&Effect.Kind<=LastLegacyLaserTankImpact);
        });
    }
    return ValidSave(Save,PadCount)?Save:nullptr;
}
}

void ASiegeGameMode::ToggleMenu() {
    if(ChooseMissionAtStartup){MenuScreen=MainMenu;MenuConfirm=false;MenuMessage.Empty();return;}
    MenuOpen=!MenuOpen;MenuScreen=PauseMenu;MenuConfirm=false;MenuMessage.Empty();
    UpdateCombatExplosionClock();
    CameraDragging=false;
    if(MenuOpen) {
        CancelPlacement();
        CancelAbilityInput();
        SetTowerCommand(ESiegeTowerCommand::None);
        Selected=-1;
        if(bVehicleRenderTransformsMoved)RefreshCombatMeshes();
        if(bStrikeBombersMoved)DrawStrikeEffects();
    }
}

const TCHAR* ASiegeGameMode::MissionTitle(int32 Number) {
    if(Number==SnowMissionNumber)return TEXT("Снежный перевал");
    if(Number==3)return TEXT("Каменные ущелья");
    return Number==2?TEXT("Летний перевал"):TEXT("Первая оборона");
}

void ASiegeGameMode::OpenMissionMenu() {
    MenuScreen=MissionMenu;MenuConfirm=false;MenuMessage.Empty();
}

void ASiegeGameMode::OpenMission(int32 Number,int32 SaveSlotIndex) {
    if(MissionTravelPending||(Number!=0&&!IsAvailableMission(Number)))return;
    MissionTravelPending=true;
    if(Number>0)SiegeMissionLoading::PrepareTravel(FText::FromString(MissionTitle(Number)));
    FString Options=FString::Printf(TEXT("SiegeMission=%d"),Number);
    if(SaveSlotIndex!=INDEX_NONE)Options+=FString::Printf(TEXT("?SiegeLoad=%d"),SaveSlotIndex);
    UGameplayStatics::OpenLevel(this,FName(*GetWorld()->URL.Map),true,Options);
}

void ASiegeGameMode::SelectMission(int32 Number) {
    if(!IsAvailableMission(Number))return;
    OpenMission(Number);
}

void ASiegeGameMode::LeaveToFrontEnd() {
    OpenMission(0);
}

void ASiegeGameMode::OpenSaveMenu(bool Loading) {
    MenuScreen=Loading?LoadMenu:SaveMenu;MenuSlot=0;MenuConfirm=false;MenuMessage.Empty();RefreshSaveSlots();
}

FString ASiegeGameMode::SaveSlotPath(int32 Slot) const {
    if(Slot<0||Slot>=5)return FString();
    FString Root=FPaths::ProjectSavedDir()/TEXT("SaveGames");
    FParse::Value(FCommandLine::Get(),TEXT("SiegeSaveDir="),Root);
    Root=FPaths::ConvertRelativePathToFull(Root);FPaths::NormalizeDirectoryName(Root);
    if(!Root.StartsWith(TEXT("F:/"),ESearchCase::IgnoreCase))return FString();
    return Root/FString::Printf(TEXT("Slot%02d.sav"),Slot+1);
}

void ASiegeGameMode::RefreshSaveSlots() {
    SaveSlotLabels.SetNum(5);SaveSlotExists.Init(false,5);
    for(int32 I=0;I<5;++I) {
        const FString Path=SaveSlotPath(I);
        if(Path.IsEmpty()){SaveSlotLabels[I]=TEXT("Недоступен");continue;}
        const bool Exists=IFileManager::Get().FileExists(*Path);
        auto* Save=Exists?ReadSave(Path,MissionPadCount):nullptr;
        SaveSlotExists[I]=Save!=nullptr;
        SaveSlotLabels[I]=Save?FString::Printf(TEXT("%s · волна %d · HP %d · %s"),MissionTitle(Save->Mission),Save->Wave,Save->Lives,
            *IFileManager::Get().GetTimeStamp(*Path).ToString(TEXT("%d.%m %H:%M"))):
            Exists?TEXT("Повреждённое сохранение"):TEXT("Пустой слот");
    }
}

bool ASiegeGameMode::SaveSlot(int32 Slot) {
    const FString Path=SaveSlotPath(Slot);
    if(Path.IsEmpty()){MenuMessage=TEXT("Сохранения доступны только на диске F:.");return false;}
    auto* Save=NewObject<USiegeSaveGame>();
    Save->Mission=Mission;
    Save->NextTowerId=NextTowerId;
    Save->Gold=Gold;Save->Lives=Lives;Save->Wave=Wave;Save->Kills=Kills;
    Save->WaveRemaining=WaveRemaining;Save->TotalSpawned=TotalSpawned;Save->Leaks=Leaks;
    Save->LastCopterColumn=LastCopterColumn;Save->LastCopterRowX=LastCopterRowX;
    Save->GameTime=GameTime;Save->Speed=Speed;Save->SpawnClock=SpawnClock;Save->Intermission=Intermission;
    Save->AbilityProgress=AbilityProgress;
    Save->WaveEntryX=WaveEntryX;
    Save->WeatherCycleElapsed=WeatherCycleElapsed;
    Save->RainAmount=RainAmount;Save->SurfaceWetness=SurfaceWetness;
    Save->Paused=Paused;Save->Finished=Finished;Save->Stress=Stress;Save->BonusTankWave=BonusTankWave;
    Save->LegacyWaveSpawns=LegacyWaveSpawns;
    Save->PreviousWavePlan=PreviousWavePlan;
    Save->PreviousWaveBalance=PreviousWaveBalance;
    Save->InfantryOnlyWave=InfantryOnlyWave;
    Save->CameraFocus=CameraFocus;Save->CameraOrbit=CameraOrbit;Save->CameraZoom=CameraZoom;
    for(const auto& P:Pads) {
        FSiegeSavedPad S;S.Kind=P.Kind;S.Level=P.Level;S.Cooldown=P.Cooldown;
        S.Aim=P.Head?P.Head->GetComponentRotation().Yaw:P.Aim;S.TowerId=P.TowerId;S.Experience=P.Experience;
        S.BarrelAim=P.BarrelAim;
        S.NextMuzzle=P.NextMuzzle;S.Health=P.Health;S.Repairing=P.Repairing;Save->Pads.Add(S);
    }
    for(const auto& O:Orcs) {
        FSiegeSavedOrc S;S.Position=FVector2D(O.Position);S.Velocity=FVector2D(O.Velocity);
        S.BurnUntil=O.BurnUntil;
        S.HasProtectiveField=O.HasProtectiveField;
        S.TeslaCharge=O.TeslaCharge;
        S.NextStunTime=O.NextStunTime;
        if(O.Kind==FSiegeOrc::KronexKind) {
            S.KronexTravelDistance=O.TravelDistance;
            S.KronexResumeDistance=O.KronexResumeDistance;
            S.KronexTargetTowerId=O.KronexTargetTowerId;
            S.KronexTowersBurned=O.KronexTowersBurned;
            S.KronexWalkBlend=O.KronexWalkBlend;
            S.KronexScanElapsed=O.KronexScanElapsed;
            S.KronexAimYaw=O.KronexAimYaw;
            S.KronexAimPitch=O.KronexAimPitch;
            S.KronexFiring=O.KronexFiring;
            S.BossMaxHealth=O.BossMaxHealth;
        }
        S.Health=O.Health;S.Phase=O.Phase;S.Slow=O.Slow;S.Alive=O.Alive;S.Kind=O.Kind;S.Id=O.Id;S.TankLane=O.TankLane;Save->Orcs.Add(S);
    }
    for(const auto& E:Effects) {
        if(E.Kind==FSiegeEffect::TracerMuzzle||E.Kind==FSiegeEffect::MachineGunMuzzle||
            E.Kind==FSiegeEffect::GuardianImpact||E.Kind==FSiegeEffect::PulseMuzzle||E.Kind==FSiegeEffect::PulseShellWake)continue;
        FSiegeSavedEffect S;S.A=E.A;S.B=E.B;S.Life=E.Life;S.MaxLife=E.MaxLife;
        S.Kind=E.Kind;S.Damage=E.Damage;S.TargetId=E.TargetId;S.Radius=E.Radius;S.SourceTowerId=E.SourceTowerId;S.VeteranBeam=E.VeteranBeam;
        S.RetargetInfantry=E.RetargetInfantry;S.VeteranArtillery=E.VeteranArtillery;Save->Effects.Add(S);
    }
    for(int32 I=0;I<Corpses->GetInstanceCount();++I){FTransform T;Corpses->GetInstanceTransform(I,T);Save->Corpses.Add(T);}
    Save->CorpseExpirations=CorpseExpirations;
    Save->CorpseBurnExpirations=CorpseBurnExpirations;
    Save->TankWrecks=TankWrecks;
    Save->KronexDebris=KronexDebris;
    TArray<uint8> Bytes;
    // Write a sibling file first so a failed save preserves the previous slot.
    const FString Pending=Path+TEXT(".pending");
    const bool Serialized=ValidSave(Save,Pads.Num())&&UGameplayStatics::SaveGameToMemory(Save,Bytes);
    if(Serialized){uint8 Digest[16];FMD5 Hash;Hash.Update(Bytes.GetData(),Bytes.Num());Hash.Final(Digest);Bytes.Append(Digest,16);}
    const bool OK=Serialized&&
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path),true)&&
        FFileHelper::SaveArrayToFile(Bytes,*Pending)&&
        IFileManager::Get().Move(*Path,*Pending,true,true);
    if(!OK&&IFileManager::Get().FileExists(*Pending))IFileManager::Get().Delete(*Pending);
    MenuMessage=OK?TEXT("Игра сохранена."):TEXT("Не удалось сохранить игру.");
    MenuConfirm=false;RefreshSaveSlots();return OK;
}

bool ASiegeGameMode::LoadSlot(int32 Slot) {
    const FString Path=SaveSlotPath(Slot);
    auto* Save=Path.IsEmpty()?nullptr:ReadSave(Path,MissionPadCount);
    if(!Save){MenuMessage=TEXT("Сохранение отсутствует или повреждено.");MenuConfirm=false;return false;}
    if(ChooseMissionAtStartup||Save->Mission!=Mission) {
        OpenMission(Save->Mission,Slot);
        return true;
    }
    if(IsRockyDesert()&&Save->Version<USiegeSaveGame::DesertRoadWidthVersion) {
        const double PreviousScale=Save->Version<USiegeSaveGame::DesertWidthVersion?DesertWidthScale:1.;
        const auto Reposition=[PreviousScale](auto& Position) {
            Position.Y=WidenDesertY(Position.X,Position.Y*PreviousScale);
        };
        const auto MoveAcross=[&](FTransform& Transform) {
            FVector Position=Transform.GetTranslation();
            Reposition(Position);
            Transform.SetTranslation(Position);
        };
        const auto RepositionMotion=[&](auto& Position,auto& Velocity) {
            auto Endpoint=Position+Velocity;
            Reposition(Endpoint);
            Reposition(Position);
            Velocity=Endpoint-Position;
        };
        Reposition(Save->CameraFocus);
        for(auto& Orc:Save->Orcs) {
            RepositionMotion(Orc.Position,Orc.Velocity);
        }
        for(auto& Effect:Save->Effects) {
            Reposition(Effect.A);
            Reposition(Effect.B);
        }
        for(auto& Area:Save->AbilityProgress.Areas)Reposition(Area.Center);
        for(auto& Corpse:Save->Corpses)MoveAcross(Corpse);
        for(auto& Wreck:Save->TankWrecks)MoveAcross(Wreck.Transform);
        for(auto& Debris:Save->KronexDebris) {
            FVector Position=Debris.Pose.GetTranslation();
            RepositionMotion(Position,Debris.Velocity);
            Debris.Pose.SetTranslation(Position);
        }
    }
    // Validate the complete snapshot before changing the current match.
    Reset();
    Gold=Save->Gold;Wave=Save->Wave;Kills=Save->Kills;
    if(Save->Version>=USiegeSaveGame::AbilityVersion)AbilityProgress=MoveTemp(Save->AbilityProgress);
    WaveRemaining=Save->WaveRemaining;TotalSpawned=Save->TotalSpawned;Leaks=Save->Leaks;
    LastCopterColumn=Save->LastCopterColumn;LastCopterRowX=Save->LastCopterRowX;
    GameTime=Save->GameTime;Speed=Save->Speed;SpawnClock=Save->SpawnClock;Intermission=Save->Intermission;
    WaveEntryX=Save->Version>=10?FMath::Clamp(Save->WaveEntryX,TerrainCenterX-TerrainRadius+250.f,WaveSpawnLimitX):RoadSpawnX;
    WeatherCycleElapsed=Save->WeatherCycleElapsed;
    Stress=Save->Stress;
    LegacyWaveSpawns=Save->Version<7?Wave>0&&!Stress:Save->LegacyWaveSpawns;
    PreviousWavePlan=Wave>0&&UsesPreviousWavePlan(*Save);
    PreviousWaveBalance=WaveRemaining>0&&UsesPreviousWaveBalance(*Save);
    // An in-progress final convoy from version 15 has no reserved boss slot.
    if(Save->Version<USiegeSaveGame::KronexVersion&&Wave==TutorialWaveCount&&
        WaveRemaining>0&&!PreviousWavePlan&&!LegacyWaveSpawns&&!Stress&&!Save->BonusTankWave)
        ++WaveRemaining;
    InfantryOnlyWave=Save->Version>=11?Save->InfantryOnlyWave:Wave>0&&Wave<FirstPreviousExpandedWave&&!LegacyWaveSpawns;
    Lives=UsesTestRules()?MaxLives:Save->Lives;
    // A previous defeat can be resumed when base healing is enabled.
    Paused=Save->Paused;Finished=Save->Finished&&(!UsesTestRules()||Save->Lives>0);BonusTankWave=Save->BonusTankWave;
    // A victory from the ten-wave version can continue from the same intermission.
    if(Save->Version<7&&Wave==10&&Save->Lives>0)Finished=false;
    NextTowerId=Save->Version>=3?Save->NextTowerId:1;
    const bool LegacyTowers=Save->Version<USiegeSaveGame::UnifiedLaserVersion;
    for(int32 I=0;I<Pads.Num();++I) {
        auto& P=Pads[I];const auto& S=Save->Pads[I];
        P.Kind=S.Kind;P.Level=S.Level;P.Cooldown=S.Cooldown;P.Aim=S.Aim;P.BarrelAim=S.BarrelAim;
        if(LegacyTowers) {
            if(S.Kind==LegacyGiantTower||S.Kind==LegacyFortressTower) P.Kind=FortressTower;
            else if(S.Kind>LegacyFortressTower) --P.Kind;
        }
        P.TowerId=Save->Version>=3?S.TowerId:P.Kind>=0?NextTowerId++:0;
        P.Experience=Save->Version>=3?S.Experience:0;
        P.NextMuzzle=P.Kind>=0?S.NextMuzzle%TowerModels[P.Kind].Muzzles.Num():0;
        if(P.Kind==PulseTower&&Save->Version<USiegeSaveGame::PulseSingleShotVersion) {
            // A barrel that has already fired in the old salvo is finished.
            const int32 NextBarrel=FMath::DivideAndRoundUp(S.NextMuzzle,LegacyPulseShotsPerBarrel);
            P.NextMuzzle=NextBarrel%PulseBarrelCount;
            if(NextBarrel==PulseBarrelCount)P.Cooldown=TowerReload(P.Kind,P.Level);
        }
        P.Health=Save->Version>=9?S.Health:FSiegePad::MaxHealth;
        P.Repairing=Save->Version>=9&&S.Repairing;
        CreateTower(I);
    }
    // Current wave formations can move along the road outside the navigation grid.
    const bool UsesRoadFormation=IsRoadConvoy()||(Save->Version>=10&&Wave>0&&!Stress);
    for(const auto& S:Save->Orcs) {
        const bool bLegacyTank=S.Kind==LegacyTankKind;
        BonusTankWave|=bLegacyTank&&S.Alive;
        FSiegeOrc O;O.Position=FVector2f(S.Position);O.Velocity=FVector2f(S.Velocity);
        O.BurnUntil=Save->Version>=13?S.BurnUntil:0.f;
        O.Health=S.Health;O.Phase=S.Phase;O.Slow=S.Slow;O.Alive=S.Alive;O.Kind=bLegacyTank?1:S.Kind;
        if(IsDesertMission()&&O.Alive&&O.Kind!=2) {
            const float Center=RoadCenter(O.Position.X,GroundRouteAt(O.Position.X,O.Position.Y));
            const float Offset=O.Position.Y-Center;
            if(FMath::Abs(Offset)>DesertRoadHalfWidth)
                O.Position.Y=Center+(O.Kind==FSiegeOrc::KronexKind?0.f:FMath::Clamp(Offset,-222.f,222.f));
        }
        if(Save->Version>=USiegeSaveGame::ArmorVersion) {
            O.HasProtectiveField=S.HasProtectiveField;
            O.TeslaCharge=S.TeslaCharge;
            O.NextStunTime=S.NextStunTime;
        }
        if(O.Kind==FSiegeOrc::KronexKind) {
            O.TravelDistance=S.KronexTravelDistance;
            if(Save->Version>=USiegeSaveGame::KronexWeaponVersion) {
                O.BossMaxHealth=S.BossMaxHealth;
                O.KronexResumeDistance=S.KronexResumeDistance;
                O.KronexTargetTowerId=S.KronexTargetTowerId;
                O.KronexTowersBurned=S.KronexTowersBurned;
                O.KronexWalkBlend=S.KronexWalkBlend;
            } else {
                O.BossMaxHealth=KronexHealth(Wave);
                O.Health=FMath::Min(1.f,O.Health/9000.f)*O.BossMaxHealth;
            }
            if(Save->Version>=USiegeSaveGame::KronexScanVersion) {
                O.KronexScanElapsed=S.KronexScanElapsed;
                O.KronexAimYaw=S.KronexAimYaw;
                O.KronexAimPitch=S.KronexAimPitch;
                O.KronexFiring=S.KronexFiring;
            } else if(O.KronexTargetTowerId==0) {
                O.KronexResumeDistance=O.TravelDistance+FKronexBoss::WalkBetweenScans;
            }
            O.KronexHoldingPosition=O.KronexScanElapsed>0.f||O.KronexTargetTowerId>0||O.StunTimeLeft(GameTime)>0.f;
        }
        if(!UsesRoadFormation&&O.Alive&&O.Kind==0&&O.Position.X<MapEntranceX+Grid*2&&!Walkable(O.Position.X,O.Position.Y,18)) {
            const int32 Route=GroundRouteAt(O.Position.X,O.Position.Y);
            const float LaneOffset=FMath::Clamp(O.Position.Y-RoadCenter(O.Position.X,Route),-105.f,105.f);
            O.Position.X=MapEntranceX+65.f;
            O.Position.Y=RoadCenter(O.Position.X,Route)+LaneOffset;
        }
        O.TankLane=S.TankLane;O.Id=Save->Version>=2?S.Id:Orcs.Num()+1;Orcs.Add(O);
        const int32 Instance=Crowd->AddInstance(FTransform::Identity);
        Crowd->SetCustomDataValue(Instance,0,O.Phase,false);Alive+=O.Alive?1:0;
    }
    if(LastCopterColumn==INDEX_NONE&&LegacyWaveSpawns) {
        // Old saves had no formation. Start the grid at their leading aircraft.
        TArray<FSiegeOrc*> Airborne;
        for(auto& O:Orcs)if(O.Alive&&O.Kind==2)Airborne.Add(&O);
        if(!Airborne.IsEmpty()) {
            Airborne.Sort([](const FSiegeOrc& A,const FSiegeOrc& B) {
                return A.Position.X==B.Position.X?A.Id<B.Id:A.Position.X>B.Position.X;
            });
            const float FirstRowX=Airborne[0]->Position.X;
            for(FSiegeOrc* O:Airborne)PutCopterInFormation(*O,FirstRowX);
        }
    }
    if(Save->Version>=2)for(const auto& S:Save->Effects) {
        // The old machine-gun flash was shared by the Guardian and Tracer.
        if(S.Kind==FSiegeEffect::MachineGunMuzzle)continue;
        // Earlier saves carry a separate short Tesla flash. The restored beam draws it now.
        if((S.Kind==FSiegeEffect::ElectricImpact||S.Kind==FSiegeEffect::VeteranElectricImpact)&&
            S.MaxLife<=FSiegeEffect::LaserImpactLifetime)continue;
        const bool LegacyLaser=Save->Version<6&&(S.Kind==2||S.Kind==3);
        Effects.Add({S.A,S.B,S.Life,S.MaxLife,S.Kind,LegacyLaser?0.f:S.Damage,S.TargetId,S.Radius});
        if(Save->Version>=3){Effects.Last().SourceTowerId=S.SourceTowerId;Effects.Last().VeteranBeam=S.VeteranBeam;}
        if(Save->Version>=6)Effects.Last().RetargetInfantry=S.RetargetInfantry;
        if(Save->Version>=8)Effects.Last().VeteranArtillery=S.VeteranArtillery;
    }
    Corpses->AddInstances(Save->Corpses,false,false,false);
    if(Save->Version>=12)CorpseExpirations=MoveTemp(Save->CorpseExpirations);
    else CorpseExpirations.Init(GameTime+CorpseLifetimeSeconds,Save->Corpses.Num());
    if(Save->Version>=13)CorpseBurnExpirations=MoveTemp(Save->CorpseBurnExpirations);
    else CorpseBurnExpirations.Init(0.f,Save->Corpses.Num());
    for(int32 I=0;I<CorpseBurnExpirations.Num();++I) {
        Corpses->SetCustomDataValue(I,1,CorpseBurnExpirations[I]>0.f?1.f:0.f);
    }
    TankWrecks=MoveTemp(Save->TankWrecks);
    for(auto& Wreck:TankWrecks) {
        Wreck.Transform.SetScale3D(FVector(Wreck.KronexDamageStage==INDEX_NONE?TankScale:KronexScale));
        AddWreckInstances(Wreck);
    }
    KronexDebris=MoveTemp(Save->KronexDebris);
    for(auto& Debris:KronexDebris) {
        Debris.Pose.SetScale3D(FVector(KronexScale));
        Debris.LastTime=GameTime;
    }
    CameraFocus=Save->CameraFocus;CameraOrbit=Save->CameraOrbit;
    CameraZoom=FMath::Clamp(Save->CameraZoom,MinCameraZoom,MaxCameraZoom);
    ClampCameraFocus();
    const FVector Offset=CameraOrbit.Vector()*CameraZoom;
    Camera->SetWorldLocationAndRotation(CameraFocus+Offset,(-Offset).Rotation());
    if(Save->Version>=4)ApplyWeather(Save->RainAmount,Save->SurfaceWetness);
    else {
        const double RainElapsed=WeatherCycleElapsed-DayWeatherSeconds;
        ApplyWeather(FMath::Clamp(RainElapsed/RainBuildUpSeconds,0.0,1.0),
            FMath::Clamp(RainElapsed/SurfaceSoakSeconds,0.0,1.0));
    }
    UpdateCrowd();Crowd->MarkRenderStateDirty();UpdateWeaponFX(0);
    MenuScreen=PauseMenu;MenuConfirm=false;MenuMessage.Empty();Notice=TEXT("Игра загружена.");NoticeTime=3;
    return true;
}
