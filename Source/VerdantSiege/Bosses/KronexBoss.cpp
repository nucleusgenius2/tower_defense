#include "KronexBoss.h"
#include "SiegeWorld.h"

const FKronexBoss::FDamageSite FKronexBoss::DamageSites[]={
    {2,{-47.,-23.,24.},{-.3,-.8,.4}},
    {TurretPiece,{5.,27.,20.},{.1,.9,.4}},
    {1,{-31.,17.,12.},{-.6,.8,.2},LeftRearLeg},
    {2,{-49.,18.,25.},{-.25,.3,1.},RearDeckPlate},
    {GunPiece,{45.,-6.,7.},{.3,-.8,.4}},
    {1,{24.,-17.,12.},{.4,-.8,.3},RightFrontLeg},
    {TurretPiece,{-18.,0.,34.},{-.15,0.,1.}}
};

uint64 FKronexBoss::DetachedParts(int32 Stage) {
    uint64 Mask=0;
    for(int32 I=0;I<Stage;++I)Mask|=DamageSites[I].DetachedParts;
    return Mask;
}

void ASiegeGameMode::SpawnKronex(float X) {
    const int32 First=Orcs.Num();
    auto& Unit=Orcs.AddDefaulted_GetRef();
    Unit.Id=++TotalSpawned;
    Unit.Kind=FSiegeOrc::KronexKind;
    Unit.Health=Unit.BossMaxHealth=KronexHealth(Wave);
    Unit.Position={X,RoadCenter(X)};
    Unit.KronexResumeDistance=FKronexBoss::WalkBetweenScans;
    ++Alive;
    RegisterSpawnedEnemies(First);
    Notice=TEXT("Кронекс выходит на поле боя.");
    NoticeTime=5.f;
}

bool ASiegeGameMode::HasActiveKronex() const {
    return Alive>0&&Orcs.ContainsByPredicate([](const FSiegeOrc& Unit) {
        return Unit.Alive&&Unit.Kind==FSiegeOrc::KronexKind;
    });
}

bool ASiegeGameMode::CanLaunchKronexAttack() const {
    return ReadyToPlay&&TestMode&&!Finished&&!Stress&&!MenuOpen&&Orcs.Num()<16000&&!HasActiveKronex();
}

void ASiegeGameMode::LaunchKronexAttack() {
    if(!CanLaunchKronexAttack())return;
    double StartX=CameraFocus.X-450.;
    double NearestTowerDistance=TNumericLimits<double>::Max();
    for(const auto& Pad:Pads) {
        if(Pad.Kind<0)continue;
        const double DistanceSquared=FVector::DistSquared2D(Pad.Position,CameraFocus);
        if(DistanceSquared>=NearestTowerDistance)continue;
        NearestTowerDistance=DistanceSquared;
        StartX=Pad.Position.X-480.;
    }
    SpawnKronex(FMath::Clamp(static_cast<float>(StartX),MapEntranceX+65.f,4000.f));
    SetPaused(false);
}

