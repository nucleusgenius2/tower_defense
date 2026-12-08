#include "SiegeAbilities.h"
#include "SiegeWorld.h"

namespace {
using E=ESiegeAbility;

constexpr FSiegeAbilitySpec Specs[]={
    {TEXT("Военная премия"),TEXT("Пассивно: +20% долларов за каждого убитого врага."),E::None,10,0,0,0,0},
    {TEXT("Ремонт в области"),TEXT("Мгновенно восстанавливает башням в области 50% прочности."),E::Bounty,20,32,440,1.2f,.5f},
    {TEXT("Защитное поле"),TEXT("Башни внутри поля получают на 80% меньше урона в течение 12 с."),E::AreaRepair,32,55,470,12,.8f},
    {TEXT("Сброс денег"),TEXT("Немедленно пополняет запас ресурсов на $750."),E::Shield,45,70,0,0,750},
    {TEXT("Остановка времени"),TEXT("На 8 с останавливает движение и атаки всех врагов. Башни продолжают стрелять."),E::SupplyDrop,65,95,0,8,0},
    {TEXT("Артиллерийский удар"),TEXT("Три тяжёлых снаряда накрывают выбранную область и уничтожают Hunter."),E::None,10,26,340,9.10f,2800,3},
    {TEXT("Бомбардировка"),TEXT("Три бомбардировщика Virex сбрасывают семь бомб на выбранную область."),E::Artillery,25,48,560,8.90f,205,7},
    {TEXT("Ядерная ракета"),TEXT("Через 1,4 с наносит мощный урон всей области."),E::Bombardment,45,80,690,3.5f,1850,1,1.4f},
    {TEXT("Удар Чёрного Солнца"),TEXT("Взрывы лучей наносят электрический урон вокруг попадания. После зарядки удары распространяются к краю области."),E::NuclearStrike,65,105,SiegeStrike::SunRadius,SiegeStrike::SunImpact+SiegeStrike::SunDarkenEnd+SiegeStrike::SunHold+SiegeStrike::SunFade,3030,1}
};
static_assert(UE_ARRAY_COUNT(Specs)==SiegeAbilityCount);

bool IsAbility(ESiegeAbility Ability) {
    return uint8(Ability)<uint8(ESiegeAbility::Count);
}

bool InArea(FVector2D Position,FVector2D Center,float Radius) {
    return FVector2D::DistSquared(Position,Center)<=FMath::Square(double(Radius));
}

const FSiegeAbilitySpec& AreaSpec(const FSiegeAbilityArea& Area) {
    // Areas saved before the flight sequences keep their pending impact count and timing.
    static constexpr FSiegeAbilitySpec LegacyArtillery={nullptr,nullptr,E::None,0,0,340,2.f,155,3,.30f};
    static constexpr FSiegeAbilitySpec LegacyBombardment={nullptr,nullptr,E::None,0,0,560,3.f,205,7,.25f};
    static constexpr FSiegeAbilitySpec LegacySun={nullptr,nullptr,E::None,0,0,780,4.3f,415,5,.65f};
    if(!Area.FlightSequence) {
        if(Area.Ability==E::Artillery)return LegacyArtillery;
        if(Area.Ability==E::Bombardment)return LegacyBombardment;
        if(Area.Ability==E::BlackSun)return LegacySun;
    } else if(Area.Ability==E::BlackSun&&!Area.bExpandedSun) {
        using namespace SiegeStrike;
        static constexpr FSiegeAbilitySpec PreviousSun={nullptr,nullptr,E::None,0,0,SunOriginalRadius,
            SunImpact+SunLegacyDarkenEnd+SunHold+SunFade,3030,1};
        return PreviousSun;
    }
    return SiegeAbilitySpec(Area.Ability);
}
}

