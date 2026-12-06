#include "SiegeAbilities.h"
#include "SiegeWorld.h"

namespace {
using E=ESiegeAbility;

constexpr FSiegeAbilitySpec Specs[]={
    {TEXT("Военная премия"),TEXT("Премия"),TEXT("Пассивно: +20% долларов за каждого убитого врага."),E::None,10,0,0,0,0},
    {TEXT("Ремонт в области"),TEXT("Ремонт"),TEXT("Мгновенно восстанавливает башням в области 50% прочности."),E::Bounty,20,32,440,1.2f,.5f},
    {TEXT("Защитное поле"),TEXT("Поле"),TEXT("Башни внутри поля получают на 80% меньше урона в течение 12 с."),E::AreaRepair,32,55,470,12,.8f},
    {TEXT("Сброс денег"),TEXT("Сброс"),TEXT("Немедленно пополняет запас ресурсов на $750."),E::Shield,45,70,0,0,750},
    {TEXT("Остановка времени"),TEXT("Стоп"),TEXT("На 8 с останавливает движение и атаки всех врагов. Башни продолжают стрелять."),E::SupplyDrop,65,95,0,8,0},
    {TEXT("Артиллерийский удар"),TEXT("Артудар"),TEXT("Три артиллерийских попадания по выбранной области."),E::None,10,26,340,2.0f,155,3,.30f},
    {TEXT("Бомбардировка"),TEXT("Бомбы"),TEXT("Серия из семи взрывов накрывает широкую область."),E::Artillery,25,48,560,3.0f,205,7,.25f},
    {TEXT("Ядерная ракета"),TEXT("Ракета"),TEXT("Через 1,4 с наносит мощный урон всей области."),E::Bombardment,45,80,690,3.5f,1850,1,1.4f},
    {TEXT("Удар Чёрного Солнца"),TEXT("Солнце"),TEXT("Пять импульсов обрушиваются на область. Урон растёт с каждым импульсом."),E::NuclearStrike,65,105,780,4.3f,415,5,.65f}
};
static_assert(UE_ARRAY_COUNT(Specs)==SiegeAbilityCount);

bool IsAbility(ESiegeAbility Ability) {
    return uint8(Ability)<uint8(ESiegeAbility::Count);
}

bool InArea(FVector2D Position,FVector2D Center,float Radius) {
    return FVector2D::DistSquared(Position,Center)<=FMath::Square(double(Radius));
}
}

const FSiegeAbilitySpec& SiegeAbilitySpec(ESiegeAbility Ability) {
    check(IsAbility(Ability));
    return Specs[int32(Ability)];
}

const FSiegeLearnedAbility* FSiegeAbilityProgress::Find(ESiegeAbility Ability) const {
    return Learned.FindByPredicate([Ability](const auto& Item){return Item.Ability==Ability;});
}

int32 FSiegeAbilityProgress::AvailableXP(int32 Kills) const {
    for(const auto& Item:Learned) Kills-=SiegeAbilitySpec(Item.Ability).Cost;
    return Kills;
}

bool FSiegeAbilityProgress::IsValid(float GameTime,int32 Kills) const {
    if(Learned.Num()>SiegeAbilityCount||Areas.Num()>SiegeAbilityCount||
       !FMath::IsFinite(TimeStopUntil)||TimeStopUntil<0.f||TimeStopUntil>GameTime+SiegeAbilitySpec(E::TimeStop).Duration||
       (TimeStopUntil>0.f&&!Find(E::TimeStop)))return false;
    TSet<ESiegeAbility> Seen;
    for(const auto& Item:Learned) {
        if(!IsAbility(Item.Ability)||Seen.Contains(Item.Ability))return false;
        const auto& Spec=SiegeAbilitySpec(Item.Ability);
        if((Spec.Previous!=E::None&&!Seen.Contains(Spec.Previous))||!FMath::IsFinite(Item.ReadyAt)||
           Item.ReadyAt<0.f||Item.ReadyAt>GameTime+Spec.Cooldown||(Spec.Cooldown==0.f&&Item.ReadyAt!=0.f))return false;
        Seen.Add(Item.Ability);
    }
    Seen.Reset();
    for(const auto& Area:Areas) {
        if(!IsAbility(Area.Ability)||!Find(Area.Ability)||Seen.Contains(Area.Ability))return false;
        const auto& Spec=SiegeAbilitySpec(Area.Ability);
        if(Spec.Radius<=0.f||Area.Center.ContainsNaN()||Area.Center.GetAbsMax()>30000.||
           !FMath::IsFinite(Area.StartedAt)||Area.StartedAt<0.f||Area.StartedAt>GameTime||
           Area.ImpactsDone<0||Area.ImpactsDone>Spec.Impacts)return false;
        Seen.Add(Area.Ability);
    }
    return AvailableXP(Kills)>=0;
}

bool ASiegeGameMode::CanLearnAbility(ESiegeAbility Ability) const {
    if(!IsAbility(Ability)||Finished||MenuOpen||AbilityProgress.Find(Ability))return false;
    const auto& Spec=SiegeAbilitySpec(Ability);
    return (Spec.Previous==E::None||AbilityProgress.Find(Spec.Previous))&&AbilityProgress.AvailableXP(Kills)>=Spec.Cost;
}

bool ASiegeGameMode::LearnAbility(ESiegeAbility Ability) {
    if(!CanLearnAbility(Ability))return false;
    AbilityProgress.Learned.Add({Ability,0.f});
    AbilityLearnedAt=GetWorld()->GetRealTimeSeconds();
    return true;
}

void ASiegeGameMode::CancelAbilityInput() {
    AbilityMenuOpen=false;
    AimedAbility=E::None;
}

