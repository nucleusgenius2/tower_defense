#include "SiegeWorld.h"
#include "SiegeHUDStyle.h"
#include "Algo/AllOf.h"
#include "Algo/Count.h"
#include "Camera/CameraComponent.h"
#include "Components/AudioComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LocalFogVolumeComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/Texture2DArray.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "NiagaraComponent.h"
#include "ProceduralMeshComponent.h"
#include "Sound/SoundCue.h"
#include "Sound/SoundWave.h"
#include "UnrealClient.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif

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
    UpdateShieldDome();
    const auto& ShieldSpec=SiegeAbilitySpec(E::Shield);
    Check(TEXT("the protective dome covers the cast area with its surface material"),
        ShieldDome->IsVisible()&&ShieldDome->GetMaterial(0)&&
        FVector2D(ShieldDome->GetComponentLocation()).Equals(Tower)&&
        FMath::IsNearlyEqual(ShieldDome->Bounds.BoxExtent.X,double(ShieldSpec.Radius),.1));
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
    const FVector2D BombTarget=Target+FVector2D(0,1100);
    const bool Queued=CastAbility(E::Artillery,Target)&&CastAbility(E::Bombardment,BombTarget)&&
        CastAbility(E::NuclearStrike,Target-FVector2D(0,1300))&&CastAbility(E::BlackSun,Target);
    const float CastTime=GameTime;
    GameTime+=.31f;
    UpdateAbilities();
    Check(TEXT("support does not damage targets before projectiles arrive"),Queued&&Orcs[0].Alive&&Orcs[1].Alive);
    UpdateCrowd();

    FString IsolatedRoot;
    if(FParse::Value(FCommandLine::Get(),TEXT("SiegeSaveDir="),IsolatedRoot)) {
        const FString Path=SaveSlotPath(3);
        if(!Path.IsEmpty()&&!IFileManager::Get().FileExists(*Path)) {
            const bool Loaded=SaveSlot(3)&&LoadSlot(3);
            UpdateShieldDome();
            const auto* Artillery=AbilityProgress.Areas.FindByPredicate([](const auto& Area){return Area.Ability==E::Artillery;});
            Check(TEXT("saving preserves study order, cooldowns, shield, freeze and pending impacts"),Loaded&&
                AbilityProgress.Learned.Num()==SiegeAbilityCount&&AbilityProgress.Learned[1].Ability==E::Artillery&&
                EnemiesStopped()&&!CastAbility(E::SupplyDrop)&&Artillery&&Artillery->FlightSequence&&Artillery->ImpactsDone==0&&
                ShieldDome->IsVisible()&&FMath::IsNearlyEqual(ShieldDamageMultiplier(Pads[0]),.2f,UE_KINDA_SMALL_NUMBER));
            IFileManager::Get().Delete(*Path);
        } else Check(TEXT("abilities save uses an isolated free slot"),false);
    }
    const auto Impacts=[this](E Skill) {
        const auto* Area=AbilityProgress.Areas.FindByPredicate([Skill](const auto& Item){return Item.Ability==Skill;});
        return Area?Area->ImpactsDone:0;
    };
    ClearCombatExplosions();
    const float FirstBeamImpact=SiegeStrike::SunBeamImpactTime(0);
    float BeamStrength;
    const FVector2D Contact=SiegeStrike::SunBeamContact(Target,FirstBeamImpact/SiegeStrike::SunCharge,0,BeamStrength);
    const FVector2D Inward=(Target-Contact).GetSafeNormal();
    const int32 FirstProbe=Orcs.Num();
    constexpr float ProbeHealth=12000.f;
    SpawnHorde(2,true);
    Orcs[FirstProbe].Position=FVector2f(Contact+Inward*(SiegeStrike::SunOrbitalSplashRadius-1.f));
    Orcs[FirstProbe+1].Position=FVector2f(Contact+Inward*(SiegeStrike::SunOrbitalSplashRadius+1.f));
    for(int32 I=FirstProbe;I<FirstProbe+2;++I) {
        Orcs[I].Kind=0;
        Orcs[I].Health=ProbeHealth;
    }
    const float SunDamage=SiegeAbilitySpec(E::BlackSun).Power*
        DamageMultiplier(ESiegeDamageType::Electric,Orcs[FirstProbe].ArmorType());
    GameTime=CastTime+FirstBeamImpact+.01f;
    UpdateAbilities();
    Check(TEXT("the first Black Sun explosion deals full splash to its rim during charging"),
        FMath::IsNearlyEqual(Orcs[FirstProbe].Health,ProbeHealth-.50f*SunDamage,.01f)&&Orcs[FirstProbe+1].Health==ProbeHealth);
    if(!FParse::Param(FCommandLine::Get(),TEXT("nullrhi"))) {
        int32 Contacts=0;
        for(int32 Beam=0;Beam<SiegeStrike::SunBeamCount;++Beam) {
            float Strength;
            const auto At=SiegeStrike::SunBeamContact(Target,FirstBeamImpact/SiegeStrike::SunCharge,Beam,Strength);
            const FVector Flash=WorldAt(At.X,At.Y,27.f);
            for(const auto& Entry:ActiveCombatExplosions) {
                if(Entry.Key->GetComponentLocation().Equals(Flash,1.f)) {++Contacts;break;}
            }
        }
        Check(TEXT("all six overhead beams spawn a Niagara burst at their first visible ground contact"),Contacts==6);
    }
    const float SecondBeamImpact=SiegeStrike::SunBeamImpactTime(1);
    Orcs[FirstProbe].Position=FVector2f(SiegeStrike::SunBeamContact(Target,SecondBeamImpact/SiegeStrike::SunCharge,0,BeamStrength));
    GameTime=CastTime+SecondBeamImpact+.01f;
    UpdateAbilities();
    Check(TEXT("a surviving enemy takes splash again from the next Black Sun explosion"),
        FMath::IsNearlyEqual(Orcs[FirstProbe].Health,ProbeHealth-SunDamage,.01f));
    GameTime=CastTime+2.14f;
    UpdateAbilities();DrawStrikeEffects();UpdateWeaponFX(0.f);
    const int32 CratersBeforeAirAndArtillery=GroundCraters.Num();
    Check(TEXT("artillery shells and seven aircraft bombs travel before their first impacts"),Impacts(E::Artillery)==0&&
        Impacts(E::Bombardment)==0&&Impacts(E::NuclearStrike)==1&&Impacts(E::BlackSun)==0&&
        WeaponFX->GetInstanceCount()>=27&&StrikeBombers->GetInstanceCount()==3&&StrikeBombs->GetInstanceCount()==7);
    Check(TEXT("falling bombs produce neither energy nor smoke trails"),
        !StrikeVisuals->IsMeshSectionVisible(0)&&!StrikeVisuals->IsMeshSectionVisible(1));
    const auto* FlightWake=StrikeVisuals->GetProcMeshSection(SiegeStrike::BomberSmokeSection);
    Check(TEXT("the Virex formation leaves six continuous trails behind its outlets"),
        FlightWake&&FlightWake->bSectionVisible&&FlightWake->ProcVertexBuffer.Num()>=6*4);
    const auto* JetSection=StrikeVisuals->GetProcMeshSection(SiegeStrike::BomberFlameSection);
    bool JetsMapped=JetSection&&JetSection->bSectionVisible&&JetSection->ProcVertexBuffer.Num()==6*4;
    bool JetsLit=JetsMapped;
    if(JetsMapped) {
        for(int32 I=0;I<6;++I) {
            FTransform Flight;
            if(!StrikeBombers->GetInstanceTransform(I/2,Flight,true)) {
                JetsMapped=JetsLit=false;
                break;
            }
            const auto* Quad=JetSection->ProcVertexBuffer.GetData()+I*4;
            const FVector Root=(Quad[0].Position+Quad[1].Position)*.5;
            const FVector Tip=(Quad[2].Position+Quad[3].Position)*.5;
            const FVector Aft=-Flight.GetUnitAxis(EAxis::X);
            JetsMapped&=Root.Equals(Flight.TransformPosition(StrikeBomberHardpoints[I%2]),.02)&&
                (Tip-Root).GetSafeNormal().Equals(Aft,.001)&&FVector::DistSquared(Root,Tip)<=FMath::Square(90.);
            JetsLit&=StrikeLights.ContainsByPredicate([&](const auto& Light) {
                return Light->IsVisible()&&Light->Intensity>0.f&&
                    Light->GetComponentLocation().Equals(Root+Aft*17.f,.02);
            });
        }
    }
    Check(TEXT("six short jets point aft from the aircraft nozzles"),JetsMapped);
    Check(TEXT("each aircraft nozzle has a visible local light"),JetsLit);

    const int32 FirstHunter=Orcs.Num();
    constexpr int32 HuntersInside=24;
    SpawnHorde(HuntersInside+1,true);
    const double Radius=SiegeAbilitySpec(E::Artillery).Radius;
    for(int32 I=0;I<=HuntersInside;++I) {
        auto& Hunter=Orcs[FirstHunter+I];
        const double Angle=UE_TWO_PI*I/HuntersInside;
        Hunter.Kind=1;
        Hunter.Health=TankMaxHealth(TutorialWaveCount);
        Hunter.Position=FVector2f(Target+FVector2D(FMath::Cos(Angle),FMath::Sin(Angle))*(I==HuntersInside?Radius+2:Radius-.10));
    }
    GameTime=CastTime+3.56f;
    UpdateAbilities();
    Check(TEXT("artillery and bombing finish separately while Black Sun is charging"),Impacts(E::Artillery)==3&&
        Impacts(E::Bombardment)==7&&Impacts(E::BlackSun)==0&&!Orcs[0].Alive&&Orcs[1].Alive);
    Check(TEXT("artillery and bombing each leave one crater for the whole strike"),
        GroundCraters.Num()==CratersBeforeAirAndArtillery+2+HuntersInside);
    bool Covered=true;
    for(int32 I=0;I<HuntersInside;++I)Covered&=!Orcs[FirstHunter+I].Alive;
    Check(TEXT("artillery kills full-health final-wave Hunters around the full rim and spares a Hunter just outside"),
        Covered&&Orcs[FirstHunter+HuntersInside].Health==TankMaxHealth(TutorialWaveCount));
    GameTime=CastTime+5.85f;
    UpdateAbilities();UpdateWeaponFX(0.f);
    Check(TEXT("artillery and bomb smoke is still visible several seconds after impact"),CombatSmoke->GetInstanceCount()>=100);
    GameTime=CastTime+SiegeStrike::BomberExitAge+.2f;
    UpdateAbilities();DrawStrikeEffects();
    const auto* ResidualWake=StrikeVisuals->GetProcMeshSection(SiegeStrike::BomberSmokeSection);
    Check(TEXT("jet smoke outlives the formation after the aircraft depart"),
        StrikeBombers->GetInstanceCount()==0&&!StrikeVisuals->IsMeshSectionVisible(SiegeStrike::BomberFlameSection)&&
        ResidualWake&&ResidualWake->bSectionVisible);
    const int32 CratersBeforeSunCore=GroundCraters.Num();
    GameTime=CastTime+SiegeStrike::SunImpact+.02f;
    UpdateAbilities();
    Check(TEXT("the Black Sun core releases its own blast after convergence"),Impacts(E::BlackSun)==1);
    Check(TEXT("the Black Sun core leaves one crater before the outward rays"),
        GroundCraters.Num()==CratersBeforeSunCore+1);
    ClearCombatExplosions();
    GameTime=CastTime+SiegeStrike::SunRayHit(2)+.01f;
    UpdateAbilities();
    DrawStrikeEffects();
    const FVector Orb=WorldAt(Target.X,Target.Y,SiegeStrike::SunCoreHeight);
    const double RadiusAtDischarge=SiegeStrike::SunCoreRadius(1.f);
    int32 AirRoots=0,GroundRoots=0;
    bool RootsOutsideCenter=true;
    if(const auto* Energy=StrikeVisuals->GetProcMeshSection(0)) {
        const auto& Vertices=Energy->ProcVertexBuffer;
        for(int32 Index=0;Index+1<Vertices.Num();++Index) {
            const auto& Vertex=Vertices[Index];
            if(Vertex.UV1.X<5.f||Vertex.UV0.X!=0.f||Vertex.UV0.Y!=0.f)continue;
            const FVector Root=(Vertex.Position+Vertices[Index+1].Position)*.5;
            const double RootDistance=FVector::Distance(Orb,Root);
            if(Vertex.UV1.X<6.f) {
                ++AirRoots;
                RootsOutsideCenter&=FMath::IsNearlyEqual(RootDistance,RadiusAtDischarge*.80,.1);
            } else {
                ++GroundRoots;
                RootsOutsideCenter&=RootDistance>1.;
            }
        }
    }
    Check(TEXT("Black Sun air and ground rays start away from the center of the charged sphere"),
        AirRoots>0&&GroundRoots>0&&RootsOutsideCenter);
    const auto* Shafts=StrikeVisuals->GetProcMeshSection(SiegeStrike::SunShaftTextureSection);
    Check(TEXT("the Black Sun discharge leaves the orbital plasma texture out of the outgoing rays"),
        AirRoots>0&&GroundRoots>0&&(!Shafts||!Shafts->bSectionVisible));
    const auto* Sun=AbilityProgress.Areas.FindByPredicate([](const auto& Area){return Area.Ability==E::BlackSun;});
    if(!FParse::Param(FCommandLine::Get(),TEXT("nullrhi"))) {
        TSet<const UNiagaraSystem*> ContactVariants;
        for(const auto& Entry:ActiveCombatExplosions) {
            const auto* System=Entry.Key->GetAsset();
            if(System==TankExplosionSystems[0]||System==TankExplosionSystems[1]||System==TowerExplosion)ContactVariants.Add(System);
        }
        const int32 Count=ActiveCombatExplosions.Num();
        UpdateAbilities();
        Check(TEXT("the first three ground rays fire different Niagara systems once at contact"),
            Sun&&Sun->SunGroundContacts==3&&ContactVariants.Num()==3&&ActiveCombatExplosions.Num()==Count);
    }
    const FVector2D HeldContact(SunRayContact(Target,2));
    const auto ReadContactGlow=[&](float AfterHit) {
        GameTime=CastTime+SiegeStrike::SunRayHit(2)+AfterHit;
        DrawStrikeEffects();
        if(const auto* Glow=StrikeVisuals->GetProcMeshSection(3)) {
            for(const auto& Vertex:Glow->ProcVertexBuffer) {
                if(Vertex.UV2.X==68.f&&Vertex.UV0.Equals(HeldContact,.01))return int32(Vertex.Color.A);
            }
        }
        return 0;
    };
    const int32 EarlyGlow=ReadContactGlow(.02f);
    const int32 HeldGlow=ReadContactGlow(.19f);
    Check(TEXT("the ground ray keeps the same light level after contact"),EarlyGlow>0&&EarlyGlow==HeldGlow);

    int32 FarRay=SiegeStrike::SunGroundRayCount-1;
    while(FarRay>SiegeStrike::SunInnerRayCount&&FVector2D::Distance(Target,FVector2D(SunRayContact(Target,FarRay)))<
        SiegeStrike::SunOriginalRadius+100.f) --FarRay;
    const FVector2D FarContact(SunRayContact(Target,FarRay));
    const FVector2D Outward=(FarContact-Target).GetSafeNormal();
    const float FarHit=SiegeStrike::SunRayHit(FarRay);
    GameTime=CastTime+FarHit-.015f;
    UpdateAbilities();
    const int32 OuterProbe=Orcs.Num();
    SpawnHorde(2,true);
    Orcs[OuterProbe].Position=FVector2f(FarContact-Outward*6.);
    Orcs[OuterProbe+1].Position=FVector2f(Target+Outward*(SiegeStrike::SunRadius+1.f));
    for(int32 I=OuterProbe;I<OuterProbe+2;++I) {
        Orcs[I].Kind=0;
        Orcs[I].Health=ProbeHealth;
    }
    const auto* ActiveSun=AbilityProgress.Areas.FindByPredicate([](const auto& Area){return Area.Ability==E::BlackSun;});
    const bool WaitingForContact=ActiveSun&&ActiveSun->SunGroundContacts==FarRay&&Orcs[OuterProbe].Health==ProbeHealth;
    GameTime=CastTime+FarHit+.015f;
    UpdateAbilities();
    Check(TEXT("the last rays land beyond the old footprint and are scheduled out to 130 percent"),
        FVector2D::Distance(Target,FarContact)>SiegeStrike::SunOriginalRadius+100.f&&
        FMath::IsNearlyEqual(FVector2D::Distance(Target,SiegeStrike::SunRayTarget(Target,SiegeStrike::SunGroundRayCount-1)),
            1.30*SiegeStrike::SunOriginalRadius,.01));
    Check(TEXT("a late ground ray deals splash on landing and spares a target beyond the selected area"),
        WaitingForContact&&FMath::IsNearlyEqual(Orcs[OuterProbe].Health,ProbeHealth-.55f*SunDamage,.01f)&&
        Orcs[OuterProbe+1].Health==ProbeHealth);
    GameTime=CastTime+SiegeAbilitySpec(E::BlackSun).Duration+.15f;
    UpdateAbilities();
    const FVector2f BeforeMove=Orcs[1].Position;
    Simulate(.025f);
    Check(TEXT("expired areas clear and movement resumes after time stop"),AbilityProgress.Areas.IsEmpty()&&
        ShieldDamageMultiplier(Pads[0])==1.f&&!EnemiesStopped()&&Orcs[1].Position!=BeforeMove);
    Reset();GameTime=PreviousTime;
    Check(TEXT("restart clears the player's abilities and experience"),Kills==0&&AbilityProgress.Learned.IsEmpty()&&
        AimedAbility==E::None&&!AbilityMenuOpen);

    const bool WasTestMode=TestMode;
    TestMode=true;
    bool AllLearned=true;
    for(int32 I=SiegeAbilityCount-1;I>=0;--I)AllLearned&=LearnAbility(E(I));
    Check(TEXT("test mode learns every ability in reverse order for zero XP"),AllLearned&&Kills==0&&
        AbilityProgress.Learned.Num()==SiegeAbilityCount&&AbilityProgress.AvailableXP(Kills)==0&&
        !LearnAbility(E::BlackSun));
    if(!IsolatedRoot.IsEmpty()) {
        const FString Path=SaveSlotPath(3);
        if(!Path.IsEmpty()&&!IFileManager::Get().FileExists(*Path)) {
            const bool Saved=SaveSlot(3);
            const bool Loaded=Saved&&LoadSlot(3);
            Check(TEXT("test skills save and load in purchase order without charging XP"),Loaded&&Kills==0&&
                AbilityProgress.Learned.Num()==SiegeAbilityCount&&AbilityProgress.Learned[0].Ability==E::BlackSun&&
                Algo::AllOf(AbilityProgress.Learned,[](const auto& Skill){return Skill.bLearnedForTesting;})&&
                AbilityProgress.AvailableXP(Kills)==0);
            if(Saved)IFileManager::Get().Delete(*Path);
        } else Check(TEXT("test skills use an isolated free save slot"),false);
    }
    TestMode=WasTestMode;
    Reset();GameTime=PreviousTime;

    PreviewBlackSunLaser();
    const FVector2D PreviewCenter=BlackSunLaserArea.Center;
    const FVector2D PreviewContact=SiegeStrike::SunBeamContact(PreviewCenter,FirstBeamImpact/SiegeStrike::SunCharge,0,BeamStrength);
    SpawnHorde(1,true);
    Orcs[0].Position=FVector2f(PreviewContact);
    Orcs[0].Kind=0;
    Orcs[0].Health=ProbeHealth;
    UpdateBlackSunLaserPreview(FirstBeamImpact-.01f);
    const bool bBeforeBeamImpact=Orcs[0].Health==ProbeHealth;
    UpdateBlackSunLaserPreview(.02f);
    Check(TEXT("Black Sun 2 overhead explosions damage enemies when they hit"),
        bBeforeBeamImpact&&FMath::IsNearlyEqual(Orcs[0].Health,ProbeHealth-.50f*SunDamage,.01f));

    const float FinalImpact=SiegeStrike::SunImpact+BlackSunLaserFinalImpact;
    UpdateBlackSunLaserPreview(SiegeStrike::SunCharge-BlackSunLaserAge);
    SpawnHorde(2,true);
    const float SalvoRadius=SiegeStrike::SunRadius;
    Orcs[0].Position=FVector2f(PreviewCenter);
    Orcs[1].Position=FVector2f(PreviewCenter+FVector2D(SalvoRadius-1.f,0));
    Orcs[2].Position=FVector2f(PreviewCenter+FVector2D(SalvoRadius+1.f,0));
    for(auto& Orc:Orcs) {
        Orc.Kind=0;
        Orc.Health=ProbeHealth;
    }
    UpdateBlackSunLaserPreview(FinalImpact-BlackSunLaserAge-.03f);
    const bool bBeforeFinalImpact=Algo::AllOf(Orcs,[](const FSiegeOrc& Orc){return Orc.Health==ProbeHealth;});
    UpdateBlackSunLaserPreview(.06f);
    const auto FinalDamageMatches=[&] {
        const float Expected=ProbeHealth-SunDamage;
        return FMath::IsNearlyEqual(Orcs[0].Health,Expected,.01f)&&
            FMath::IsNearlyEqual(Orcs[1].Health,Expected,.01f)&&Orcs[2].Health==ProbeHealth;
    };
    Check(TEXT("Black Sun 2 final blast covers the full salvo radius"),bBeforeFinalImpact&&FinalDamageMatches());
    UpdateBlackSunLaserPreview(.12f);
    Check(TEXT("Black Sun 2 final blast damages each enemy only once"),FinalDamageMatches());
    Reset();GameTime=PreviousTime;
}

