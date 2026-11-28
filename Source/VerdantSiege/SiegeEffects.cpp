#include "SiegeWorld.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Camera/CameraComponent.h"

void ASiegeGameMode::UpdateWeaponFX(float Dt) {
    for(int32 I=Effects.Num()-1;I>=0;--I) {
        auto& E=Effects[I];E.Life-=Dt;
        if(E.Life<=0) {
            FSiegeEffect FinishedEffect=E;Effects.RemoveAtSwap(I);
            if(FinishedEffect.Kind==1) {
                FVector2f Center(FinishedEffect.B.X,FinishedEffect.B.Y);
                for(int32 J=0;J<Orcs.Num();++J)if(Orcs[J].Alive&&FVector2f::DistSquared(Orcs[J].Position,Center)<FMath::Square(220.f))Damage(J,FinishedEffect.Damage,1);
                Effects.Add({FinishedEffect.B,FinishedEffect.B,.2f,.2f,4});
            }
        }
    }
    TArray<FTransform> FX;FX.Reserve(Effects.Num());
    for(const auto& E:Effects) {
        float T=FMath::Clamp(1-E.Life/E.MaxLife,0.f,1.f);FVector P;FVector Size;FRotator R;
        FVector Facing=-Camera->GetForwardVector(),Direction=(E.B-E.A).GetSafeNormal();
        if(E.Kind==0) {
            FVector A=FMath::Lerp(E.A,E.B,FMath::Max(0.f,T-.12f)),B=FMath::Lerp(E.A,E.B,FMath::Min(1.f,T+.08f));
            P=(A+B)*.5f;Size=FVector(FVector::Dist(A,B)/100,.022f,1);R=FRotationMatrix::MakeFromXZ(Direction,Facing).Rotator();
        } else if(E.Kind==1) {
            P=FMath::Lerp(E.A,E.B,T)+FVector(0,0,FMath::Sin(T*PI)*310);Size=FVector(.22f,.22f,1);R=FRotationMatrix::MakeFromXZ(Direction,Facing).Rotator();
        } else if(E.Kind==2) {
            P=(E.A+E.B)*.5f;Size=FVector(FVector::Dist(E.A,E.B)/100,.023f,1);R=FRotationMatrix::MakeFromXZ(Direction,Facing).Rotator();
        } else if(E.Kind==3) {
            P=E.A;Size=FVector(.8f,.8f,1);R=FRotationMatrix::MakeFromXZ(Direction,Facing).Rotator();
        } else {
            P=E.A+FVector(0,0,8);float Radius=E.Kind==4?220*(1-T):23;Size=FVector(Radius*2/100,Radius*2/100,1);R=FRotationMatrix::MakeFromXZ(FVector::ForwardVector,Facing).Rotator();
        }
        FX.Add(FTransform(R,P,Size));
    }
    WeaponFX->ClearInstances();WeaponFX->AddInstances(FX,false,false,false);
    for(int32 I=0;I<Effects.Num();++I){WeaponFX->SetCustomDataValue(I,0,Effects[I].Kind,false);WeaponFX->SetCustomDataValue(I,1,1-Effects[I].Life/Effects[I].MaxLife,false);}
    WeaponFX->MarkRenderStateDirty();
}
