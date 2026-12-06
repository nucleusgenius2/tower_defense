#include "SiegeWorld.h"
#include "SiegeHUDStyle.h"
#include "Engine/Texture2D.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace {
using E=ESiegeAbility;
}

void ASiegeGameMode::VerifyAbilities(TFunctionRef<void(const TCHAR*,bool)> Check) {
    const float PreviousTime=GameTime;
    Reset();
    GameTime=20.f;
    Kills=9;
    Check(TEXT("abilities require experience and cannot skip a prerequisite"),!LearnAbility(E::Bounty)&&!LearnAbility(E::NuclearStrike));
    Kills=10;
    const int32 PreviousGold=Gold;
    const bool BountyLearned=LearnAbility(E::Bounty);
    SpawnHorde(1,true);
    Damage(0,10000.f,0);
    Check(TEXT("first defense skill adds 20 percent to kill gold and leaves one XP"),BountyLearned&&Gold==PreviousGold+60&&
        AbilityProgress.AvailableXP(Kills)==1&&!LearnAbility(E::Bounty)&&!CastAbility(E::Bounty));
    UpdateCrowd();

    Kills=600;
    Check(TEXT("attack starts independently and both branches unlock in order"),LearnAbility(E::Artillery)&&!LearnAbility(E::Shield)&&
        LearnAbility(E::AreaRepair)&&LearnAbility(E::Shield)&&LearnAbility(E::SupplyDrop)&&LearnAbility(E::TimeStop)&&
        LearnAbility(E::Bombardment)&&LearnAbility(E::NuclearStrike)&&LearnAbility(E::BlackSun));
    Build(0,0);Build(5,0);
    Pads[0].Health=600.f;Pads[0].Repairing=true;
    Pads[5].Health=300.f;
    const FVector2D Tower(Pads[0].Position);
    Check(TEXT("area repair restores only nearby towers and clears completed repairs"),CastAbility(E::AreaRepair,Tower)&&
        Pads[0].Health==FSiegePad::MaxHealth&&!Pads[0].Repairing&&Pads[5].Health==300.f);
    Check(TEXT("protective field reduces damage only inside the area"),CastAbility(E::Shield,Tower)&&
        FMath::IsNearlyEqual(ShieldDamageMultiplier(Pads[0]),.2f,UE_KINDA_SMALL_NUMBER)&&ShieldDamageMultiplier(Pads[5])==1.f);
    const int32 BeforeSupply=Gold;
    Check(TEXT("supply drop grants money once per cooldown"),CastAbility(E::SupplyDrop)&&!CastAbility(E::SupplyDrop)&&Gold==BeforeSupply+750);

    SpawnHorde(2,true);
    Orcs[0].Position={2200.f,RoadCenter(2200.f)};
    Orcs[1].Position={3800.f,RoadCenter(3800.f)};
    Orcs[1].Kind=2;
    const FVector2f Infantry=Orcs[0].Position,Copter=Orcs[1].Position;
    const bool Stopped=CastAbility(E::TimeStop);
    Simulate(.025f);
    Check(TEXT("time stop freezes ground and air movement"),Stopped&&Orcs[0].Position==Infantry&&Orcs[1].Position==Copter);

    const FVector2D Target(Infantry);
    const bool Queued=CastAbility(E::Artillery,Target)&&CastAbility(E::Bombardment,Target)&&
        CastAbility(E::NuclearStrike,Target)&&CastAbility(E::BlackSun,Target);
    GameTime+=.31f;
    UpdateAbilities();
    Check(TEXT("initial area impact affects nearby targets and spares distant aircraft"),Queued&&!Orcs[0].Alive&&Orcs[1].Alive);
    UpdateCrowd();

    FString IsolatedRoot;
    if(FParse::Value(FCommandLine::Get(),TEXT("SiegeSaveDir="),IsolatedRoot)) {
        const FString Path=SaveSlotPath(3);
        if(!Path.IsEmpty()&&!IFileManager::Get().FileExists(*Path)) {
            const bool Loaded=SaveSlot(3)&&LoadSlot(3);
            const auto* Artillery=AbilityProgress.Areas.FindByPredicate([](const auto& Area){return Area.Ability==E::Artillery;});
            Check(TEXT("saving preserves study order, cooldowns, shield, freeze and pending impacts"),Loaded&&
                AbilityProgress.Learned.Num()==SiegeAbilityCount&&AbilityProgress.Learned[1].Ability==E::Artillery&&
                EnemiesStopped()&&!CastAbility(E::SupplyDrop)&&Artillery&&Artillery->ImpactsDone==1&&
                FMath::IsNearlyEqual(ShieldDamageMultiplier(Pads[0]),.2f,UE_KINDA_SMALL_NUMBER));
            IFileManager::Get().Delete(*Path);
        } else Check(TEXT("abilities save uses an isolated free slot"),false);
    }
    GameTime=21.45f;
    UpdateAbilities();
    const auto Impacts=[this](E Skill) {
        const auto* Area=AbilityProgress.Areas.FindByPredicate([Skill](const auto& Item){return Item.Ability==Skill;});
        return Area?Area->ImpactsDone:0;
    };
    Check(TEXT("all four attacks advance on their own impact schedule"),Impacts(E::Artillery)==3&&
        Impacts(E::Bombardment)==5&&Impacts(E::NuclearStrike)==1&&Impacts(E::BlackSun)==2);
    GameTime=33.f;
    UpdateAbilities();
    const FVector2f BeforeMove=Orcs[0].Position;
    Simulate(.025f);
    Check(TEXT("expired areas clear and movement resumes after time stop"),AbilityProgress.Areas.IsEmpty()&&
        ShieldDamageMultiplier(Pads[0])==1.f&&!EnemiesStopped()&&Orcs[0].Position!=BeforeMove);
    Reset();GameTime=PreviousTime;
    Check(TEXT("restart clears the player's abilities and experience"),Kills==0&&AbilityProgress.Learned.IsEmpty()&&
        AimedAbility==E::None&&!AbilityMenuOpen);
}

