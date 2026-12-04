#include "SiegeWorld.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"

namespace {
constexpr float SmokeLifetime=2.6f;
constexpr int32 SmokeBudget=768;
constexpr float NearDistance=7100.f;
constexpr float FarDistance=12000.f;
constexpr double FlameLeanSpeed=96.;
constexpr double MaxFlameLean=.62;

void UploadBurnSprites(UInstancedStaticMeshComponent* Layer,const TArray<FSiegeTankBurnSprite>& Sprites) {
    if (Sprites.IsEmpty()) {
        if (Layer->GetInstanceCount()) Layer->ClearInstances();
        return;
    }

    TArray<FTransform> Transforms;
    TArray<float> CustomData;
    Transforms.Reserve(Sprites.Num());
    CustomData.Reserve(Sprites.Num()*2);
    for (const FSiegeTankBurnSprite& Sprite : Sprites) {
        Transforms.Add(Sprite.Transform);
        CustomData.Add(Sprite.FrameAndOpacity.X);
        CustomData.Add(Sprite.FrameAndOpacity.Y);
    }

    const int32 CurrentCount=Layer->GetInstanceCount();
    const int32 ReusedCount=FMath::Min(CurrentCount,Transforms.Num());
    if (ReusedCount>0) {
        Layer->BatchUpdateInstancesTransforms(0,MakeArrayView(Transforms).Left(ReusedCount),false,false,false);
    }
    if (CurrentCount<Transforms.Num()) {
        TArray<FTransform> NewTransforms(Transforms.GetData()+CurrentCount,Transforms.Num()-CurrentCount);
        Layer->AddInstances(NewTransforms,false,false,false);
    }
    if (CurrentCount>Transforms.Num()) {
        TArray<int32> Removed;
        Removed.Reserve(CurrentCount-Transforms.Num());
        for (int32 Index=CurrentCount-1; Index>=Transforms.Num(); --Index) Removed.Add(Index);
        Layer->RemoveInstances(Removed,true);
    }
    Layer->SetCustomData(0,Sprites.Num()-1,CustomData,false);
    if (CurrentCount==Sprites.Num()) Layer->MarkRenderInstancesDirty();
    else Layer->MarkRenderStateDirty();
}
}

