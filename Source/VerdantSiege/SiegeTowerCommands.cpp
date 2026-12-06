#include "SiegeWorld.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/PlayerController.h"

namespace {
int32 TowerInvestment(const FSiegePad& Pad) {
    const int32 PaidUpgradeLevels=Pad.Level*(Pad.Level-1)/2;
    return ASiegeGameMode::TowerCost(Pad.Kind)+ASiegeGameMode::UpgradeCost(1)*PaidUpgradeLevels;
}
}

int32 ASiegeGameMode::SaleRefund(const FSiegePad& Pad) {
    return TowerInvestment(Pad)*60/100;
}

float ASiegeGameMode::RepairSeconds(const FSiegePad& Pad) {
    return (1.f-Pad.Health/FSiegePad::MaxHealth)*FullRepairSeconds;
}

int32 ASiegeGameMode::RepairCost(const FSiegePad& Pad) {
    const double MissingHealth=FSiegePad::MaxHealth-double(Pad.Health);
    return FMath::CeilToInt(MissingHealth*TowerInvestment(Pad)/(2.0*FSiegePad::MaxHealth));
}

FVector ASiegeGameMode::TowerStatusAnchor(const FSiegePad& Pad) {
    double Top=Pad.Position.Z;
    for(const auto* Part:Pad.Parts)Top=FMath::Max(Top,Part->Bounds.GetBox().Max.Z);
    return FVector(Pad.Position.X,Pad.Position.Y,Top+16);
}

void ASiegeGameMode::SetTowerCommand(ESiegeTowerCommand Command) {
    if(Command!=ESiegeTowerCommand::None) {
        if(Finished||MenuOpen)return;
        CancelAbilityInput();
        CancelPlacement();
        Selected=INDEX_NONE;
    }
    if(TowerCommand==Command)return;
    TowerCommand=Command;
    TowerCommandStart=GetWorld()->GetRealTimeSeconds();
    if(auto* PC=GetWorld()->GetFirstPlayerController())
        PC->CurrentMouseCursor=Command==ESiegeTowerCommand::None?PC->DefaultMouseCursor.GetValue():EMouseCursor::None;
}

void ASiegeGameMode::ApplyTowerCommand(int32 Pad) {
    const ESiegeTowerCommand Command=TowerCommand;
    SetTowerCommand(ESiegeTowerCommand::None);
    if(Command==ESiegeTowerCommand::Sell)Sell(Pad);
    else if(Command==ESiegeTowerCommand::Repair)Repair(Pad);
}

void ASiegeGameMode::Sell(int32 Pad) {
    if(!Pads.IsValidIndex(Pad)||Finished||Pads[Pad].Kind<0)return;
    const FSiegePad& Tower=Pads[Pad];
    const int32 Refund=SaleRefund(Tower);
    if(!UsesTestRules())Gold+=Refund;
    AddCombatNumber(TowerStatusAnchor(Tower),0,Refund);
    ClearTower(Pad);
}

bool ASiegeGameMode::Repair(int32 Pad) {
    if(!Pads.IsValidIndex(Pad)||Finished)return false;
    FSiegePad& Tower=Pads[Pad];
    if(Tower.Kind<0||Tower.Repairing||Tower.Health>=FSiegePad::MaxHealth)return false;
    const int32 Cost=RepairCost(Tower);
    if(!CanAfford(Cost)) {
        Notice=TEXT("Недостаточно долларов для ремонта.");
        NoticeTime=2;
        return false;
    }
    if(!UsesTestRules())Gold-=Cost;
    Tower.Repairing=true;
    return true;
}

void ASiegeGameMode::ClearTower(int32 Pad) {
    FSiegePad& Tower=Pads[Pad];
    const int32 TowerId=Tower.TowerId;
    const bool WasFlamethrower=Tower.Kind==FlamethrowerTower;
    if(TowerId>0) {
        if(const auto* Beam=Effects.FindByPredicate([TowerId](const FSiegeEffect& Effect) {
            return Effect.SourceTowerId==TowerId&&(Effect.IsSustainedLaser()||Effect.Kind==13);
        }))FadeEnergyImpact(*Beam,Beam->MaxLife-Beam->Life,0.f);
        Effects.RemoveAllSwap([TowerId](const FSiegeEffect& Effect) {
            return Effect.SourceTowerId==TowerId&&
                (Effect.IsSustainedLaser()||Effect.Kind==FSiegeEffect::Flamethrower||Effect.Kind==13);
        });
    }
    const FVector Position=Tower.Position;
    Tower.Kind=INDEX_NONE;
    CreateTower(Tower);
    Tower=FSiegePad{};
    Tower.Position=Position;
    if(Selected==Pad)Selected=INDEX_NONE;
    if(WasFlamethrower)DrawFlamethrowers();
}

void ASiegeGameMode::UpdateTowerHealth(float Dt) {
    constexpr float RepairPerSecond=FSiegePad::MaxHealth/FullRepairSeconds;
    for(FSiegePad& Tower:Pads) {
        if(Tower.Kind<0||!Tower.Repairing)continue;
        Tower.Health+=RepairPerSecond*Dt;
        if(Tower.Health>=FSiegePad::MaxHealth-.01f) {
            Tower.Health=FSiegePad::MaxHealth;
            Tower.Repairing=false;
        }
    }
}
