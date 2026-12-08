#include "SiegeWorld.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"

int32 ASiegeGameMode::FindPadAtScreen(FVector2D Screen,float Assist) const {
    auto* PC=GetWorld()->GetFirstPlayerController();
    if(!PC)return -1;
    int32 Width=0,HeightPixels=0;PC->GetViewportSize(Width,HeightPixels);
    const double Margin=Assist*Width/1600.f;
    int32 Best=-1;double BestDistance=TNumericLimits<double>::Max();
    const FVector Corners[]={FVector(-102,-102,18),FVector(102,-102,18),FVector(102,102,18),FVector(-102,102,18)};
    for(int32 I=0;I<Pads.Num();++I) {
        FVector2D Points[4],Center;bool Projected=PC->ProjectWorldLocationToScreen(Pads[I].Position+FVector(0,0,18),Center);
        for(int32 J=0;J<4;++J)Projected&=PC->ProjectWorldLocationToScreen(Pads[I].Position+Corners[J],Points[J]);
        if(!Projected)continue;
        bool Positive=false,Negative=false;double EdgeDistance=TNumericLimits<double>::Max();
        for(int32 J=0;J<4;++J) {
            FVector2D Edge=Points[(J+1)%4]-Points[J],ToCursor=Screen-Points[J];
            double Cross=Edge.X*ToCursor.Y-Edge.Y*ToCursor.X;Positive|=Cross>0;Negative|=Cross<0;
            double T=FMath::Clamp(FVector2D::DotProduct(ToCursor,Edge)/FMath::Max(Edge.SizeSquared(),.001),0.,1.);
            EdgeDistance=FMath::Min(EdgeDistance,FVector2D::DistSquared(Screen,Points[J]+Edge*T));
        }
        if(Positive&&Negative&&EdgeDistance>Margin*Margin) {
            FVector2D Top;bool TowerHit=false;
            if(Pads[I].Kind>=0&&PC->ProjectWorldLocationToScreen(Pads[I].Position+FVector(0,0,205),Top)) {
                const FVector2D Axis=Top-Center;
                const double T=FMath::Clamp(FVector2D::DotProduct(Screen-Center,Axis)/FMath::Max(.001,Axis.SizeSquared()),0.,1.);
                TowerHit=FVector2D::DistSquared(Screen,Center+Axis*T)<=FMath::Square(22.*Width/1600.);
            }
            if(!TowerHit)continue;
        }
        double DistanceToCenter=FVector2D::DistSquared(Screen,Center);
        if(DistanceToCenter<BestDistance){BestDistance=DistanceToCenter;Best=I;}
    }
    // Occupied pads participate too: the cursor must never snap through one
    // to a different empty pad and place an unexpected tower.
    return Best;
}

bool ASiegeGameMode::ScreenToWorld(FVector2D Screen,FVector2D& Out) const {
    auto* PC=GetWorld()->GetFirstPlayerController();FVector Origin,Direction;
    if(!PC||!PC->DeprojectScreenPositionToWorld(Screen.X,Screen.Y,Origin,Direction)||Direction.Z>=-.01f)return false;
    // The terrain has no collision mesh. Intersect its actual height field,
    // rather than a Z=0 plane which offsets the cursor on the terraces.
    double Start=FMath::Max(0.,(1000.-Origin.Z)/Direction.Z),End=(-128.-Origin.Z)/Direction.Z;
    for(double T=Start;T<=End;T+=40.) {
        FVector P=Origin+Direction*T;
        if(FMath::Abs(P.X-TerrainCenterX)>TerrainRadius||FMath::Abs(P.Y)>TerrainRadius)continue;
        if(P.Z>Height(P.X,P.Y)+8)continue;
        double Low=FMath::Max(Start,T-40.),High=T;
        for(int32 I=0;I<12;++I) {
            double Mid=(Low+High)*.5;FVector Sample=Origin+Direction*Mid;
            if(Sample.Z>Height(Sample.X,Sample.Y)+8)Low=Mid;else High=Mid;
        }
        FVector Hit=Origin+Direction*High;Out=FVector2D(Hit.X,Hit.Y);return true;
    }
    return false;
}

void ASiegeGameMode::BeginPlacement(int32 Kind) {
    if(!TConstArrayView<int32>(BuildTowerKinds).Contains(Kind)||Finished)return;
    CancelAbilityInput();
    SetTowerCommand(ESiegeTowerCommand::None);
    CancelPlacement();BuildKind=Kind;Selected=-1;
}

void ASiegeGameMode::CancelPlacement() {
    BuildKind=-1;PlacementPad=-1;PlacementVisible=PlacementValid=false;
    PlacementGhost.Kind=-1;CreateTower(PlacementGhost);
}

void ASiegeGameMode::UpdatePlacement(FVector2D Screen,bool PointerInWorld) {
    PlacementVisible=PointerInWorld&&BuildKind>=0&&BuildKind<TowerTypes&&!Finished;
    PlacementValid=false;PlacementPad=-1;
    if(PlacementVisible) {
        PlacementPad=FindPadAtScreen(Screen);
        if(Pads.IsValidIndex(PlacementPad))PlacementPosition=Pads[PlacementPad].Position;
        else {
            FVector2D Ground;
            PlacementVisible=ScreenToWorld(Screen,Ground);
            if(PlacementVisible)PlacementPosition=WorldAt(Ground.X,Ground.Y,8);
        }
        PlacementValid=PlacementVisible&&Pads.IsValidIndex(PlacementPad)&&Pads[PlacementPad].Kind<0&&CanAfford(TowerCost(BuildKind));
    }
    if(PlacementVisible) {
        if(PlacementGhost.Kind!=BuildKind) {
            PlacementGhost.Kind=BuildKind;PlacementGhost.Position=PlacementPosition;CreateTower(PlacementGhost);
            for(auto* Part:PlacementGhost.Parts){Part->SetMaterial(0,PlacementMaterial);Part->SetCastShadow(false);}
        }
        FVector Delta=PlacementPosition-PlacementGhost.Position;
        for(auto* Part:PlacementGhost.Parts)if(!Part->GetAttachParent())Part->SetWorldLocation(Part->GetComponentLocation()+Delta);
        PlacementGhost.Position=PlacementPosition;
        PlacementMaterial->SetVectorParameterValue(TEXT("Tint"),PlacementValid?FLinearColor(.04f,1.f,.18f):FLinearColor(1.f,.035f,.02f));
    }
    for(auto* Part:PlacementGhost.Parts)Part->SetHiddenInGame(!PlacementVisible);
}

bool ASiegeGameMode::ConfirmPlacement() {
    if(!PlacementVisible||BuildKind<0||Finished)return false;
    // Build rechecks occupancy and money even if the preview was valid.
    if(!Build(PlacementPad,BuildKind)) {
        if(!Pads.IsValidIndex(PlacementPad)){Notice=TEXT("Наведите башню на свободную платформу.");NoticeTime=2;}
        else if(Pads[PlacementPad].Kind>=0){Notice=TEXT("Эта платформа уже занята.");NoticeTime=2;}
        return false;
    }
    PlacementValid=false;
    PlacementMaterial->SetVectorParameterValue(TEXT("Tint"),FLinearColor(1.f,.035f,.02f));
    return true;
}