namespace SiegeStrike {
namespace {
constexpr float BombColumns[]={-.60f,-.37f,-.21f,.02f,.24f,.41f,.64f};
constexpr int32 BomberRows[]={1,0,2,1,0,2,1};

double FlightEase(double Start,double End,double Age) {
    const double T=FMath::Clamp((Age-Start)/(End-Start),0.,1.);
    return T*T*T*(10.+T*(-15.+6.*T));
}

FVector BomberOffset(int32 Plane,double Age) {
    const double Wing=Plane-1;
    const double Inbound=1.-FlightEase(0.,1.30,Age);
    const double Outbound=FlightEase(2.35,BomberExitAge,Age);
    const double Run=Age-2.24;
    const double Lane=SiegeAbilitySpec(E::Bombardment).Radius*.54;
    const double Forward=.92*(Run*(1330.+27.*Run)-950.*Inbound);
    return FVector(Forward-(Plane==1?0.:145.),
        Wing*(Lane+56.*Inbound+100.*Outbound)-155.*Inbound+440.*Outbound,
        (Plane==1?550.:590.)+230.*Inbound+415.*Outbound);
}
}

bool HasSequence(E Ability) {
    return Ability==E::Artillery||Ability==E::Bombardment||Ability==E::BlackSun;
}

int32 BombPlane(int32 Index) { return BomberRows[Index]; }

FTransform BomberTransform(FVector Ground,int32 Plane,float Age) {
    constexpr double Step=.025;
    const FVector Center=BomberOffset(Plane,Age);
    const FVector Before=BomberOffset(Plane,Age-Step),After=BomberOffset(Plane,Age+Step);
    const FVector Direction=After-Before;
    const FVector Acceleration=(After-2.*Center+Before)/FMath::Square(Step);
    const FVector Right(FVector::CrossProduct(FVector::UpVector,Direction).GetSafeNormal());
    FRotator Flight=Direction.Rotation();
    Flight.Roll=FMath::RadiansToDegrees(FMath::Atan((Acceleration|Right)/980.))*.32;
    return FTransform(Flight,Ground+Center,FVector(3.8));
}

FVector2D Target(E Ability,FVector2D Center,int32 Index) {
    const float Radius=SiegeAbilitySpec(Ability).Radius;
    if(Ability==E::Artillery) {
        const double Angle=-2.46+UE_TWO_PI*Index/3.;
        return Center+FVector2D(FMath::Cos(Angle),FMath::Sin(Angle))*(.34*Radius);
    }
    if(Ability==E::Bombardment)return Center+FVector2D(BombColumns[Index],(BombPlane(Index)-1)*.54f)*Radius;
    return Center;
}

float ImpactRadius(E Ability,int32 Index) {
    const float Radius=SiegeAbilitySpec(Ability).Radius;
    if(Ability==E::BlackSun)return Radius;
    if(Ability==E::Artillery)return .90f*Radius;
    const float Offset=Target(Ability,FVector2D::ZeroVector,Index).Size();
    return FMath::Min(Radius-Offset,Radius*.55f);
}

float SunCoreRadius(float Charge) { return FMath::Lerp(42.f,260.f,FMath::SmoothStep(0.f,.88f,Charge)); }

FVector2D SunBeamContact(FVector2D Center,float Charge,int32 Beam,float& Strength) {
    const float Core=SunCoreRadius(Charge);
    const float Radius=FMath::Lerp(SunOriginalRadius,Core,FMath::SmoothStep(.08f,.94f,Charge));
    const float Fade=FMath::Clamp(Charge/.44f,0.f,1.f);
    Strength=Fade*Fade*Fade*(Fade*(Fade*6.f-15.f)+10.f)*FMath::SmoothStep(0.f,61.f,Radius-Core);
    const double Angle=UE_TWO_PI*(Beam/double(SunBeamCount)+1.15*Charge);
    return Center+FVector2D(FMath::Cos(Angle),FMath::Sin(Angle))*Radius;
}

float SunRayLaunch(int32 Ray) { return SunImpact+SunFirstRayDelay+Ray*SunRayInterval; }

float SunRayHit(int32 Ray) {
    const float Travel=Ray<SunInnerRayCount
        ?FMath::Lerp(.62f,.92f,Ray/float(SunInnerRayCount-1))
        :FMath::Lerp(.92f,SunOuterTravel,(Ray-SunInnerRayCount+1)/float(SunGroundRayCount-SunInnerRayCount));
    return SunRayLaunch(Ray)+Travel;
}

FVector2D SunRayTarget(FVector2D Center,int32 Ray) {
    const double Angle=Ray*2.3999632297+FMath::Sin(Center.X*.012+Center.Y*.019)*UE_PI;
    const double InnerStart=.077*FMath::Square(double(SunOriginalRadius));
    const double InnerEnd=.92*FMath::Square(double(SunOriginalRadius));
    const double RadiusSquared=Ray<SunInnerRayCount
        ?FMath::Lerp(InnerStart,InnerEnd,Ray/double(SunInnerRayCount-1))
        :FMath::Lerp(InnerEnd,FMath::Square(double(SunRadius)),
            (Ray-SunInnerRayCount+1)/double(SunGroundRayCount-SunInnerRayCount));
    return Center+FVector2D(FMath::Cos(Angle),FMath::Sin(Angle))*FMath::Sqrt(RadiusSquared);
}

FVector SunAirDirection(int32 Ray) {
    const double Angle=Ray*2.3999632297;
    const double Elevation=FMath::Lerp(.16,.97,double(Ray/float(SunAirRayCount-1)));
    const double Horizontal=FMath::Sqrt(1.-Elevation*Elevation);
    return FVector(FMath::Cos(Angle)*Horizontal,FMath::Sin(Angle)*Horizontal,Elevation);
}

float ImpactTime(const FSiegeAbilityArea& Area,int32 Index) {
    if(Area.FlightSequence) {
        if(Area.Ability==E::Artillery)return ShellFlight+Index*ShellSalvoInterval;
        if(Area.Ability==E::Bombardment)return 2.22f+Index*.125f;
        if(Area.Ability==E::BlackSun)return SunImpact;
    }
    return (Index+1)*AreaSpec(Area).ImpactInterval;
}

float Duration(const FSiegeAbilityArea& Area) { return AreaSpec(Area).Duration; }
float AreaRadius(const FSiegeAbilityArea& Area) { return AreaSpec(Area).Radius; }
}

