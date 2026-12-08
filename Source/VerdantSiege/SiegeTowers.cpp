#include "SiegeWorld.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"

const TCHAR* ASiegeGameMode::TowerModelId(int32 Kind) {
    static const TCHAR* Models[TowerTypes]={
        TEXT("B01"), TEXT("A01"), TEXT("A03"), TEXT("C03"),
        TEXT("A05"), TEXT("D05"), TEXT("C02"), TEXT("D01"), TEXT("D04")
    };
    return Models[Kind];
}

UMaterialInstanceDynamic* ASiegeGameMode::TowerMaterial(const FSiegePad& Pad) const {
    return Pad.Kind==TeslaTower && IsVeteran(Pad) ? VeteranTowerMaterials[Pad.Level-1] : TowerMaterials[Pad.Kind][Pad.Level-1];
}

void ASiegeGameMode::CreateTower(int32 Index) {
    CreateTower(Pads[Index]);
}

void ASiegeGameMode::CreateTower(FSiegePad& Pad) {
    for(int32 Index=Pad.Parts.Num()-1;Index>=0;--Index) Pad.Parts[Index]->DestroyComponent();
    Pad.Parts.Reset();
    Pad.Head=nullptr;
    Pad.Barrel=nullptr;
    if(Pad.Kind<0) {
        Pad.NextMuzzle=0;
        Pad.BarrelAim=FRotator::ZeroRotator;
        Pad.RankAnimationStart=-1.0;
        return;
    }

    const auto& Model=TowerModels[Pad.Kind];
    const FVector Seat=Pad.Position+FVector(0,0,16);
    auto* Material=TowerMaterial(Pad);
    auto Add=[&](UStaticMesh* Mesh, UStaticMeshComponent* Parent, FRotator Rotation) {
        auto* Part=NewObject<UStaticMeshComponent>(this);
        Part->SetStaticMesh(Mesh);
        Part->SetMaterial(0,Material);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCanEverAffectNavigation(false);
        Part->SetCastShadow(true);
        if(Parent) Part->SetupAttachment(Parent);
        else Part->SetWorldLocationAndRotation(Seat,Rotation);
        Part->RegisterComponent();
        Pad.Parts.Add(Part);
        return Part;
    };
    float Scale=1.f;
    if(Pad.Kind==1) Scale=1.15f;
    else if(Pad.Kind==TeslaTower) Scale=TeslaModelScale;
    Add(Model.Base,nullptr,FRotator::ZeroRotator)->SetRelativeScale3D(FVector(Scale));
    Pad.Head=Add(Model.Head,nullptr,FRotator(0,Pad.Aim,0));
    const float Armor=Pad.Kind==FortressTower?1.f:1.f+.05f*(Pad.Level-1);
    Pad.Head->SetRelativeScale3D(FVector(Armor*Scale,Armor*Scale,Scale));
    Pad.Barrel=Add(Model.Barrel,Pad.Head,FRotator::ZeroRotator);
    if(Pad.Kind==FortressTower)
        Pad.Barrel->SetMaterialByName(TEXT("FortressAccent"),IsVeteran(Pad)?VeteranFortressMaterial:Material);
    ApplyTowerBarrelAim(Pad);
}

FVector ASiegeGameMode::TowerMuzzle(const FSiegePad& Pad, int32 Index) const {
    return Pad.Barrel->GetComponentTransform().TransformPosition(FVector(TowerModels[Pad.Kind].Muzzles[Index]));
}

void ASiegeGameMode::ApplyTowerBarrelAim(const FSiegePad& Pad) const {
    const FVector LocalPivot=TowerModels[Pad.Kind].BarrelPivot;
    const FTransform& HeadToWorld=Pad.Head->GetComponentTransform();
    const FQuat Rotation=FRotator(Pad.BarrelAim.Pitch,Pad.Aim+Pad.BarrelAim.Yaw,0).Quaternion();
    const FVector Center=HeadToWorld.TransformPosition(LocalPivot);
    const FVector Origin=Center-Rotation.RotateVector(LocalPivot*HeadToWorld.GetScale3D());
    Pad.Barrel->SetWorldLocationAndRotation(Origin,Rotation);
}

bool ASiegeGameMode::TurnTower(FSiegePad& Pad,const FVector& Target,float Dt,double TurnRate) {
    const double TargetYaw=(Target-Pad.Position).Rotation().Yaw;
    const double Delta=FRotator::NormalizeAxis(TargetYaw-Pad.Aim);
    if(FMath::IsNearlyZero(Delta,.001))return true;
    const double MaxStep=TurnRate*Dt;
    const double Step=FMath::Clamp(Delta,-MaxStep,MaxStep);
    Pad.Aim=FRotator::NormalizeAxis(Pad.Aim+Step);
    Pad.Head->SetWorldRotation(FRotator(0,Pad.Aim,0));
    return FMath::Abs(Delta)<=MaxStep;
}