void ASiegeGameMode::ReviewAbilities() {
    using SiegeHUDStyle::FEdgeDocks;
    static int32 Stage=-4;
    static double Last=0.;
    static bool Passed=true;
    const double Now=FPlatformTime::Seconds();
    if(Now-Last<.38)return;
    const float Gradient=SiegeHUDStyle::AbilityUpgradeGradient(GetWorld()->GetRealTimeSeconds());
    if(((Stage==-2||Stage==0)&&Gradient>.08f)||(Stage==-1&&Gradient<.88f))return;
    Last=Now;
    FString Dir,SaveDir;
    if(!FParse::Value(FCommandLine::Get(),TEXT("SiegeVerificationDir="),Dir)||
       !FParse::Value(FCommandLine::Get(),TEXT("SiegeSaveDir="),SaveDir)||
       !FPaths::ConvertRelativePathToFull(Dir).StartsWith(TEXT("F:/"),ESearchCase::IgnoreCase)) {
        FPlatformMisc::RequestExitWithStatus(false,1);return;
    }
    auto Check=[&](const TCHAR* Name,bool OK) {
        Passed&=OK;
        UE_LOG(LogTemp,Display,TEXT("ABILITY CHECK %s: %s"),Name,OK?TEXT("PASS"):TEXT("FAIL"));
    };
    IFileManager::Get().MakeDirectory(*Dir,true);
    auto* PC=GetWorld()->GetFirstPlayerController();
    int32 Width=0,Height=0;
    PC->GetViewportSize(Width,Height);
    if(Width<=0||Height<=0)return;
    const double Scale=Width/1600.;
    const FEdgeDocks Docks(Height/Scale,TowerTypes,AbilityProgress.Learned.Num());
    const auto Click=[&](FVector2D Point){PreviewPointer=Point*Scale;PreviewClick=true;};
    const auto Shot=[&](const TCHAR* Name){FScreenshotRequest::RequestScreenshot(Dir/Name,true,false);};
    constexpr E Attack=E::Artillery;
    constexpr E Locked=E::Bombardment;
    switch(Stage++) {
    case -4:
        VerifyAbilities(Check);
        {
            bool PortraitsReady=AbilityPortraits.Num()==3;
            for(int32 I=0;I<AbilityPortraits.Num();++I) {
                const auto* Atlas=AbilityPortraits[I].Get();
                PortraitsReady&=Atlas&&Atlas->GetSizeX()==(204<<I)&&Atlas->GetSizeY()==(204<<I)&&Atlas->NeverStream;
            }
            Check(TEXT("all three padded ability portrait atlases are loaded"),PortraitsReady);
            const int32 FirstInNextRow=Docks.AbilityColumns;
            Check(TEXT("ability slots match the size and columns of the tower commands"),
                Docks.AbilityTile(0).GetSize().Equals(Docks.CommandTile(0).GetSize())&&
                Docks.AbilityTile(0).Min.X==Docks.CommandTile(0).Min.X&&
                Docks.AbilityTile(1).Min.X==Docks.CommandTile(1).Min.X&&
                Docks.AbilityTile(0).Min.Y==Docks.AbilityTile(1).Min.Y&&
                Docks.AbilityTile(FirstInNextRow).Min.Y>Docks.AbilityTile(0).Max.Y);
            const FEdgeDocks Empty(900,TowerTypes),Full(900,TowerTypes,SiegeAbilityCount);
            Check(TEXT("the dock grows up and down in two columns when there is room"),Full.AbilityColumns==2&&
                Full.Commands.Min.Y<Empty.Commands.Min.Y&&Full.Abilities.Max.Y>Empty.Abilities.Max.Y);
            const FEdgeDocks Short(440,TowerTypes,4),Tight(440,TowerTypes,6),VeryTight(315,TowerTypes,SiegeAbilityCount,1.f,true);
            Check(TEXT("a third column is only used once the two-column dock exceeds the available height"),
                Short.AbilityColumns==2&&Tight.AbilityColumns==3&&
                Tight.Abilities.Max.Y<Tight.Build.Min.Y&&VeryTight.AbilityColumns==3&&
                VeryTight.Kronex.Max.Y<VeryTight.Build.Min.Y);
        }
        SetPaused(true);NoticeTime=0.f;Kills=0;
        Check(TEXT("no skill is available with no experience"),!CanLearnAbility(E::Bounty)&&!CanLearnAbility(Attack));
        Shot(TEXT("AbilityPlusDark.png"));
        break;
    case -3:
        Kills=9;
        Check(TEXT("one point below the purchase price keeps every first skill unavailable"),
            !CanLearnAbility(E::Bounty)&&!CanLearnAbility(Attack));
        Shot(TEXT("AbilityPlusAlmost.png"));
        break;
    case -2:
        Kills=10;
        Check(TEXT("enough experience unlocks the first skill of either branch"),CanLearnAbility(E::Bounty)&&CanLearnAbility(Attack));
        Shot(TEXT("AbilitiesDock.png"));
        break;
    case -1: Shot(TEXT("AbilityPlusMoving.png"));break;
    case 0: Shot(TEXT("AbilityPlusReturned.png"));break;
    case 1:
        BeginPlacement(0);
        Click(Docks.AbilityTile(0).GetCenter());
        break;
    case 2:
        Check(TEXT("plus sits below existing commands and opens the skills panel"),AbilityMenuOpen&&BuildKind<0&&
            Docks.AbilityTile(0).Min.Y>Docks.CommandTile(1).Max.Y);
        PreviewPointer=Docks.SkillTile(int32(Locked)).GetCenter()*Scale;
        Shot(TEXT("AbilityTree.png"));
        break;
    case 3: Click(Docks.SkillTile(int32(Locked)).GetCenter());break;
    case 4:
        Check(TEXT("a locked skill cannot spend XP through the HUD"),AbilityMenuOpen&&!AbilityProgress.Find(Locked)&&Kills==10);
        Click(Docks.SkillTile(int32(Attack)).GetCenter());
        break;
    case 5:
        Check(TEXT("using XP inserts the ability into the plus slot and keeps the row aligned"),AbilityMenuOpen&&
            AbilityProgress.Learned.Num()==1&&AbilityProgress.Find(Attack)&&AbilityProgress.AvailableXP(Kills)==0&&
            Docks.PlusIndex==1.f&&Docks.AbilityTile(1).Min.Y==Docks.AbilityTile(0).Min.Y&&
            Docks.AbilityTile(1).Min.X>Docks.AbilityTile(0).Max.X);
        Check(TEXT("the open skills panel has no available upgrade after spending all experience"),
            !CanLearnAbility(E::Bounty)&&!CanLearnAbility(Locked));
        {
            const FVector Focus=CameraFocus;
            FSiegeCameraInput Input;
            Input.Size={Width,Height};Input.HasCursor=true;
            Input.Cursor={1,Docks.AbilityTile(Docks.PlusIndex).GetCenter().Y*Scale};
            ApplyCameraInput(Input,.04f);
            Check(TEXT("the extended ability dock suppresses edge scrolling"),CameraFocus.Equals(Focus));
        }
        Shot(TEXT("AbilityLearned.png"));
        break;
    case 6: Click(Docks.AbilityTile(0).GetCenter());break;
    case 7: {
        Check(TEXT("clicking the learned ability arms terrain targeting"),!AbilityMenuOpen&&AimedAbility==Attack);
        FVector2D Screen;
        PC->ProjectWorldLocationToScreen(WorldAt(TerrainCenterX,0.f,8.f),Screen);
        PreviewPointer=Screen;
        Shot(TEXT("AbilityTargeting.png"));
        break;
    }
    case 8: PreviewClick=true;break;
    case 9:
        Check(TEXT("terrain click casts the ability and starts its cooldown"),AimedAbility==E::None&&AbilityProgress.Areas.Num()==1&&
            AbilityProgress.Areas[0].Ability==Attack&&AbilityProgress.Find(Attack)->ReadyAt>GameTime);
        Reset();Kills=600;NoticeTime=0.f;
        for(int32 I=0;I<SiegeAbilityCount;++I)LearnAbility(E(I));
        Check(TEXT("the full ability dock and boss button fit above construction"),
            FEdgeDocks(Height/Scale,TowerTypes,SiegeAbilityCount,1.f,true).Kronex.Max.Y<Docks.Build.Min.Y);
        CastAbility(E::BlackSun,{TerrainCenterX,0});
        GameTime+=1.36f;UpdateAbilities();
        break;
    case 10:
        PreviewPointer={-1,-1};
        Shot(TEXT("FullAbilityDock.png"));
        break;
    case 11:
        AbilityMenuOpen=true;
        Shot(TEXT("AbilityTreeLearned.png"));
        break;
    default:
        UE_LOG(LogTemp,Display,TEXT("ABILITY REVIEW %dx%d: %s"),Width,Height,Passed?TEXT("PASS"):TEXT("FAIL"));
        FPlatformMisc::RequestExitWithStatus(false,Passed?0:1);
        break;
    }
}
