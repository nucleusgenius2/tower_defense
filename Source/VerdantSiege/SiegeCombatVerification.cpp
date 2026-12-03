#include "SiegeWorld.h"
#include "Algo/Count.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Camera/CameraComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "Components/SpotLightComponent.h"
#include "Engine/Texture2D.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/PlatformTime.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealClient.h"

void ASiegeGameMode::VerifyCombat(TFunctionRef<void(const TCHAR*,bool)> Check) {
    Reset();Gold=100000;
    bool AllTypes=true,AllTiers=true;
    for(int32 Kind=0;Kind<TowerTypes;++Kind) {
        AllTypes&=Build(Kind,Kind);int32 Previous=Pads[Kind].Parts.Num();
        for(int32 Tier=2;Tier<=MaxTowerLevel;++Tier) {
            const int32 Before=Gold;Upgrade(Kind);
            AllTiers&=Pads[Kind].Level==Tier&&Gold==Before-100*(Tier-1)&&Pads[Kind].Parts.Num()>Previous&&
                TowerDamage(Kind,Tier)>TowerDamage(Kind,Tier-1)&&TowerRange(Kind,Tier)>TowerRange(Kind,Tier-1)&&TowerReload(Kind,Tier)<TowerReload(Kind,Tier-1);
            Previous=Pads[Kind].Parts.Num();
        }
        const int32 Before=Gold;Upgrade(Kind);AllTiers&=Gold==Before&&Pads[Kind].Level==4;
    }
    Check(TEXT("all eight tower types build"),AllTypes);
    Check(TEXT("each tower has three paid visible upgrades with stronger stats and a cap"),AllTiers);
    Check(TEXT("invalid type cannot build or start placement"),!Build(8,TowerTypes));
    for(int32 Kind=0;Kind<TowerTypes;++Kind) {
        Reset();Gold=100000;Build(0,Kind);SpawnHorde(3);
        for(int32 I=0;I<3;++I){auto& O=Orcs[I];O.Position=FVector2f(Pads[0].Position.X+400+I*18,Pads[0].Position.Y);O.Kind=I;O.Health=10000;}
        UpdateTowers(.11f);
        const bool Delayed=Kind==0||Kind==1||Kind==3||Kind==7;
        if(Delayed)Check(*FString::Printf(TEXT("type %d projectile does not deal early damage"),Kind),Orcs[0].Health==10000&&Orcs[1].Health==10000&&Orcs[2].Health==10000);
        UpdateWeaponFX(4);
        const float Hit=10000-TowerDamage(Kind,1);
        const bool Splash=Kind==1||Kind==5;
        const bool OK=Kind==3?FMath::IsNearlyEqual(Orcs[2].Health,Hit)&&Orcs[0].Health==10000&&Orcs[1].Health==10000:
            FMath::IsNearlyEqual(Orcs[1].Health,Hit)&&Orcs[2].Health==10000&&(Splash?FMath::IsNearlyEqual(Orcs[0].Health,Hit):Orcs[0].Health==10000);
        Check(*FString::Printf(TEXT("type %d applies exact damage with correct ground air and splash isolation"),Kind),OK);
    }
    Reset();Wave=1;SpawnHorde(96,true);UpdateCrowd();
    int32 Tanks=0,Air=0;TSet<int32> Ids;
    for(const auto& O:Orcs){Tanks+=O.Kind==1;Air+=O.Kind==2;Ids.Add(O.Id);}
    Check(TEXT("regular waves contain infantry Hunter tanks and airborne copters with unique IDs"),Tanks==4&&Air==8&&Ids.Num()==96);
    Check(TEXT("original 3D tank and aircraft meshes render independently of infantry sprites"),TankBodies->GetInstanceCount()==Tanks&&Copters->GetInstanceCount()==Air&&TankBodies->GetStaticMesh()&&Copters->GetStaticMesh());
    const FVector AirAt=EnemyLocation(Orcs[8]);Check(TEXT("copters fly above the terrain"),AirAt.Z-Height(AirAt.X,AirAt.Y)>300);
    const float AirHP=Orcs[8].Health;
    for(int32 Kind:{0,1,2,4,5})Damage(8,9999,Kind);
    Check(TEXT("ground weapons cannot damage copters even through direct damage entry"),Orcs[8].Alive&&Orcs[8].Health==AirHP);
    bool SourceMaps=true;
    for(auto M:CombatModelMaterials)for(const TCHAR* Channel:{TEXT("Color"),TEXT("Surface"),TEXT("NormalMap")}) {
        auto* T=Cast<UTexture2D>(M->K2_GetTextureParameterValue(Channel));SourceMaps&=T&&T->GetSizeX()<=2048&&T->GetSizeY()<=2048;
    }
    Check(TEXT("original model colour emission and normal maps are present within 2048px"),SourceMaps);
    const FLinearColor MissileTeam=CombatModelMaterials.Last()->K2_GetVectorParameterValue(TEXT("Team"));
    Check(TEXT("EDF missile markings use the blue team palette"),MissileTeam.B>MissileTeam.G&&MissileTeam.G>MissileTeam.R);
    bool CheapLODs=true;
    for(auto* Component:{TankBodies.Get(),Copters.Get(),Missiles.Get()}) {
        const UStaticMesh* Mesh=Component->GetStaticMesh();const auto* Render=Mesh->GetRenderData();
        CheapLODs&=Render->LODResources.Num()==3;
        if(Render->LODResources.Num()==3)CheapLODs&=Render->LODResources[1].GetNumTriangles()<=Render->LODResources[0].GetNumTriangles()*.35f&&Render->LODResources[2].GetNumTriangles()<=Render->LODResources[0].GetNumTriangles()*.12f;
    }
    Check(TEXT("each real 3D model has medium and distant geometry budgets below 35 and 12 percent"),CheapLODs);
    Reset();SpawnHorde(6);
    for(int32 I=0;I<Orcs.Num();++I){Orcs[I].Kind=1;Orcs[I].Position=FVector2f(2000+(I/3)*360,((I%3)-1)*185);}
    const FTransform SavedCamera=Camera->GetComponentTransform();
    const FVector LightTarget=WorldAt(2200,0,40),LightEye=LightTarget+FVector(1050,600,850);
    Camera->SetWorldLocationAndRotation(LightEye,(LightTarget-LightEye).Rotation());
    UpdateWeaponFX(0);
    const auto IsLit=[](auto L){return L->IsVisible();};
    Check(TEXT("six visible Hunters each have two short soft headlights"),HeadlampOffsets.Num()==2&&
        Algo::CountIf(HeadlightLights,IsLit)==12&&Algo::CountIf(HeadlightLights,[](auto L){
            return L->IsVisible()&&L->IntensityUnits==ELightUnits::Lumens&&L->Intensity<20.f&&
                L->AttenuationRadius<250.f&&L->InnerConeAngle<L->OuterConeAngle*.25f;
        })==12);
    Camera->SetWorldRotation((LightEye-LightTarget).Rotation());
    UpdateWeaponFX(0);
    Check(TEXT("tank spotlights turn off when their reach is outside the camera view"),Algo::CountIf(HeadlightLights,IsLit)==0);
    Camera->SetWorldTransform(SavedCamera);
    Reset();Gold=100000;Build(0,3);SpawnHorde(2);
    for(int32 I=0;I<2;++I){Orcs[I].Kind=2;Orcs[I].Health=10000;Orcs[I].Position=FVector2f(Pads[0].Position.X+400+I*18,Pads[0].Position.Y);}
    UpdateTowers(.11f);const int32 Victim=1;Damage(Victim,20000,3);UpdateCrowd();
    UpdateWeaponFX(5);
    Check(TEXT("missile never damages another copter after its target dies and indices compact"),Orcs.Num()==1&&Orcs[0].Health==10000);
    Reset();Gold=100000;Build(0,3);SpawnHorde(1);
    Orcs[0].Kind=2;Orcs[0].Health=10000;
    Orcs[0].Position=FVector2f(Pads[0].Position.X+850,Pads[0].Position.Y+420);
    UpdateTowers(.11f);
    const auto* Shot=Effects.FindByPredicate([](const FSiegeEffect& E){return E.Kind==5;});
    const float Flight=Shot?Shot->MaxLife:0;
    UpdateWeaponFX(Flight*.54f);
    FTransform Rocket,Flame;
    const auto* Wake=MissileWakeMesh->GetProcMeshSection(0);
    constexpr int32 RingSides=FSiegeMissileWakePoint::RingSides;
    const bool Joined=Wake&&Wake->ProcVertexBuffer.Num()>=2*RingSides
        &&Wake->ProcVertexBuffer.Num()%RingSides==0
        &&Wake->ProcIndexBuffer.Num()==(Wake->ProcVertexBuffer.Num()/RingSides-1)*RingSides*6;
    auto RingCenter=[](const FProcMeshSection& Section) {
        return (Section.ProcVertexBuffer[0].Position+Section.ProcVertexBuffer[RingSides/2].Position)*.5;
    };
    const FVector FirstPoint=Joined?RingCenter(*Wake):FVector::ZeroVector;
    Check(TEXT("the joined missile wake has a round cross section"),
        Joined&&FVector::CrossProduct(Wake->ProcVertexBuffer[0].Position-FirstPoint,
                                     Wake->ProcVertexBuffer[RingSides/4].Position-FirstPoint).SizeSquared()>1);
    const bool InFlight=Missiles->GetInstanceTransform(0,Rocket,true)&&WeaponFX->GetInstanceTransform(0,Flame,true)
        &&Joined&&CombatSmoke->GetInstanceCount()==0;
    const FVector FlameStart=Flame.GetLocation()+Flame.GetUnitAxis(EAxis::X)*Flame.GetScale3D().X*50;
    Check(TEXT("EDF engine flame starts at the model nozzle and emits a smoke trail"),
        InFlight&&FlameStart.Equals(Rocket.TransformPosition(FVector(-7.382991,0,1.209602)),.1));
    Orcs[0].Position.Y+=130;
    UpdateWeaponFX(0);
    FTransform Retargeted;
    const auto* RetargetedWake=MissileWakeMesh->GetProcMeshSection(0);
    Check(TEXT("guidance moves the rocket while emitted smoke stays in world space"),
        InFlight&&Missiles->GetInstanceTransform(0,Retargeted,true)&&RetargetedWake&&RetargetedWake->ProcVertexBuffer.Num()>=RingSides
        &&FVector::DistSquared(Rocket.GetLocation(),Retargeted.GetLocation())>100
        &&RingCenter(*RetargetedWake).Equals(FirstPoint,.1));
    UpdateWeaponFX(Flight*.46f+.075f);
    const auto* LingeringWake=MissileWakeMesh->GetProcMeshSection(0);
    Check(TEXT("the continuous smoke volume lingers after impact"),
        Missiles->GetInstanceCount()==0&&LingeringWake&&!LingeringWake->ProcIndexBuffer.IsEmpty());
    UpdateWeaponFX(1.7f);
    const auto* ExpiredWake=MissileWakeMesh->GetProcMeshSection(0);
    Check(TEXT("missile wake fully dissipates"),MissileWakes.IsEmpty()&&(!ExpiredWake||ExpiredWake->ProcIndexBuffer.IsEmpty()));
    FString SaveDir;
    if(FParse::Value(FCommandLine::Get(),TEXT("SiegeSaveDir="),SaveDir)&&!IFileManager::Get().FileExists(*SaveSlotPath(3))) {
        Reset();Gold=100000;Wave=2;SpawnHorde(48,true);Build(0,5);Upgrade(0);Upgrade(0);Upgrade(0);
        Effects.Add({EnemyLocation(Orcs[0]),EnemyLocation(Orcs[8]),.3f,.6f,5,75,Orcs[8].Id,0});
        const bool Saved=SaveSlot(3);Reset();const bool Loaded=LoadSlot(3);
        int32 LoadedTanks=0,LoadedAir=0;for(const auto& O:Orcs){LoadedTanks+=O.Kind==1;LoadedAir+=O.Kind==2;}
        Check(TEXT("save load preserves enemy classes stable projectile targets and fourth tower level"),Saved&&Loaded&&LoadedTanks==2&&LoadedAir==4&&Pads[0].Kind==5&&Pads[0].Level==4&&Effects.Num()==1&&Effects[0].TargetId==Orcs[8].Id);
        IFileManager::Get().Delete(*SaveSlotPath(3));
    }
    Reset();VerifyVeterancy(Check);
}