bool ASiegeGameMode::TurnTowerBarrel(FSiegePad& Pad,const FRotator& Desired,float Dt) {
    constexpr float BarrelTurnRate=160.f;
    Pad.BarrelAim=FMath::RInterpConstantTo(Pad.BarrelAim,Desired,Dt,BarrelTurnRate);
    ApplyTowerBarrelAim(Pad);
    return Pad.BarrelAim.Equals(Desired,.05);
}

FRotator ASiegeGameMode::TowerBarrelRotation(const FSiegePad& Pad,int32 MuzzleIndex,const FVector& Target) const {
    const auto& Model=TowerModels[Pad.Kind];
    const FTransform& HeadToWorld=Pad.Head->GetComponentTransform();
    const FVector Pivot=HeadToWorld.TransformPosition(Model.BarrelPivot);
    const FVector Offset=(FVector(Model.Muzzles[MuzzleIndex])-Model.BarrelPivot)*HeadToWorld.GetScale3D();

    // Solve the lateral and vertical offset of the firing barrel about its mount.
    auto AimThroughMuzzle=[&](const FVector& AimPoint) {
        const FVector Delta=AimPoint-Pivot;
        const double Horizontal=Delta.Size2D();
        const double Forward=FMath::Sqrt(FMath::Max(0.,Horizontal*Horizontal-Offset.Y*Offset.Y));
        const double Axial=FMath::Sqrt(FMath::Max(0.,Forward*Forward+Delta.Z*Delta.Z-Offset.Z*Offset.Z));
        const double Yaw=Horizontal>KINDA_SMALL_NUMBER
            ? FMath::RadiansToDegrees(FMath::Atan2(Delta.Y,Delta.X)-FMath::Atan2(Offset.Y,Forward)) : Pad.Aim;
        const double Pitch=FMath::RadiansToDegrees(FMath::Atan2(Delta.Z,Forward)-FMath::Atan2(Offset.Z,Axial));
        return FRotator(FMath::Clamp(Pitch,-89.,89.),Yaw,0);
    };

    FRotator Rotation=AimThroughMuzzle(Target);
    if(Pad.Kind==1||Pad.Kind==3) {
        // Raising the barrel changes the muzzle height and therefore the launch tangent.
        for(int32 Step=0;Step<4;++Step) {
            const FVector Origin=Pivot+Rotation.RotateVector(Offset);
            Rotation=AimThroughMuzzle(Origin+TowerShotDirection(Pad.Kind,Origin,Target));
        }
    }
    return FRotator(Rotation.Pitch,FMath::FindDeltaAngleDegrees(double(Pad.Aim),Rotation.Yaw),0);
}

FVector ASiegeGameMode::AimTowerBarrel(FSiegePad& Pad,int32 MuzzleIndex,const FVector& Target) {
    Pad.BarrelAim=TowerBarrelRotation(Pad,MuzzleIndex,Target);
    ApplyTowerBarrelAim(Pad);
    return TowerMuzzle(Pad,MuzzleIndex);
}

void ASiegeGameMode::FirePulseTower(FSiegePad& Pad,const FVector& Destination,float Dt) {
    constexpr float ShellSpeed=4600.f;
    const int32 MuzzleIndex=Pad.NextMuzzle;
    const FVector Muzzle=TowerMuzzle(Pad,MuzzleIndex);
    const float FlightTime=FMath::Max(.06f,float(FVector::Dist(Muzzle,Destination))/ShellSpeed);
    const int32 Shell=MuzzleIndex==1?FSiegeEffect::BluePulseShell:FSiegeEffect::PulseShell;
    Effects.Add_GetRef({Muzzle,Destination,FlightTime+Dt,FlightTime,Shell,TowerDamage(Pad)}).SourceTowerId=Pad.TowerId;
    Pad.ArtilleryOffset.Reset();

    constexpr float MuzzleLife=FSiegeEffect::PulseMuzzleDuration;
    Effects.Add({Muzzle,Muzzle+Pad.Barrel->GetForwardVector(),MuzzleLife+Dt,MuzzleLife,FSiegeEffect::PulseMuzzle});
    PlayTowerShot(Pad,Muzzle);
    Pad.NextMuzzle=(MuzzleIndex+1)%PulseBarrelCount;
    Pad.Cooldown=Pad.NextMuzzle==0?TowerReload(PulseTower,Pad.Level):PulseShotInterval;
}