void ASiegeGameMode::OnKronexDamaged(const FSiegeOrc& Unit,float PreviousHealth) {
    const int32 Before=FKronexBoss::DamageStage(PreviousHealth,Unit.BossMaxHealth);
    const int32 Stage=FKronexBoss::DamageStage(Unit.Health,Unit.BossMaxHealth);
    if(Stage<=Before)return;
    const auto* Pose=KronexLastPose.Find(Unit.Id);
    if(!Pose)return;
    const auto& NewestSite=FKronexBoss::DamageSites[Stage-1];
    SpawnBossSparks((*Pose)[NewestSite.Piece],NewestSite);
    for(int32 Step=Before;Step<Stage;++Step) {
        const auto& Site=FKronexBoss::DamageSites[Step];
        if(Site.DetachedParts==0)continue;
        const int32 Attachment=static_cast<int32>(FMath::CountTrailingZeros64(Site.DetachedParts));
        const int32 Variant=(Unit.Id+Step)&1;
        constexpr float DetachmentExplosionScale=.36f;
        SpawnCombatExplosion(TankExplosionSystems[Variant],(*Pose)[Attachment].GetLocation(),DetachmentExplosionScale);

        for(int32 Piece=0;Piece<Pose->Num();++Piece) {
            if(!(Site.DetachedParts&(1ull<<Piece)))continue;
            const FTransform& Part=(*Pose)[Piece];
            const double Side=Part.GetLocation().Y>=Unit.Position.Y?1.:-1.;
            auto& Debris=KronexDebris.AddDefaulted_GetRef();
            Debris.Piece=Piece;
            Debris.BossId=Unit.Id;
            Debris.Pose=Part;
            Debris.Velocity=FVector(44.+Piece%4*16.+Unit.Velocity.X,Side*(98.+Piece%3*23.),115.+Piece%5*12.);
            Debris.SpinAxis=FVector(.45+Piece%3*.29,Side,.72).GetSafeNormal();
            Debris.LastTime=GameTime;
        }
    }
}

FVector ASiegeGameMode::KronexTowerContact(const FSiegePad& Tower) {
    return TowerStatusAnchor(Tower)-FVector(0,0,36);
}

int32 ASiegeGameMode::KronexTargetPad(const FSiegeOrc& Unit) const {
    if(Unit.KronexTargetTowerId==0)return INDEX_NONE;
    return Pads.IndexOfByPredicate([&](const FSiegePad& Pad) {
        return Pad.Kind>=0&&Pad.TowerId==Unit.KronexTargetTowerId;
    });
}

FRotator ASiegeGameMode::KronexRoadHeading(float X) const {
    return FVector(100.,RoadCenter(X+50.f)-RoadCenter(X-50.f),0.).Rotation();
}

bool ASiegeGameMode::AimKronex(FSiegeOrc& Unit,const FSiegePad* Target,float Dt) const {
    float Yaw=0.f,Pitch=0.f;
    if(Target) {
        const auto P=Unit.Position;
        const FRotator Road=KronexRoadHeading(P.X);
        const auto* Pose=KronexLastPose.Find(Unit.Id);
        // The S3O turret pivot is 28 units back and 73 units up from the root.
        const FVector Mount=Pose?(*Pose)[FKronexBoss::TurretPiece].GetLocation():
            WorldAt(P.X,P.Y,73.f*KronexScale)-Road.Vector()*(28.f*KronexScale);
        const FVector Contact=KronexTowerContact(*Target);
        const float WorldYaw=(Contact-Mount).Rotation().Yaw;
        Yaw=FMath::FindDeltaAngleDegrees(static_cast<float>(Road.Yaw),WorldYaw);
        const FVector GunPivot=Mount+FRotator(0,WorldYaw,0).Vector()*(14.f*KronexScale)+FVector(0,0,13.f*KronexScale);
        Pitch=(Contact-GunPivot).Rotation().Pitch;
    }
    const float Ease=1.f-FMath::Exp(-Dt*8.f);
    const auto AdvanceAngle=[&](float Current,float Desired,float SpeedPerSecond) {
        const float Delta=FMath::FindDeltaAngleDegrees(Current,Desired);
        return FMath::UnwindDegrees(Current+FMath::Clamp(Delta*Ease,-SpeedPerSecond*Dt,SpeedPerSecond*Dt));
    };
    Unit.KronexAimYaw=AdvanceAngle(Unit.KronexAimYaw,Yaw,FKronexBoss::TurretYawSpeed);
    Unit.KronexAimPitch=AdvanceAngle(Unit.KronexAimPitch,Pitch,FKronexBoss::GunPitchSpeed);
    return FMath::Abs(FMath::FindDeltaAngleDegrees(Unit.KronexAimYaw,Yaw))<1.5f&&
        FMath::Abs(FMath::FindDeltaAngleDegrees(Unit.KronexAimPitch,Pitch))<1.5f;
}