const FSiegeAbilitySpec& SiegeAbilitySpec(ESiegeAbility Ability) {
    check(IsAbility(Ability));
    return Specs[int32(Ability)];
}

const FSiegeLearnedAbility* FSiegeAbilityProgress::Find(ESiegeAbility Ability) const {
    return Learned.FindByPredicate([Ability](const auto& Item){return Item.Ability==Ability;});
}

int32 FSiegeAbilityProgress::AvailableXP(int32 Kills) const {
    for(const auto& Item:Learned)
        if(!Item.bLearnedForTesting)Kills-=SiegeAbilitySpec(Item.Ability).Cost;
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
        const bool MissingPrerequisite=!Item.bLearnedForTesting&&Spec.Previous!=E::None&&!Seen.Contains(Spec.Previous);
        if(MissingPrerequisite||!FMath::IsFinite(Item.ReadyAt)||
           Item.ReadyAt<0.f||Item.ReadyAt>GameTime+Spec.Cooldown||(Spec.Cooldown==0.f&&Item.ReadyAt!=0.f))return false;
        Seen.Add(Item.Ability);
    }
    Seen.Reset();
    for(const auto& Area:Areas) {
        if(!IsAbility(Area.Ability)||!Find(Area.Ability)||Seen.Contains(Area.Ability))return false;
        if(Area.FlightSequence&&!SiegeStrike::HasSequence(Area.Ability))return false;
        const auto& Spec=AreaSpec(Area);
        if(Spec.Radius<=0.f||Area.Center.ContainsNaN()||Area.Center.GetAbsMax()>30000.||
           !FMath::IsFinite(Area.StartedAt)||Area.StartedAt<0.f||Area.StartedAt>GameTime||
           Area.ImpactsDone<0||Area.ImpactsDone>Spec.Impacts||Area.CuesPlayed<0||Area.CuesPlayed>7||
           Area.SunGroundContacts<0||Area.SunGroundContacts>SiegeStrike::SunRayCount(Area)||
           (Area.bExpandedSun&&(!Area.FlightSequence||Area.Ability!=E::BlackSun))||
           Area.SunBeamBursts<0||Area.SunBeamBursts>SiegeStrike::SunBeamBurstCount)return false;
        Seen.Add(Area.Ability);
    }
    return AvailableXP(Kills)>=0;
}

bool ASiegeGameMode::CanLearnAbility(ESiegeAbility Ability) const {
    if(!IsAbility(Ability)||Finished||MenuOpen||AbilityProgress.Find(Ability))return false;
    if(UsesTestRules())return true;
    const auto& Spec=SiegeAbilitySpec(Ability);
    return (Spec.Previous==E::None||AbilityProgress.Find(Spec.Previous))&&AbilityProgress.AvailableXP(Kills)>=Spec.Cost;
}