void ASiegeGameMode::SelectAbility(ESiegeAbility Ability) {
    const auto* Learned=AbilityProgress.Find(Ability);
    if(!Learned||Finished||MenuOpen||Learned->ReadyAt>GameTime)return;
    const auto& Spec=SiegeAbilitySpec(Ability);
    if(Spec.Cooldown<=0.f)return;
    const bool WasAiming=AimedAbility==Ability;
    CancelAbilityInput();
    SetTowerCommand(ESiegeTowerCommand::None);
    CancelPlacement();
    Selected=INDEX_NONE;
    if(WasAiming)return;
    if(Spec.Radius>0.f)AimedAbility=Ability;
    else CastAbility(Ability);
}

bool ASiegeGameMode::CastAbility(ESiegeAbility Ability,FVector2D Center) {
    if(!IsAbility(Ability)||Finished||MenuOpen)return false;
    auto* Learned=AbilityProgress.Learned.FindByPredicate([Ability](const auto& Item){return Item.Ability==Ability;});
    const auto& Spec=SiegeAbilitySpec(Ability);
    if(!Learned||Spec.Cooldown<=0.f||Learned->ReadyAt>GameTime)return false;
    if(Spec.Radius>0.f&&(Center.ContainsNaN()||FMath::Abs(Center.X-TerrainCenterX)>TerrainRadius||
       FMath::Abs(Center.Y)>TerrainRadius))return false;

    Learned->ReadyAt=GameTime+Spec.Cooldown;
    CancelAbilityInput();
    if(Spec.Radius>0.f)AbilityProgress.Areas.Add({Ability,Center,GameTime,0});
    switch(Ability) {
    case E::AreaRepair:
        for(auto& Pad:Pads) {
            if(Pad.Kind<0||!InArea(FVector2D(Pad.Position),Center,Spec.Radius))continue;
            Pad.Health=FMath::Min(FSiegePad::MaxHealth,Pad.Health+FSiegePad::MaxHealth*Spec.Power);
            if(Pad.Health>=FSiegePad::MaxHealth)Pad.Repairing=false;
        }
        break;
    case E::SupplyDrop:
        Gold+=FMath::RoundToInt(Spec.Power);
        Notice=FString::Printf(TEXT("Подкрепление прибыло: +$%.0f"),Spec.Power);
        NoticeTime=2.5f;
        break;
    case E::TimeStop:
        AbilityProgress.TimeStopUntil=GameTime+Spec.Duration;
        StopKronexBeamAudio();
        break;
    default:
        break;
    }
    return true;
}

float ASiegeGameMode::ShieldDamageMultiplier(const FSiegePad& Pad) const {
    const auto* Shield=AbilityProgress.Areas.FindByPredicate([](const auto& Area){return Area.Ability==E::Shield;});
    const auto& Spec=SiegeAbilitySpec(E::Shield);
    if(Shield&&GameTime<Shield->StartedAt+Spec.Duration&&InArea(FVector2D(Pad.Position),Shield->Center,Spec.Radius))
        return 1.f-Spec.Power;
    return 1.f;
}

void ASiegeGameMode::UpdateAbilities() {
    for(auto& Area:AbilityProgress.Areas) {
        const auto& Spec=SiegeAbilitySpec(Area.Ability);
        const float Age=GameTime-Area.StartedAt;
        while(Area.ImpactsDone<Spec.Impacts&&Age>=(Area.ImpactsDone+1)*Spec.ImpactInterval) {
            ImpactAbility(Area,Area.ImpactsDone);
            ++Area.ImpactsDone;
        }
    }
    AbilityProgress.Areas.RemoveAll([this](const auto& Area) {
        return GameTime-Area.StartedAt>=SiegeAbilitySpec(Area.Ability).Duration;
    });
}

void ASiegeGameMode::ImpactAbility(const FSiegeAbilityArea& Area,int32 Impact) {
    const auto& Spec=SiegeAbilitySpec(Area.Ability);
    const bool Scattered=Area.Ability==E::Artillery||Area.Ability==E::Bombardment;
    FVector2D Center=Area.Center;
    float Radius=Spec.Radius;
    if(Scattered&&Impact>0) {
        const double Angle=2.*PI*(Impact-1)/(Spec.Impacts-1);
        Center+=FVector2D(FMath::Cos(Angle),FMath::Sin(Angle))*Spec.Radius*.49;
        Radius*=.51f;
    } else if(Area.Ability==E::Bombardment) {
        Radius*=.7f;
    }

    const FVector Position=WorldAt(Center.X,Center.Y,12);
    if(Area.Ability==E::NuclearStrike) {
        SpawnCombatExplosion(VeteranArtilleryExplosion,Position,2.3f);
        SpawnCombatExplosion(ArtilleryGroundWave,Position,2.f);
        PlayCombatSound(ArtilleryImpactSound,Position,1.f);
    } else if(Area.Ability==E::BlackSun) {
        PlayCombatSound(ElectricImpactSound,Position,.85f);
    } else {
        SpawnCombatExplosion(Area.Ability==E::Artillery?ArtilleryExplosion.Get():CopterMissileFireball.Get(),Position);
        PlayCombatSound(ArtilleryImpactSound,Position,.72f);
    }
    const float Damage=Spec.Power*(Area.Ability==E::BlackSun?1.f+.23f*Impact:1.f);
    for(int32 I=0;I<Orcs.Num();++I) {
        if(Orcs[I].Alive&&InArea(FVector2D(Orcs[I].Position),Center,Radius))
            ApplyEnemyDamage(I,Damage,Area.Ability==E::BlackSun?ESiegeDamageType::Electric:ESiegeDamageType::Powerful);
    }
}
