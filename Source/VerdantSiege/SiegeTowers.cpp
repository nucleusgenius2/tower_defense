#include "SiegeWorld.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"

const TCHAR* ASiegeGameMode::TowerModelId(int32 Kind) {
    static const TCHAR* Models[TowerTypes]={
        TEXT("B01"), TEXT("D01"), TEXT("A03"), TEXT("C03"),
        TEXT("A03"), TEXT("A05"), TEXT("D05"), TEXT("C02"), TEXT("D05")
    };
    return Models[Kind];
}

UMaterialInstanceDynamic* ASiegeGameMode::TowerMaterial(const FSiegePad& Pad) const {
    return Pad.Kind==6 && IsVeteran(Pad) ? VeteranTowerMaterials[Pad.Level-1] : TowerMaterials[Pad.Kind][Pad.Level-1];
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
    const float Scale=Pad.Kind==6?TeslaModelScale:1.f;
    Add(Model.Base,nullptr,FRotator::ZeroRotator)->SetRelativeScale3D(FVector(Scale));
    Pad.Head=Add(Model.Head,nullptr,FRotator(0,Pad.Aim,0));
    const float Armor=1.f+.05f*(Pad.Level-1);
    Pad.Head->SetRelativeScale3D(FVector(Armor*Scale,Armor*Scale,Scale));
    Pad.Barrel=Add(Model.Barrel,Pad.Head,FRotator::ZeroRotator);
}

FVector ASiegeGameMode::TowerMuzzle(const FSiegePad& Pad, int32 Index) const {
    return Pad.Barrel->GetComponentTransform().TransformPosition(FVector(TowerModels[Pad.Kind].Muzzles[Index]));
}

void ASiegeGameMode::FireFlamethrower(const FSiegePad& Pad,const FVector& Muzzle) {
    constexpr float CosHalfAngle=.9781476f; // 12 degrees
    constexpr float JetDuration=.48f;
    const FVector Direction=FRotator(0,Pad.Aim,0).Vector();
    const FVector2f Forward(Direction.X,Direction.Y);
    const FVector2f Origin(Pad.Position.X,Pad.Position.Y);
    const float Range=TowerRange(Pad.Kind,Pad.Level);
    const FVector End=Pad.Position+Direction*Range;
    const FVector JetEnd=WorldAt(End.X,End.Y,65.f);
    const float DamagePerPulse=TowerDamage(Pad);
    const int32 TowerId=Pad.TowerId;
    auto* Jet=Effects.FindByPredicate([TowerId](const FSiegeEffect& Effect){
        return Effect.Kind==FSiegeEffect::Flamethrower&&Effect.SourceTowerId==TowerId;
    });
    if(!Jet) Jet=&Effects.AddDefaulted_GetRef();
    *Jet={Muzzle,JetEnd,JetDuration,JetDuration,FSiegeEffect::Flamethrower};
    Jet->SourceTowerId=TowerId;

    for(int32 Index=0;Index<Orcs.Num();++Index) {
        const auto& Enemy=Orcs[Index];
        if(!Enemy.Alive||!CanTarget(Pad.Kind,Enemy.Kind)) continue;
        const FVector2f Offset=Enemy.Position-Origin;
        const float DistanceSquared=Offset.SizeSquared();
        const float Along=FVector2f::DotProduct(Offset,Forward);
        if(DistanceSquared<=FMath::Square(Range)&&Along>=0.f&&
            FMath::Square(Along)>=DistanceSquared*FMath::Square(CosHalfAngle)) {
            Damage(Index,DamagePerPulse,Pad.Kind,TowerId);
        }
    }
}