bool ASiegeGameMode::LearnAbility(ESiegeAbility Ability) {
    if(!CanLearnAbility(Ability))return false;
    AbilityProgress.Learned.Add({Ability,0.f,UsesTestRules()});
    AbilityLearnedAt=GetWorld()->GetRealTimeSeconds();
    return true;
}

void ASiegeGameMode::CancelAbilityInput() {
    AbilityMenuOpen=false;
    AimedAbility=E::None;
    DrawStrikeReticle(E::None,FVector2D::ZeroVector);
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
    if(Spec.Radius>0.f) {
        auto& Area=AbilityProgress.Areas.Emplace_GetRef(FSiegeAbilityArea{Ability,Center,GameTime,0,SiegeStrike::HasSequence(Ability)});
        Area.bExpandedSun=Ability==E::BlackSun;
    }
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
        const auto& Spec=AreaSpec(Area);
        const float Age=GameTime-Area.StartedAt;
        if(Area.FlightSequence&&Area.Ability==E::Bombardment) {
            while(Area.CuesPlayed<Spec.Impacts) {
                const int32 Index=Area.CuesPlayed;
                const float Release=SiegeStrike::ImpactTime(Area,Index)-SiegeStrike::BombFlight;
                if(Age<Release)break;
                if(Age-Release<.18f) {
                    const auto Plane=SiegeStrike::BomberTransform(WorldAt(Area.Center.X,Area.Center.Y,15.f),
                        SiegeStrike::BombPlane(Index),Release);
                    PlayCombatSound(BombReleaseSound,Plane.TransformPosition(StrikeBomberHardpoints[2]),.51f);
                }
                ++Area.CuesPlayed;
            }
        } else if(Area.FlightSequence&&Area.Ability==E::BlackSun) {
            using namespace SiegeStrike;
            if(Age<SunCharge) {
                const int32 Cue=FMath::FloorToInt(Age/1.8f);
                if(Cue>=Area.CuesPlayed) {
                    PlayCombatSound(BlackSunChargeSound,WorldAt(Area.Center.X,Area.Center.Y,180.f),.74f);
                    Area.CuesPlayed=Cue+1;
                }
            }
            SpawnSunBeamBursts(Area,Age);
            while(Area.SunGroundContacts<SunRayCount(Area)) {
                const int32 Ray=Area.SunGroundContacts;
                const float ContactAge=SunRayHit(Ray);
                if(Age<ContactAge)break;
                ++Area.SunGroundContacts;
                const FVector Position=SunRayContact(Area.Center,Ray);
                SpawnSunContact(Position,Ray,false);
                if(Ray%3==0)SpawnGroundCrater(Position,57.f);
                if(Area.bExpandedSun)ApplySunBlastDamage(Area,FVector2D(Position),SunGroundSplashRadius,.55f);
            }
        }
        while(Area.ImpactsDone<Spec.Impacts&&Age>=SiegeStrike::ImpactTime(Area,Area.ImpactsDone)) {
            ImpactAbility(Area,Area.ImpactsDone);
            ++Area.ImpactsDone;
        }
    }
    AbilityProgress.Areas.RemoveAll([this](const auto& Area) {
        return GameTime-Area.StartedAt>=SiegeStrike::Duration(Area);
    });
}

void ASiegeGameMode::SpawnSunBeamBursts(FSiegeAbilityArea& Area,float Age,bool bVioletPreview) {
    using namespace SiegeStrike;
    while(Area.SunBeamBursts<SunBeamBurstCount) {
        const int32 Burst=Area.SunBeamBursts;
        const float ContactAge=SunBeamImpactTime(Burst);
        if(Age<ContactAge)break;
        ++Area.SunBeamBursts;
        for(int32 Beam=0;Beam<SunBeamCount;++Beam) {
            float Strength;
            const auto At=SunBeamContact(Area.Center,ContactAge/SunCharge,Beam,Strength);
            if(Strength>.003f) {
                const FVector Position=WorldAt(At.X,At.Y,12.f);
                SpawnSunContact(Position,Burst+Beam,true,Strength,bVioletPreview);
                if(bVioletPreview&&Beam==Burst%SunBeamCount&&!BlackSunOverheadExplosionSounds.IsEmpty()) {
                    if(PlayBlackSunPreviewExplosion(BlackSunOverheadExplosionSounds[BlackSunNextOverheadSound],Position,.72f))
                        BlackSunNextOverheadSound=(BlackSunNextOverheadSound+1)%BlackSunOverheadExplosionSounds.Num();
                }
                if(!bVioletPreview&&Area.bExpandedSun)ApplySunBlastDamage(Area,At,SunOrbitalSplashRadius,.50f);
            }
        }
    }
}