void ASiegeGameMode::AddTankBurn(int32 TankId,FVector2f Velocity,float& NextSmokeTime,
    const FVector (&Points)[TankBurnPointCount],const FQuat& Billboard,double TankFrontDepth,
    TArray<FSiegeTankBurnSprite>& Fire,float Strength) {
    const float Seed=FMath::Frac(TankId*.618034f);
    const int32 MainIndex=FMath::FloorToInt(Seed*TankBurnPointCount);
    const FVector& MainPoint=Points[MainIndex];
    const FVector& SecondPoint=Points[(MainIndex+1)%TankBurnPointCount];
    const FVector Eye=Camera->GetComponentLocation();
    const float CameraDistance=FVector::Dist(Eye,MainPoint);
    const float Detail=1.f-FMath::SmoothStep(NearDistance,FarDistance,CameraDistance);
    if (Detail<=0.f) return;

    const FVector Backward=FVector(-Velocity.X,-Velocity.Y,0).GetClampedToMaxSize(FlameLeanSpeed);
    const FVector FlameUp=(-Billboard.GetAxisY()+Backward*(MaxFlameLean/FlameLeanSpeed)).GetSafeNormal();
    const FQuat FlameRotation=FRotationMatrix::MakeFromYX(-FlameUp,Billboard.GetAxisX()).ToQuat();
    const FVector ViewForward=Camera->GetForwardVector();
    const double DepthPerHeight=.5*(FMath::Abs(FVector::DotProduct(ViewForward,FlameUp))
        + .72*FMath::Abs(FVector::DotProduct(ViewForward,FlameRotation.GetAxisX())));
    const float Opacity=FMath::SmoothStep(0.f,.25f,Detail);
    auto AddFlame=[&](const FVector& Point,float Height,float Phase,float Coverage) {
        const float Frame=FMath::Frac(GameTime*.58f+Phase)*64.f;
        // The animated flame's base is near the bottom of the card. Tilt around that point.
        const FVector FromEye=Point+FlameUp*(Height*.40f)-Eye;
        const double BackDepth=FVector::DotProduct(FromEye,ViewForward)+Height*DepthPerHeight;
        // Move the card along its camera rays so its image stays attached to the emitter.
        // Keep depth testing for terrain and other objects in front of the tank.
        const double DepthScale=FMath::Clamp((TankFrontDepth-2.)/FMath::Max(BackDepth,1.),.01,1.);
        Fire.Add({FTransform(FlameRotation,Eye+FromEye*DepthScale,FVector(Height*.0072,Height*.01,1)*DepthScale),
            FVector2f(Frame,Coverage*Strength)});
    };
    AddFlame(MainPoint,106.4f,Seed,Opacity);
    AddFlame(SecondPoint,67.2f,Seed+.37f,Opacity*.82f);
    const float ThirdOpacity=FMath::SmoothStep(.55f,.85f,Detail)*.64f;
    if (ThirdOpacity>0.f) AddFlame(Points[(MainIndex+2)%TankBurnPointCount],54.f,Seed+.71f,ThirdOpacity);

    if (GameTime<NextSmokeTime || Strength<.25f) return;
    const bool bFirstPuff=NextSmokeTime==0.f;
    NextSmokeTime=GameTime+FMath::Lerp(.72f,.39f,Detail)*(bFirstPuff?.7f+Seed*.6f:1.f);
    const int32 ActivePoints=ThirdOpacity>0.f?TankBurnPointCount:2;
    const int32 PointOffset=bFirstPuff?0:FMath::FloorToInt(FMath::Frac(GameTime*2.7f+Seed)*ActivePoints);
    const FVector& Origin=Points[(MainIndex+PointOffset)%TankBurnPointCount];
    if (TankBurnSmoke.Num()==SmokeBudget) TankBurnSmoke.PopFront();
    TankBurnSmoke.Add({Origin+FVector(0,0,20),GameTime,(Seed-.5f)*64.f});
}

void ASiegeGameMode::DrawTankBurn(const FQuat& Billboard,const TArray<FSiegeTankBurnSprite>& Fire) {
    while (!TankBurnSmoke.IsEmpty() && GameTime-TankBurnSmoke.First().BirthTime>=SmokeLifetime) {
        TankBurnSmoke.PopFront();
    }

    TArray<FSiegeTankBurnSprite> Smoke;
    Smoke.Reserve(TankBurnSmoke.Num());
    for (const FSiegeTankBurnSmoke& Puff : TankBurnSmoke) {
        const float Age=(GameTime-Puff.BirthTime)/SmokeLifetime;
        const FVector Center=Puff.Origin+FVector(-58.f*Age,Puff.SideDrift*Age,16.f+202.f*Age);
        const float CameraDistance=FVector::Dist(Camera->GetComponentLocation(),Center);
        const float Fade=1.f-FMath::SmoothStep(FarDistance-1800.f,FarDistance,CameraDistance);
        if (Fade<=0.f) continue;

        const float Size=FMath::Lerp(82.f,246.f,Age);
        const float Opacity=Fade*.88f*FMath::SmoothStep(0.f,.13f,Age)*(1.f-FMath::SmoothStep(.56f,1.f,Age));
        const FQuat Rotation=Billboard*FQuat(FVector::UpVector,Puff.SideDrift*.013f*Age);
        Smoke.Add({FTransform(Rotation,Center,FVector(Size*.009,Size*.01,1)),FVector2f(Age*63.f,Opacity)});
    }

    UploadBurnSprites(TankDamageFire,Fire);
    UploadBurnSprites(TankDamageSmoke,Smoke);
}