void ASiegeGameMode::ReviewCombat() {
    static int32 Shot=-1;static double Last=0;static bool Captured=false,Passed=true;
    static FString Dir;
    const double Now=FPlatformTime::Seconds();
    if(Shot==-1) {
        if(!FParse::Value(FCommandLine::Get(),TEXT("SiegeVerificationDir="),Dir)||!FPaths::ConvertRelativePathToFull(Dir).StartsWith(TEXT("F:/"))) {FPlatformMisc::RequestExitWithStatus(false,1);return;}
        IFileManager::Get().MakeDirectory(*Dir,true);TArray<TSharedPtr<FJsonValue>> Checks;
        VerifyCombat([&](const TCHAR* Name,bool OK){auto C=MakeShared<FJsonObject>();C->SetStringField(TEXT("name"),Name);C->SetBoolField(TEXT("passed"),OK);Checks.Add(MakeShared<FJsonValueObject>(C));Passed&=OK;UE_LOG(LogTemp,Display,TEXT("COMBAT CHECK %s: %s"),Name,OK?TEXT("PASS"):TEXT("FAIL"));});
        auto Report=MakeShared<FJsonObject>();Report->SetBoolField(TEXT("passed"),Passed);Report->SetArrayField(TEXT("checks"),Checks);FString JSON;
        auto Writer=TJsonWriterFactory<>::Create(&JSON);FJsonSerializer::Serialize(Report,Writer);FFileHelper::SaveStringToFile(JSON,*(Dir/TEXT("CombatChecks.json")));
        Shot=0;
    }
    const TCHAR* Names[]={TEXT("Guardian"),TEXT("Artillery"),TEXT("Giant"),TEXT("AntiAir"),TEXT("Fortress"),TEXT("Commander"),TEXT("Tiers"),TEXT("Army"),TEXT("Overview"),TEXT("Headlights"),TEXT("AntiAirClose"),TEXT("AntiAirWake")};
    constexpr int32 PerformanceShot=UE_ARRAY_COUNT(Names);
    if(Shot==PerformanceShot) {
        static double Begin=0,Previous=0;static TArray<float> Frames;
        if(Begin==0) {
            Reset();DesignPhoto=false;Stress=true;Lives=1000000;Gold=100000;SpawnHorde(8000,true);
            for(int32 I=0;I<Orcs.Num();++I){Orcs[I].Kind=I<4000?0:I<6000?1:2;Orcs[I].Health=1000000;}
            for(int32 I=0;I<Pads.Num();++I)Build(I,I%TowerTypes);
            const FVector Target(2400,0,0),Eye(3150,4000,5700);Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
            Begin=Previous=Now;UpdateCrowd();return;
        }
        const float Frame=Now-Previous;Previous=Now;
        if(Now-Begin>2)Frames.Add(Frame*1000);
        const float Dt=FMath::Min(Frame,.05f);GameTime+=Dt;Simulate(Dt);UpdateTowers(Dt);UpdateCrowd();UpdateWeaponFX(Dt);
        if(Now-Begin>10) {
            double Mean=0;for(float F:Frames)Mean+=F;Mean/=FMath::Max(1,Frames.Num());Frames.Sort();
            auto R=MakeShared<FJsonObject>();R->SetNumberField(TEXT("units"),Alive);R->SetNumberField(TEXT("infantry"),4000);
            R->SetNumberField(TEXT("real_tank_instances"),TankBodies->GetInstanceCount());R->SetNumberField(TEXT("real_copter_instances"),Copters->GetInstanceCount());
            R->SetNumberField(TEXT("mean_fps"),1000/Mean);R->SetNumberField(TEXT("p95_frame_ms"),Frames[FMath::Min(Frames.Num()-1,FMath::FloorToInt(Frames.Num()*.95f))]);
            const int32 LitHeadlights=Algo::CountIf(HeadlightLights,[](auto L){return L->IsVisible();});
            R->SetNumberField(TEXT("simulation_ms"),SimMilliseconds);R->SetNumberField(TEXT("real_headlights"),LitHeadlights);
            R->SetNumberField(TEXT("weapon_light_budget"),CombatLights.Num());R->SetStringField(TEXT("gpu"),FPlatformMisc::GetPrimaryGPUBrand());
            bool Finite=true;for(const auto& O:Orcs)Finite&=!O.Position.ContainsNaN()&&!O.Velocity.ContainsNaN();
            const bool OK=Finite&&Alive==8000&&TankBodies->GetInstanceCount()==2000&&Copters->GetInstanceCount()==2000&&LitHeadlights==8&&Frames.Num()>10;
            R->SetBoolField(TEXT("all_positions_and_velocities_finite"),Finite);
            R->SetBoolField(TEXT("passed"),OK);FString JSON;auto W=TJsonWriterFactory<>::Create(&JSON);FJsonSerializer::Serialize(R,W);FFileHelper::SaveStringToFile(JSON,*(Dir/TEXT("MixedArmyPerformance.json")));
            FScreenshotRequest::RequestScreenshot(Dir/TEXT("MixedArmy8000.png"),true,false);
            UE_LOG(LogTemp,Display,TEXT("MIXED ARMY: 8000 units, 2000 tanks, 2000 copters, %.1f FPS, simulation %.2fms, 8 headlights"),1000/Mean,SimMilliseconds);
            Shot=PerformanceShot+1;Last=Now;Passed&=OK;
        }
        return;
    }
    if(Shot==PerformanceShot+1){if(Now-Last>1)FPlatformMisc::RequestExitWithStatus(false,Passed?0:1);return;}
    if(Now-Last<1.2)return;
    if(Captured){Captured=false;++Shot;if(Shot>=PerformanceShot){Last=0;return;}}
    else if(Last>0){UE_LOG(LogTemp,Display,TEXT("COMBAT PHOTO capture %s"),Names[Shot]);FScreenshotRequest::RequestScreenshot(Dir/(FString(Names[Shot])+TEXT(".png")),true,false);Captured=true;Last=Now;return;}
    Reset();Gold=100000;Paused=true;DesignPhoto=Shot>=10;
    const bool MissilePhoto=Shot==3||Shot>=10;
    if(Shot<6||MissilePhoto) {
        Build(4,MissilePhoto?3:Shot);Selected=DesignPhoto?INDEX_NONE:4;
        const FVector P=Pads[4].Position;SpawnHorde(MissilePhoto?1:7);
        for(int32 I=0;I<Orcs.Num();++I){Orcs[I].Position=MissilePhoto?FVector2f(P.X+755,P.Y+535):FVector2f(P.X+360+I*45,P.Y+460);Orcs[I].Kind=MissilePhoto?2:I==6?1:0;Orcs[I].Health=10000;}
        UpdateTowers(.11f);
        if(MissilePhoto) {
            if(const auto* Missile=Effects.FindByPredicate([](const FSiegeEffect& E){return E.Kind==5;})) {
                const float Elapsed=Shot==11?Missile->MaxLife+.12f:Missile->MaxLife*.66f;
                UpdateWeaponFX(Elapsed);
            }
        } else for(auto& E:Effects){E.Life=E.MaxLife*.43f;E.TargetId=0;}
        if(Shot==1)Effects.Add({EnemyLocation(Orcs[1]),EnemyLocation(Orcs[1]),.6f,.9f,11,0,0,300});
        FVector Target=P+(MissilePhoto?FVector(365,270,160):FVector(250,220,80));
        FVector Eye=Target+FVector(1000,-1400,1400);
        if(Shot==10) {
            FTransform Rocket;
            if(Missiles->GetInstanceTransform(0,Rocket,true)) {
                const FVector Forward=Rocket.GetUnitAxis(EAxis::X);
                const FVector Side=FVector::CrossProduct(Forward,FVector::UpVector).GetSafeNormal();
                Target=Rocket.GetLocation()-Forward*48;
                Eye=Target+Side*330+FVector(0,0,140);
            }
        }
        Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    } else if(Shot==6) {
        for(int32 I=0;I<4;++I){Build(3+I,2);for(int32 T=0;T<I;++T)Upgrade(3+I);}
        Selected=5;const FVector Target=(Pads[3].Position+Pads[6].Position)*.5+FVector(0,0,90),Eye=Target+FVector(700,-1550,1600);
        Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    } else if(Shot==7) {
        SpawnHorde(12);for(int32 I=0;I<Orcs.Num();++I){Orcs[I].Position=FVector2f(1800+(I%4)*230,-180+(I/4)*200);Orcs[I].Kind=I<4?1:I<8?2:0;}
        UpdateCrowd();const FVector Target=WorldAt(2200,40,120),Eye=Target+FVector(1100,1500,1200);Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    } else if(Shot==8) {
        for(int32 I=0;I<Pads.Num();++I)Build(I,I%TowerTypes);Wave=3;SpawnHorde(100,true);UpdateCrowd();UpdateTowers(.11f);UpdateWeaponFX(0);
        const FVector Target(2400,0,0),Eye(3150,4000,5700);Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());Selected=4;
    } else {
        SpawnHorde(6);for(int32 I=0;I<Orcs.Num();++I){Orcs[I].Kind=1;Orcs[I].Position=FVector2f(2000+(I/3)*360,((I%3)-1)*185);}
        const FVector Target=WorldAt(2200,0,45),Eye=Target+FVector(1050,600,850);Camera->SetWorldLocationAndRotation(Eye,(Target-Eye).Rotation());
    }
    NoticeTime=0;UpdateCrowd();UpdateWeaponFX(0);
    UE_LOG(LogTemp,Display,TEXT("COMBAT PHOTO prepared %s"),Names[Shot]);Last=Now;
}