void ASiegeGameMode::ReviewAbilities() {
    using SiegeHUDStyle::FEdgeDocks;
    static int32 Stage=-4;
    static double Last=0.;
    static double PreviousFrame=0.;
    static float SequenceAt=-1.f;
    static double FirstShaftU=0.;
    static float FirstShaftTime=0.f;
    static FVector EclipseLightPosition;
    static float EclipseLightIntensity=0.f;
    static bool Passed=true;
    static TSet<FTimerHandle> PreviewImpacts;
    static float PreviewElapsed=0.f;
    static int32 PreviewChargeFrame=0;
    static bool bCapturedSalvoEnd=false;
    static float PreviewSunStartWidth=0.f;
    static double PreviewOverheadAudioEnd=0.;
    static TWeakObjectPtr<UAudioComponent> PreviewBeamAudio;
    const auto IsFireLaserAtScale=[](const UNiagaraComponent* Component,const UNiagaraSystem* System,float Scale) {
        if(Component->GetAsset()!=System)return false;
        bool bHasScale=false;
        const float Actual=Component->GetVariableFloat(TEXT("User.Scaler"),bHasScale);
        return bHasScale&&FMath::IsNearlyEqual(Actual,Scale,1.e-6f);
    };
    constexpr float PreviousImpactMultiplier=.64f;
    constexpr float BeforeReduction=PreviousImpactMultiplier*.8f;
    const float PreviewEffectScale=BlackSunLaserEffectScale*BeforeReduction*.8f;
    const float PreviewImpactScale=PreviewEffectScale*FireLaserImpactScaleMultiplier;
    const float PreviewAirImpactScale=PreviewEffectScale*BlackSunAirImpactScaleMultiplier;
    const auto HasVioletTint=[](const UPrimitiveComponent* Component) {
        const auto& Data=Component->GetCustomPrimitiveData().Data;
        return Data.IsValidIndex(SunContactTintDataIndex)&&Data[SunContactTintDataIndex]>=1.f;
    };
    const auto IsPreviewImpact=[&](const UNiagaraComponent* Component) {
        return !HasVioletTint(Component)&&(IsFireLaserAtScale(Component,BlackSunLaserImpact,PreviewImpactScale)||
            IsFireLaserAtScale(Component,BlackSunLaserImpact,PreviewAirImpactScale));
    };
    const double Now=FPlatformTime::Seconds();
    const float Dt=FMath::Clamp(Now-PreviousFrame,0.,.10);
    if(SequenceAt>=0.f||Stage>=34)GameTime+=Dt;
    if(SequenceAt>=0.f) {
        UpdateAbilities();UpdateWeaponFX(Dt);DrawStrikeEffects();
    }
    if(Stage>=34) {
        PreviewElapsed+=Dt;
        UpdateFireLaserPreview(Dt);
        UpdateBlackSunLaserPreview(Dt);
        for(const auto& [Component,Timer]:ActiveCombatExplosions)
            if(IsPreviewImpact(Component))PreviewImpacts.Add(Timer);
        DrawStrikeEffects();
    }
    UpdateGroundCraters();
    PreviousFrame=Now;
    const float CaptureAges[]={2.06f,2.67f,3.40f,5.35f,0.f,2.57f,5.86f,7.72f,9.85f,
        SiegeStrike::SunRayHit(SiegeStrike::SunGroundRayCount-8),
        SiegeStrike::SunImpact+SiegeStrike::SunDarkenEnd+.30f,
        SiegeStrike::SunImpact+SiegeStrike::SunDarkenEnd+.98f};
    if(Stage>=14&&Stage<14+UE_ARRAY_COUNT(CaptureAges)&&GameTime-SequenceAt<CaptureAges[Stage-14])return;
    constexpr float PreviewChargeAges[]={.82f,2.60f,3.92f,4.40f,5.00f,5.70f,6.12f};
    constexpr int32 CoolBeamFrame=2,OrbitFrame=3,MagentaBeamFrame=4;
    const bool bCaptureCharge=(Stage==34||Stage==35)&&PreviewChargeFrame<UE_ARRAY_COUNT(PreviewChargeAges)&&
        BlackSunLaserAge>=PreviewChargeAges[PreviewChargeFrame]&&BlackSunLaserAge<SiegeStrike::SunCharge;
    if(!bCaptureCharge&&Stage==34&&BlackSunLaserAge>=0.f&&BlackSunLaserAge<SiegeStrike::SunCharge*.31f)return;
    if(!bCaptureCharge&&Stage==35&&BlackSunLaserAge>=0.f&&BlackSunLaserAge<SiegeStrike::SunImpact+.28f)return;
    if(Stage==36&&BlackSunLaserAge>=0.f&&BlackSunLaserAge<SiegeStrike::SunImpact+.88f)return;
    if((Stage==38||Stage==43)&&FireLaserAge>=0.f&&FireLaserAge<.66f)return;
    const bool bCaptureSalvoEnd=Stage==39&&!bCapturedSalvoEnd&&
        BlackSunLaserAge>=SiegeStrike::SunImpact+BlackSunLaserFinalImpact+.18f;
    if(!bCaptureSalvoEnd&&Stage==39&&BlackSunLaserAge>=0.f&&
        BlackSunLaserAge<SiegeStrike::SunImpact+BlackSunLaserDarkenEnd+.25f)return;
#if WITH_EDITOR
    if(Stage==30&&GShaderCompilingManager&&GShaderCompilingManager->IsCompiling())return;
#endif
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
    if(FParse::Param(FCommandLine::Get(),TEXT("nullrhi"))) {
        VerifyAbilities(Check);
        UE_LOG(LogTemp,Display,TEXT("ABILITY LOGIC REVIEW: %s"),Passed?TEXT("PASS"):TEXT("FAIL"));
        FPlatformMisc::RequestExitWithStatus(false,Passed?0:1);
        return;
    }
    IFileManager::Get().MakeDirectory(*Dir,true);
    auto* PC=GetWorld()->GetFirstPlayerController();
    DrawStrikeEffects();
    int32 Width=0,Height=0;
    PC->GetViewportSize(Width,Height);
    if(Width<=0||Height<=0)return;
    const double Scale=Width/1600.;
    const FEdgeDocks Docks(Height/Scale,BuildTowerCount,AbilityProgress.Learned.Num());
    const auto Click=[&](FVector2D Point){PreviewPointer=Point*Scale;PreviewClick=true;};
    const auto Shot=[&](const TCHAR* Name){FScreenshotRequest::RequestScreenshot(Dir/Name,true,false);};
    if(bCaptureSalvoEnd) {
        bCapturedSalvoEnd=true;
        Shot(TEXT("BlackSunLaserAfterLastImpact.png"));
        return;
    }
    if(bCaptureCharge) {
        if(PreviewChargeFrame==OrbitFrame||PreviewChargeFrame==OrbitFrame+1) {
            FRotator Orbit=CameraOrbit;
            if(PreviewChargeFrame==OrbitFrame) {
                Orbit.Yaw+=25.;
                Orbit.Pitch=FMath::Max(30.,Orbit.Pitch-16.);
            }
            const FVector Offset=Orbit.Vector()*CameraZoom;
            Camera->SetWorldLocationAndRotation(CameraFocus+Offset,(-Offset).Rotation());
            DrawStrikeEffects();
        }
        const auto* Sun=StrikeVisuals->GetProcMeshSection(1);
        const FVector SunSize=Sun&&Sun->bSectionVisible?Sun->SectionLocalBox.GetSize():FVector::ZeroVector;
        const bool bVisibleSun=Sun&&Sun->bSectionVisible&&Sun->ProcVertexBuffer.Num()>4&&
            SunSize.X>0.&&FMath::IsNearlyEqual(SunSize.X,SunSize.Y,.1)&&FMath::IsNearlyEqual(SunSize.X,SunSize.Z,.1);
        const float SunWidth=bVisibleSun?SunSize.X:0.f;
        if(PreviewChargeFrame==0) {
            PreviewSunStartWidth=SunWidth;
            PreviewBeamAudio=BlackSunOverheadAudio.Get();
            Check(TEXT("the violet sun is visible as the charge starts"),bVisibleSun);
        }
        if(PreviewChargeFrame==UE_ARRAY_COUNT(PreviewChargeAges)-1)
            Check(TEXT("the violet sun grows with the charging sphere"),PreviewSunStartWidth>0.f&&SunWidth>2.f*PreviewSunStartWidth);
        if(PreviewChargeFrame==OrbitFrame) {
            Check(TEXT("the violet sun keeps its spherical bounds when the camera orbits"),bVisibleSun);
            Check(TEXT("the same beam audio component plays throughout the spiral"),PreviewBeamAudio.IsValid()&&
                PreviewBeamAudio.Get()==BlackSunOverheadAudio.Get()&&PreviewBeamAudio->IsPlaying());
        }
        const auto* Glow=StrikeVisuals->GetProcMeshSection(3);
        constexpr int32 VerticesPerBeam=16;
        bool bArchiveHits=BlackSunOverheadHits.Num()==SiegeStrike::SunBeamCount;
        for(int32 Index=0;bArchiveHits&&Index<SiegeStrike::SunBeamCount;++Index) {
            float Strength;
            const FVector2D XY=SiegeStrike::SunBeamContact(
                BlackSunLaserArea.Center,BlackSunLaserAge/SiegeStrike::SunCharge,Index,Strength);
            const auto& Hit=BlackSunOverheadHits[Index];
            bArchiveHits=Hit->IsActive()&&Hit->GetAsset()==BlackSunOverheadHit&&HasVioletTint(Hit)&&
                Hit->GetComponentLocation().Equals(WorldAt(XY.X,XY.Y),.1);
        }
        Check(TEXT("the violet archive hit effect follows all six overhead beam contacts"),bArchiveHits);
        bool bGrounded=BlackSunOverheadBeams.Num()==SiegeStrike::SunBeamCount&&Glow&&Glow->bSectionVisible&&
            Glow->ProcVertexBuffer.Num()==VerticesPerBeam*SiegeStrike::SunBeamCount+8;
        for(int32 Index=0;bGrounded&&Index<SiegeStrike::SunBeamCount;++Index) {
            float Strength;
            const FVector2D XY=SiegeStrike::SunBeamContact(
                BlackSunLaserArea.Center,BlackSunLaserAge/SiegeStrike::SunCharge,Index,Strength);
            const FVector Surface=WorldAt(XY.X,XY.Y,0.f);
            const FVector Tip=BlackSunOverheadBeams[Index]->GetComponentTransform().TransformPosition(
                FVector(0,0,SiegeStrike::SunBeamSkyHeight));
            const auto& Shaft=Glow->ProcVertexBuffer[Index*VerticesPerBeam];
            const auto& Contact=Glow->ProcVertexBuffer[Index*VerticesPerBeam+8];
            bGrounded=Tip.Equals(Surface-FVector(0,0,BlackSunBeamGroundDepth),.1)&&
                FMath::IsNearlyEqual(Shaft.UV1.X,Tip.Z,.1)&&
                FMath::IsNearlyEqual(Contact.UV1.X,Surface.Z+12.,.1)&&Contact.UV3.Y>0.f;
        }
        Check(TEXT("all six beam tips and their glow follow the terrain"),bGrounded);
        if(PreviewChargeFrame==1) {
            using namespace SiegeStrike;
            const int32 Burst=BlackSunLaserArea.SunBeamBursts-1;
            bool bGroundExplosions=Burst>=0;
            for(int32 Beam=0;bGroundExplosions&&Beam<SunBeamCount;++Beam) {
                float Strength;
                const FVector2D At=SunBeamContact(BlackSunLaserArea.Center,SunBeamImpactTime(Burst)/SunCharge,Beam,Strength);
                const FVector Contact=WorldAt(At.X,At.Y,27.f);
                bGroundExplosions=false;
                for(const auto& [Component,Timer]:ActiveCombatExplosions) {
                    if(!Component->GetComponentLocation().Equals(Contact,.1))continue;
                    if(HasVioletTint(Component)) {
                        bGroundExplosions=true;
                        break;
                    }
                }
            }
            Check(TEXT("all six overhead beams spawn violet explosions at their terrain contacts"),bGroundExplosions);
        }
        if(PreviewChargeFrame==CoolBeamFrame||PreviewChargeFrame==MagentaBeamFrame) {
            const FColor Tint=bGrounded?Glow->ProcVertexBuffer[0].Color:FColor::Black;
            const FColor ContactTint=bGrounded?Glow->ProcVertexBuffer[8].Color:FColor::Black;
            const bool bCool=PreviewChargeFrame==CoolBeamFrame;
            Check(TEXT("the beam cycles blue to magenta while its ground halo stays violet"),
                bGrounded&&ContactTint.R>2*ContactTint.G&&ContactTint.B>2*ContactTint.G&&
                (bCool?Tint.B>3*Tint.R:Tint.R>Tint.B));
        }
        if(PreviewChargeFrame==0||PreviewChargeFrame==UE_ARRAY_COUNT(PreviewChargeAges)-1) {
            const auto* Parameters=BlackSunBeamParameters?GetWorld()->GetParameterCollectionInstance(BlackSunBeamParameters):nullptr;
            float CoreOpacity=0.f;
            Check(TEXT("the shaft glow stays visible at the edge of the fade"),
                bGrounded&&
                Glow->ProcVertexBuffer[0].UV3.Y>0.f&&Glow->ProcVertexBuffer[0].UV3.Y<.20f&&
                Parameters&&Parameters->GetScalarParameterValue(TEXT("BeamOpacity"),CoreOpacity)&&FMath::IsNearlyZero(CoreOpacity));
        }
        Shot(*FString::Printf(TEXT("BlackSunPreviewCharge%d.png"),++PreviewChargeFrame));
        return;
    }
    constexpr E Attack=E::Artillery;
    constexpr E Locked=E::Bombardment;
    const int32 CurrentStage=Stage++;
    switch(CurrentStage) {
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
            const FEdgeDocks Empty(900,BuildTowerCount),Full(900,BuildTowerCount,SiegeAbilityCount);
            Check(TEXT("the dock grows up and down in two columns when there is room"),Full.AbilityColumns==2&&
                Full.Commands.Min.Y<Empty.Commands.Min.Y&&Full.Abilities.Max.Y>Empty.Abilities.Max.Y);
            const FEdgeDocks Short(440,BuildTowerCount,4),Tight(440,BuildTowerCount,6),VeryTight(315,BuildTowerCount,SiegeAbilityCount,1.f,true);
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
        BeginPlacement(TracerTower);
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
        break;
    }
    case 8:
        Check(TEXT("artillery reticle renders on terrain after the cursor moves"),
            StrikeReticle->IsVisible()&&StrikeReticle->GetProcMeshSection(0));
        Shot(TEXT("AbilityTargeting.png"));
        break;
    case 9: PreviewClick=true;break;
    case 10:
        Check(TEXT("terrain click casts the ability and starts its cooldown"),AimedAbility==E::None&&AbilityProgress.Areas.Num()==1&&
            AbilityProgress.Areas[0].Ability==Attack&&AbilityProgress.Find(Attack)->ReadyAt>GameTime);
        Reset();Kills=600;NoticeTime=0.f;
        for(int32 I=0;I<SiegeAbilityCount;++I)LearnAbility(E(I));
        Check(TEXT("the full ability dock and boss button fit above construction"),
            FEdgeDocks(Height/Scale,BuildTowerCount,SiegeAbilityCount,1.f,true).Kronex.Max.Y<Docks.Build.Min.Y);
        break;
    case 11:
        PreviewPointer={-1,-1};
        Shot(TEXT("FullAbilityDock.png"));
        break;
    case 12:
        AbilityMenuOpen=true;
        Shot(TEXT("AbilityTreeLearned.png"));
        break;
    case 13:
        AbilityMenuOpen=false;
        SetPaused(false);
        CastAbility(E::Artillery,{TerrainCenterX-380.f,-230.f});
        CastAbility(E::Bombardment,{TerrainCenterX+420.f,240.f});
        SequenceAt=GameTime;
        break;
    case 14: Shot(TEXT("SupportFlights.png"));break;
    case 15: Shot(TEXT("SupportDescent.png"));break;
    case 16: Shot(TEXT("SupportImpacts.png"));break;
    case 17: Shot(TEXT("SupportLingeringSmoke.png"));break;
    case 18:
        AbilityProgress.Areas.Reset();ClearCombatExplosions();
        CastAbility(E::BlackSun,{TerrainCenterX,0});
        SequenceAt=GameTime;
        break;
    case 19: {
        const int32 LitShafts=Algo::CountIf(SunShaftLights,[](const auto& Light) {
            return Light->IsVisible()&&Light->CastShadows&&Light->bCastVolumetricShadow&&Light->Intensity>0.f;
        });
        const int32 LitFog=Algo::CountIf(SunShaftFog,[](const auto& Fog){return Fog->IsVisible();});
        Check(TEXT("all six Black Sun shafts light local fog and cast volumetric shadows"),
            LitShafts==SiegeStrike::SunBeamCount&&LitFog>=LitShafts);
        const auto* Ribbons=StrikeVisuals->GetProcMeshSection(SiegeStrike::SunShaftTextureSection);
        auto* RayMaterial=Cast<UMaterialInstanceDynamic>(StrikeVisuals->GetMaterial(SiegeStrike::SunShaftTextureSection));
        const auto* Plasma=RayMaterial?Cast<UTexture2D>(RayMaterial->K2_GetTextureParameterValue(TEXT("Plasma"))):nullptr;
        const bool bShaftsReady=Ribbons&&Ribbons->bSectionVisible&&Ribbons->ProcVertexBuffer.Num()==4*SiegeStrike::SunBeamCount;
        if(bShaftsReady) {
            FirstShaftU=Ribbons->ProcVertexBuffer[0].UV0.X;
            FirstShaftTime=GameTime;
        }
        Check(TEXT("the six Black Sun shafts use the scrolling TechFront plasma texture"),
            bShaftsReady&&
            Ribbons->ProcVertexBuffer[0].UV0.X<Ribbons->ProcVertexBuffer[2].UV0.X&&
            Plasma&&Plasma->GetSizeX()==128&&Plasma->GetSizeY()==128&&Plasma->AddressX==TA_Wrap);
        const auto* Volumes=StrikeVisuals->GetProcMeshSection(3);
        TArray<FVector2D,TInlineAllocator<SiegeStrike::SunBeamCount>> BeamFeet,ContactGlows;
        int32 Cores=0;
        if(Volumes&&Volumes->bSectionVisible)for(int32 I=0;I<Volumes->ProcVertexBuffer.Num();I+=8) {
            const auto& Vertex=Volumes->ProcVertexBuffer[I];
            if(Vertex.UV2.Y<.5f)BeamFeet.Add(Vertex.UV0);
            else if(Vertex.UV2.Y>2.5f)++Cores;
            else if(Vertex.UV3.X==0.f)ContactGlows.Add(Vertex.UV0);
        }
        const int32 VisiblePointLights=Algo::CountIf(StrikeLights,[](const auto& Light){return Light->IsVisible();});
        Check(TEXT("each overhead shaft has one steady moving ground glow"),
            BeamFeet.Num()==SiegeStrike::SunBeamCount&&BeamFeet==ContactGlows&&Cores==1&&
            Volumes->ProcVertexBuffer.Num()==(SiegeStrike::SunBeamCount*2+1)*8);
        Check(TEXT("the bright attack core adds no terrain point light"),Cores==1&&VisiblePointLights==0);
        Shot(TEXT("BlackSunSpiral.png"));
        break;
    }
    case 20: {
        const auto* Ribbons=StrikeVisuals->GetProcMeshSection(SiegeStrike::SunShaftTextureSection);
        bool bTechFrontSpeed=false;
        if(Ribbons&&Ribbons->bSectionVisible&&Ribbons->ProcVertexBuffer.Num()>=4) {
            const auto& Top=Ribbons->ProcVertexBuffer[0];
            const auto& Bottom=Ribbons->ProcVertexBuffer[2];
            const double TileSpan=FVector::Distance(Top.Position,Bottom.Position)/(256. * 76. / 7.);
            bTechFrontSpeed=FMath::IsNearlyEqual(Bottom.UV0.X-Top.UV0.X,TileSpan,.0001)&&
                FMath::IsNearlyEqual(FirstShaftU-Top.UV0.X,1.5*(GameTime-FirstShaftTime),.0001);
        }
        Check(TEXT("the orbital plasma travels downward at the TechFront tile scale and scroll speed"),bTechFrontSpeed);
        const auto* Trail=StrikeVisuals->GetProcMeshSection(4);
        Check(TEXT("the moving shafts leave a dense smoke track on the ground"),
            Trail&&Trail->bSectionVisible&&Trail->ProcVertexBuffer.Num()>=SiegeStrike::SunBeamCount*4*12);
        Shot(TEXT("BlackSunSmokeTrack.png"));
        break;
    }
    case 21: {
        const auto* Trail=StrikeVisuals->GetProcMeshSection(4);
        Check(TEXT("the spiral smoke track persists into the discharge after the shafts fade"),
            Trail&&Trail->bSectionVisible&&Trail->ProcVertexBuffer.Num()>=SiegeStrike::SunBeamCount*4*4);
        Shot(TEXT("BlackSunDischarge.png"));
        break;
    }
    case 22: Shot(TEXT("BlackSunGroundContacts.png"));break;
    case 23: Shot(TEXT("BlackSunOuterContacts.png"));break;
    case 24: {
        const auto* Sun=AbilityProgress.Areas.FindByPredicate([](const auto& Area){return Area.Ability==E::BlackSun;});
        Check(TEXT("the full ground salvo registers all eighty-five Niagara contacts"),
            Sun&&Sun->SunGroundContacts==SiegeStrike::SunGroundRayCount);
        if(!StrikeLights.IsEmpty()) {
            EclipseLightPosition=StrikeLights[0]->GetComponentLocation();
            EclipseLightIntensity=StrikeLights[0]->Intensity;
        }
        Shot(TEXT("BlackSunEclipse.png"));
        break;
    }
    case 25:
        Check(TEXT("the violet crown casts moving and pulsing light onto the map"),StrikeLights.IsValidIndex(2)&&
            StrikeLights[0]->IsVisible()&&FVector::DistSquared(StrikeLights[0]->GetComponentLocation(),EclipseLightPosition)>100.f&&
            FMath::Abs(StrikeLights[0]->Intensity-EclipseLightIntensity)>1.f);
        Shot(TEXT("BlackSunEclipsePulse.png"));
        break;
    case 26:
        SequenceAt=-1.f;
        Reset();TestMode=true;NoticeTime=0.f;
        Click(FEdgeDocks(Height/Scale,BuildTowerCount,0,1.f,true).AbilityTile(0).GetCenter());
        break;
    case 27: {
        Check(TEXT("the plus opens the test skill panel at zero XP"),AbilityMenuOpen&&Kills==0);
        const FEdgeDocks TestDocks(Height/Scale,BuildTowerCount,0,1.f,true);
        Click(TestDocks.SkillTile(int32(E::BlackSun)).GetCenter());
        break;
    }
    case 28:
        Check(TEXT("the HUD learns Black Sun on the first click in test mode"),
            AbilityProgress.Learned.Num()==1&&AbilityProgress.Find(E::BlackSun)&&Kills==0);
        Shot(TEXT("AbilityTestUnlock.png"));
        break;
    case 29: {
        Reset();NoticeTime=0.f;
        const int32 Pad=7;
        Build(Pad,2);
        LearnAbility(E::Shield);
        CameraFocus=Pads[Pad].Position;
        const FVector Offset(1150,1400,1580);
        Camera->SetWorldLocationAndRotation(CameraFocus+Offset,(-Offset).Rotation());
        CastAbility(E::Shield,FVector2D(Pads[Pad].Position));
        SequenceAt=GameTime;
        break;
    }
    case 30: {
        GameTime=SequenceAt+3.2f;
        UpdateShieldDome();
        auto* Surface=Cast<UMaterialInstanceDynamic>(ShieldDome->GetMaterial(0));
        const auto OriginalAtlas=[Surface](FName Parameter) {
            const auto* Atlas=Surface?Cast<UTexture2D>(Surface->K2_GetTextureParameterValue(Parameter)):nullptr;
            return Atlas&&Atlas->GetSizeX()==1024&&Atlas->GetSizeY()==1024&&Atlas->GetNumMips()==11&&Atlas->GetPixelFormat()==PF_DXT5;
        };
        Check(TEXT("the Virex shield uses both original BC3 atlases and all mip levels"),
            ShieldDome->IsVisible()&&OriginalAtlas(TEXT("ColorAtlas"))&&OriginalAtlas(TEXT("SurfaceAtlas")));
        const UStaticMesh* DomeMesh=ShieldDome->GetStaticMesh();
        const auto* Cells=Surface?Cast<UTexture2D>(Surface->K2_GetTextureParameterValue(TEXT("CellTile"))):nullptr;
        Check(TEXT("the rounder Virex dome uses the original unscaled honeycomb tile"),
            DomeMesh&&DomeMesh->GetNumTriangles(0)==7680&&Cells&&Cells->GetSizeX()==68&&Cells->GetSizeY()==68);
        Shot(TEXT("ProtectiveDome.png"));
        break;
    }
    case 31: {
        GameTime=SequenceAt+9.f;
        UpdateShieldDome();
        auto* Surface=Cast<UMaterialInstanceDynamic>(ShieldDome->GetMaterial(0));
        const float Angle=FMath::DegreesToRadians(2.7f);
        Check(TEXT("the Virex shimmer and cupola tilt follow the original game clock"),
            Surface&&FMath::IsNearlyEqual(Surface->K2_GetScalarParameterValue(TEXT("DomeAge")),9.f)&&
            FMath::IsNearlyEqual(Surface->K2_GetScalarParameterValue(TEXT("DomeSway")),Angle)&&
            ShieldDome->GetComponentQuat().Equals(FQuat(FVector::YAxisVector,Angle)));
        Shot(TEXT("ProtectiveDomeSway.png"));
        break;
    }
    case 32:
        GameTime=SequenceAt+SiegeAbilitySpec(E::Shield).Duration;
        UpdateAbilities();UpdateShieldDome();
        Check(TEXT("the protective dome disappears when the ability expires"),!ShieldDome->IsVisible());
        break;
    case 33: {
        SequenceAt=-1.f;
        Reset();SetPaused(false);NoticeTime=0.f;
        PreviewImpacts.Reset();
        PreviewElapsed=0.f;
        PreviewChargeFrame=0;
        bCapturedSalvoEnd=false;
        PreviewSunStartWidth=0.f;
        CameraFocus={TerrainCenterX,0,0};
        const FVector Offset=CameraOrbit.Vector()*CameraZoom;
        Camera->SetWorldLocationAndRotation(CameraFocus+Offset,(-Offset).Rotation());
        Click(SiegeHUDStyle::BlackSunLaserButton.GetCenter());
        break;
    }
    case 34: {
        Check(TEXT("the preview HUD button starts its own sequence without learning or casting an ability"),
            BlackSunLaserAge>0.f&&!CanPreviewBlackSunLaser()&&CanPreviewFireLaser()&&
            AbilityProgress.Areas.IsEmpty()&&AbilityProgress.Learned.IsEmpty());
        Check(TEXT("the preview spiral uses the standard Black Sun charge clock"),
            FMath::IsNearlyEqual(BlackSunLaserAge,PreviewElapsed,.10f));
        Check(TEXT("overhead bursts schedule a short explosion sample"),
            BlackSunOverheadExplosionSounds.Num()==2&&BlackSunNextExplosionAudioTime>0.);
        const auto* BeamAudio=BlackSunOverheadAudio.Get();
        SetPaused(true);
        const bool bAudioPaused=BeamAudio&&BeamAudio->GetPlayState()==EAudioComponentPlayState::Paused;
        SetPaused(false);
        Check(TEXT("the Black Sun beam audio pauses and resumes on the same component"),
            bAudioPaused&&BeamAudio==BlackSunOverheadAudio.Get()&&BeamAudio->GetPlayState()==EAudioComponentPlayState::Playing);
        Check(TEXT("the looping Black Sun audio follows a beam contact"),
            BeamAudio&&BlackSunOverheadLoop&&BeamAudio->Sound==BlackSunOverheadLoop&&BlackSunOverheadLoop->IsLooping()&&
            !BlackSunOverheadHits.IsEmpty()&&BeamAudio->GetComponentLocation().Equals(BlackSunOverheadHits[0]->GetComponentLocation()));
        float Opacity=0.f;
        const auto* Collection=BlackSunBeamParameters?GetWorld()->GetParameterCollectionInstance(BlackSunBeamParameters):nullptr;
        const auto* LegacyShafts=StrikeVisuals->GetProcMeshSection(SiegeStrike::SunShaftTextureSection);
        Check(TEXT("six archive beams fade in over the preview spiral"),
            BlackSunOverheadBeams.Num()==SiegeStrike::SunBeamCount&&
            Algo::AllOf(BlackSunOverheadBeams,[this](const auto& Beam) {
                return Beam->IsActive()&&Beam->GetAsset()==BlackSunOverheadBeam;
            })&&Collection&&Collection->GetScalarParameterValue(TEXT("BeamOpacity"),Opacity)&&
            Opacity>.20f&&Opacity<.90f&&(!LegacyShafts||!LegacyShafts->bSectionVisible));
        Shot(TEXT("BlackSunPreviewOverheadBeams.png"));
        break;
    }
    case 35: {
        const int32 VioletProjectiles=Algo::CountIf(ActiveCombatExplosions,[&](const auto& Item) {
            return IsFireLaserAtScale(Item.Key,FireLaserProjectile,BlackSunLaserEffectScale*.8f)&&
                HasVioletTint(Item.Key);
        });
        const auto* Energy=StrikeVisuals->GetProcMeshSection(0);
        const auto* Shafts=StrikeVisuals->GetProcMeshSection(SiegeStrike::SunShaftTextureSection);
        const auto* Sun=StrikeVisuals->GetProcMeshSection(1);
        Check(TEXT("the violet sun stays visible as the salvo launches"),Sun&&Sun->bSectionVisible);
        Check(TEXT("the Black Sun beam loop stops when the spiral ends"),!BlackSunOverheadAudio);
        Check(TEXT("the preview fires its reduced Niagara trail with its mesh core and no orbital plasma ribbon"),
            VioletProjectiles>0&&!BlackSunLaserCores.IsEmpty()&&BlackSunLaserCores[0]->IsVisible()&&
            (!Energy||!Energy->bSectionVisible)&&(!Shafts||!Shafts->bSectionVisible)&&
            BlackSunOverheadBeams.IsEmpty()&&BlackSunOverheadHits.IsEmpty()&&PreviewImpacts.IsEmpty());
        Check(TEXT("the Black Sun rays and trails launch violet and the Fire Laser keeps its own core material"),
            VioletProjectiles>0&&BlackSunLaserCoreMaterial&&FireLaserCore->GetMaterial(0)!=BlackSunLaserCoreMaterial&&
            !BlackSunLaserCores.IsEmpty()&&Algo::AllOf(BlackSunLaserCores,[this](const auto& Core) {
                return Core->GetMaterial(0)==BlackSunLaserCoreMaterial;
            }));
        PreviewOverheadAudioEnd=BlackSunNextExplosionAudioTime;
        Shot(TEXT("BlackSunLaserFirstShots.png"));
        break;
    }
    case 36: {
        const int32 Impacts=Algo::CountIf(ActiveCombatExplosions,[&](const auto& Item) {
            return IsPreviewImpact(Item.Key);
        });
        Check(TEXT("scaled Black Sun impacts overlap active projectiles"),Impacts>0&&!BlackSunLaserShots.IsEmpty());
        Check(TEXT("the Black Sun preview leaves one crater during its salvo"),GroundCraters.Num()==1);
        Check(TEXT("salvo impacts schedule a distinct heavier explosion sample"),
            BlackSunFinalExplosionSound&&!BlackSunOverheadExplosionSounds.Contains(BlackSunFinalExplosionSound)&&
            BlackSunFinalExplosionSound->GetDuration()>1.f&&BlackSunNextExplosionAudioTime>PreviewOverheadAudioEnd);
        int32 SpentTails=0;
        bool bTrailsMatchFlightPhase=true;
        for(const auto& [Component,Timer]:ActiveCombatExplosions) {
            if(!IsFireLaserAtScale(Component,FireLaserProjectile,BlackSunLaserEffectScale*.8f))continue;
            const bool bInFlight=BlackSunLaserShots.ContainsByPredicate([&](const auto& Shot) {
                return Shot.Trail.Get()==Component.Get();
            });
            SpentTails+=bInFlight?0:1;
            bTrailsMatchFlightPhase&=HasVioletTint(Component)==bInFlight;
        }
        Check(TEXT("every Black Sun trail switches from violet to the fire palette on impact"),
            SpentTails>0&&bTrailsMatchFlightPhase);
        const auto* Sun=StrikeVisuals->GetProcMeshSection(1);
        Check(TEXT("the violet sun remains visible through the salvo impacts"),Sun&&Sun->bSectionVisible);
        const int32 AirImpacts=Algo::CountIf(ActiveCombatExplosions,[&](const auto& Item) {
            if(HasVioletTint(Item.Key)||!IsFireLaserAtScale(Item.Key,BlackSunLaserImpact,PreviewAirImpactScale))return false;
            const FVector Position=Item.Key->GetComponentLocation();
            return Position.Z>WorldAt(Position.X,Position.Y,150.f).Z;
        });
        Check(TEXT("airborne and ground Black Sun explosions use the fire palette at 80 percent of their previous scale"),
            AirImpacts>0&&Impacts>AirImpacts);
        for(const auto* System:{FireLaserShockwave.Get(),FireLaserSparks.Get(),FireLaserSmoke.Get()}) {
            Check(TEXT("ground impact particles keep the fire palette and use 80 percent of their previous scale"),
                Algo::CountIf(ActiveCombatExplosions,[&](const auto& Item){
                    return !HasVioletTint(Item.Key)&&IsFireLaserAtScale(Item.Key,System,PreviewEffectScale);
                })>0);
        }
        const auto* Shape=LoadObject<UTexture2DArray>(nullptr,
            TEXT("/Game/CinematicFX/Textures/T_BlackSunImpactShape.T_BlackSunImpactShape"));
        Check(TEXT("the compact explosion uses four detailed 2048-square shape pages"),
            Shape&&Shape->GetSizeX()==2048&&Shape->GetSizeY()==2048&&Shape->GetArraySize()==4);
        TArray<float> LaunchAges;
        for(const auto& LaserShot:BlackSunLaserShots)LaunchAges.Add(LaserShot.LaunchAge);
        LaunchAges.Sort();
        bool bEvenCadence=LaunchAges.Num()>=3;
        for(int32 Index=1;Index<LaunchAges.Num();++Index)
            bEvenCadence&=FMath::IsNearlyEqual(LaunchAges[Index]-LaunchAges[Index-1],BlackSunLaserLaunchInterval,.025f);
        Check(TEXT("air and ground projectiles share a cadence with bounded timing variation"),bEvenCadence);
        Shot(TEXT("BlackSunLaserImpacts.png"));
        break;
    }
    case 37:
        Click(SiegeHUDStyle::FireLaserButton.GetCenter());
        break;
    case 38: {
        const int32 StandaloneImpacts=Algo::CountIf(ActiveCombatExplosions,[&](const auto& Item) {
            return IsFireLaserAtScale(Item.Key,FireLaserImpact,FireLaserEffectScale*FireLaserImpactScaleMultiplier);
        });
        const int32 CompactImpacts=Algo::CountIf(ActiveCombatExplosions,[&](const auto& Item){
            return IsPreviewImpact(Item.Key);
        });
        Check(TEXT("Fire Laser can fire independently of the Black Sun preview"),
            FireLaserAge>0.f&&BlackSunLaserAge>0.f&&AbilityProgress.Areas.IsEmpty()&&
            StandaloneImpacts>0&&CompactImpacts>0&&FireLaserImpact!=BlackSunLaserImpact);
        Shot(TEXT("BlackSunLaserWithStandalone.png"));
        break;
    }
    case 39: {
        const auto* Sun=StrikeVisuals->GetProcMeshSection(1);
        Check(TEXT("the violet sun stays gone after the explosions"),Sun&&!Sun->bSectionVisible);
        Shot(TEXT("BlackSunPreviewAfterSalvo.png"));
        Check(TEXT("every Black Sun preview ray produces an explosion"),PreviewImpacts.Num()==BlackSunLaserRayCount);
        Check(TEXT("the preview crater expires without new craters from later rays"),GroundCraters.IsEmpty());
        Check(TEXT("all preview projectiles finish the shorter salvo and clear their cores"),
            BlackSunLaserSalvoDuration<3.f&&
            BlackSunNextAirRay==BlackSunLaserAirRayCount&&BlackSunNextGroundRay==BlackSunLaserGroundRayCount&&
            BlackSunLaserShots.IsEmpty()&&Algo::AllOf(BlackSunLaserCores,[](const auto& Core){return !Core->IsVisible();}));
        Reset();
        Check(TEXT("reset clears the preview projectiles and hides the standalone projectile"),
            CanPreviewFireLaser()&&CanPreviewBlackSunLaser()&&BlackSunLaserShots.IsEmpty()&&
            FireLaserCore&&!FireLaserCore->IsVisible());
        break;
    }
    case 40: {
        const FVector Offset=CameraOrbit.Vector()*4000.;
        Camera->SetWorldLocationAndRotation(CameraFocus+Offset,(-Offset).Rotation());
        const FVector Side=Camera->GetRightVector().GetSafeNormal2D()*630.;
        const FVector Left=CameraFocus-Side,Right=CameraFocus+Side;
        FFireLaserShot Previous{},Compact{};
        Previous.Impact=WorldAt(Left.X,Left.Y,10.f);
        Previous.Scale=BlackSunLaserEffectScale*BeforeReduction/BlackSunLaserParticleScaleMultiplier;
        Previous.GroundRay=0;
        Compact.Impact=WorldAt(Right.X,Right.Y,10.f);
        Compact.Scale=BlackSunLaserEffectScale;
        Compact.GroundRay=0;
        SpawnFireLaserImpact(Previous,true);
        SpawnFireLaserImpact(Compact,true);
        break;
    }
    case 41:
        Shot(TEXT("BlackSunImpactScaleComparison.png"));
        break;
    case 42:
        ClearCombatExplosions();
        Click(SiegeHUDStyle::FireLaserButton.GetCenter());
        break;
    case 43:
        Shot(TEXT("FireLaserImpactReference.png"));
        break;
    default:
        UE_LOG(LogTemp,Display,TEXT("ABILITY REVIEW %dx%d: %s"),Width,Height,Passed?TEXT("PASS"):TEXT("FAIL"));
        FPlatformMisc::RequestExitWithStatus(false,Passed?0:1);
        break;
    }
}