bool ASiegeGameMode::UpdateKronexAttack(FSiegeOrc& Unit,float Dt) {
    if(Dt<=0.f)return Unit.KronexHoldingPosition;
    if(Unit.Position.X>=MissionLength()||Unit.KronexTowersBurned>=KronexTowerLimit) {
        AimKronex(Unit,nullptr,Dt);
        return false;
    }
    int32 Target=KronexTargetPad(Unit);
    float BurnTime=Dt;
    if(Target==INDEX_NONE) {
        Unit.KronexFiring=false;
        if(Unit.KronexTargetTowerId>0) {
            // A sold tower has a different ID even if the player rebuilds on its pad.
            Unit.KronexTargetTowerId=0;
            Unit.KronexScanElapsed=0.f;
            Unit.KronexResumeDistance=Unit.TravelDistance+FKronexBoss::WalkBetweenScans;
        }
        if(Unit.TravelDistance<Unit.KronexResumeDistance) {
            AimKronex(Unit,nullptr,Dt);
            return false;
        }
        const float TimeToScan=FKronexBoss::ScanSeconds-Unit.KronexScanElapsed;
        if(TimeToScan>=Dt-UE_KINDA_SMALL_NUMBER) {
            Unit.KronexScanElapsed=FMath::Min(FKronexBoss::ScanSeconds,Unit.KronexScanElapsed+Dt);
            AimKronex(Unit,nullptr,Dt);
            return true;
        }
        BurnTime-=TimeToScan;
        Unit.KronexScanElapsed=0.f;
        float Nearest=FMath::Square(KronexAttackRange);
        for(int32 I=0;I<Pads.Num();++I) {
            const auto& Pad=Pads[I];
            if(Pad.Kind<0||Pad.TowerId<=0||Pad.Position.X<Unit.Position.X-45.f)continue;
            const float DistanceSquared=FVector2f::DistSquared(Unit.Position,FVector2f(Pad.Position.X,Pad.Position.Y));
            if(DistanceSquared>=Nearest)continue;
            Nearest=DistanceSquared;
            Target=I;
        }
        if(Target==INDEX_NONE) {
            Unit.KronexResumeDistance=Unit.TravelDistance+FKronexBoss::WalkBetweenScans;
            AimKronex(Unit,nullptr,Dt);
            return false;
        }
        Unit.KronexTargetTowerId=Pads[Target].TowerId;
    }

    auto& Tower=Pads[Target];
    const bool bAimed=AimKronex(Unit,&Tower,BurnTime);
    if(!Unit.KronexFiring) {
        // The rays follow the turn, then sweep the tower once the gun is on target.
        if(!bAimed)return true;
        const float TimeToScan=FKronexBoss::TargetScanSeconds-Unit.KronexScanElapsed;
        if(BurnTime<=TimeToScan) {
            Unit.KronexScanElapsed=FMath::Min(FKronexBoss::TargetScanSeconds,Unit.KronexScanElapsed+BurnTime);
            return true;
        }
        BurnTime-=TimeToScan;
        Unit.KronexScanElapsed=0.f;
        Unit.KronexFiring=true;
    }
    Tower.Health-=FKronexBoss::TowerDamagePerSecond*BurnTime*ShieldDamageMultiplier(Tower);
    if(Tower.Health>.01f)return true;

    const FVector Contact=KronexTowerContact(Tower);
    SpawnTowerExplosion(Tower);
    PlayCombatSound(ArtilleryImpactSound,Contact,.85f);
    ClearTower(Target);
    ++Unit.KronexTowersBurned;
    Unit.KronexTargetTowerId=0;
    Unit.KronexFiring=false;
    Unit.KronexResumeDistance=Unit.TravelDistance+FKronexBoss::WalkBetweenScans;
    return false;
}