void ASiegeGameMode::ApplySunBlastDamage(const FSiegeAbilityArea& Area,FVector2D Center,float Radius,float PowerScale) {
    const auto& Spec=AreaSpec(Area);
    for(int32 I=0;I<Orcs.Num();++I) {
        if(!Orcs[I].Alive)continue;
        const FVector2D At(Orcs[I].Position);
        if(InArea(At,Center,Radius)&&InArea(At,Area.Center,Spec.Radius))
            ApplyEnemyDamage(I,Spec.Power*PowerScale,ESiegeDamageType::Electric);
    }
}

void ASiegeGameMode::ImpactAbility(const FSiegeAbilityArea& Area,int32 Impact) {
    const auto& Spec=AreaSpec(Area);
    const bool Scattered=Area.Ability==E::Artillery||Area.Ability==E::Bombardment;
    FVector2D Center=Area.Center;
    float Radius=Spec.Radius;
    if(Area.FlightSequence) {
        Center=SiegeStrike::Target(Area.Ability,Area.Center,Impact);
        Radius=Area.Ability==E::BlackSun?Spec.Radius:SiegeStrike::ImpactRadius(Area.Ability,Impact);
    } else if(Scattered&&Impact>0) {
        const double Angle=2.*PI*(Impact-1)/(Spec.Impacts-1);
        Center+=FVector2D(FMath::Cos(Angle),FMath::Sin(Angle))*Spec.Radius*.49;
        Radius*=.51f;
    } else if(Area.Ability==E::Bombardment) {
        Radius*=.7f;
    }

    const FVector Position=WorldAt(Center.X,Center.Y,12);
    switch(Area.Ability) {
    case E::Artillery: SpawnGroundCrater(Position,108.f); break;
    case E::Bombardment: SpawnGroundCrater(Position,Impact%3==0?102.f:82.f); break;
    case E::BlackSun: SpawnGroundCrater(Position,Impact==0?184.f:120.f); break;
    case E::NuclearStrike: SpawnGroundCrater(Position,215.f); break;
    default: break;
    }
    if(Area.Ability==E::NuclearStrike) {
        SpawnCombatExplosion(VeteranArtilleryExplosion,Position,2.3f);
        SpawnCombatExplosion(ArtilleryGroundWave,Position);
        PlayCombatSound(ArtilleryImpactSound,Position,1.f);
    } else if(Area.Ability==E::BlackSun) {
        if(Area.FlightSequence) {
            PlayCombatSound(BlackSunImpactSound,Position,1.f);
            SpawnArtilleryDust(Position,0.f,true);
            if(Area.bExpandedSun) {
                ApplySunBlastDamage(Area,Center,SiegeStrike::SunCoreRadius(1.f)+75.f,1.f);
                return;
            }
        } else PlayCombatSound(ElectricImpactSound,Position,.85f);
    } else if(Area.FlightSequence&&Scattered) {
        SpawnSupportImpact(Area.Ability,Position,Impact);
    } else {
        SpawnCombatExplosion(Area.Ability==E::Artillery?ArtilleryExplosion.Get():CopterMissileFireball.Get(),Position);
        PlayCombatSound(ArtilleryImpactSound,Position,.72f);
    }
    const float Damage=Spec.Power*(Area.Ability==E::BlackSun?1.f+.23f*Impact:1.f);
    for(int32 I=0;I<Orcs.Num();++I) {
        const FVector2D At(Orcs[I].Position);
        if(!Orcs[I].Alive||!InArea(At,Center,Radius))continue;
        if(Area.FlightSequence&&Area.Ability==E::Artillery&&!InArea(At,Area.Center,Spec.Radius))continue;
        ApplyEnemyDamage(I,Damage,Area.Ability==E::BlackSun?ESiegeDamageType::Electric:ESiegeDamageType::Powerful);
    }
}
