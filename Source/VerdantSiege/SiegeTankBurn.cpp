#include "SiegeWorld.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"

namespace {
constexpr float SmokeLifetime=2.6f;
constexpr int32 SmokeBudget=768;
constexpr float NearDistance=7100.f;
constexpr float FarDistance=12000.f;
constexpr double FlameLeanSpeed=96.;
constexpr double MaxFlameLean=.62;
constexpr float MouthLength=228.f;
constexpr float MouthWidth=118.f;
constexpr float PuffSideSpread=155.f;
constexpr float MinPuffTravel=.90f, MaxPuffTravel=1.08f;
constexpr float MaxPuffScale=1.19f;
constexpr float PuffLengthScale=1.05f, PuffWidthScale=.93f;

float FlamePuffSize(float Age,float Scale) {
    return (62.f+305.f*Age)*Scale;
}

float FlamePuffStretch(float Age) {
    return 83.f*(1.f-FMath::SmoothStep(.10f,.43f,Age));
}

void AddKronexFlame(TArray<FSiegeTankBurnSprite>& Fire,const FVector& Anchor,const FVector& Eye,
    const FVector& Up,const FQuat& Rotation,float Size,float Opacity,float Frame) {
    const FVector Ray=Anchor+Up*(Size*.43f)-Eye;
    const double DepthScale=1.-FMath::Min(.14,45./FMath::Max(1.,Ray.Size()));
    Fire.Add({FTransform(Rotation,Eye+Ray*DepthScale,FVector(Size*.0072,Size*.01,1)*DepthScale),
        FVector2f(Frame,Opacity)});
}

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

void ASiegeGameMode::AddKronexBurn(FSiegeOrc& Unit,const FQuat& Billboard,TArray<FSiegeTankBurnSprite>& Fire) {
    const int32 Stage=FKronexBoss::DamageStage(Unit.Health,Unit.BossMaxHealth);
    const auto* Pose=KronexLastPose.Find(Unit.Id);
    if(Stage==0||!Pose)return;
    const FVector Eye=Camera->GetComponentLocation();
    const float CameraDistance=FVector::Dist(Eye,EnemyLocation(Unit));
    const float Visibility=1.f-FMath::SmoothStep(NearDistance,FarDistance,CameraDistance);
    if(Visibility<=0.f)return;
    const FVector Lean=FVector(-Unit.Velocity.X,-Unit.Velocity.Y,0).GetClampedToMaxSize(FlameLeanSpeed);
    const FVector Up=(-Billboard.GetAxisY()+Lean*(.35/FlameLeanSpeed)).GetSafeNormal();
    const FQuat Rotation=FRotationMatrix::MakeFromYX(-Up,Billboard.GetAxisX()).ToQuat();
    for(int32 Step=0;Step<Stage;++Step) {
        const auto& Site=FKronexBoss::DamageSites[Step];
        const FVector Anchor=(*Pose)[Site.Piece].TransformPosition(Site.Offset);
        const float Seed=FMath::Frac(Unit.Id*.173f+Step*.618f);
        const float Size=(Step==FKronexBoss::DamageStageCount-1?113.f:78.f)*(1.f+.22f*Seed);
        AddKronexFlame(Fire,Anchor,Eye,Up,Rotation,Size,Visibility*.96f,FMath::Frac(GameTime*.64f+Seed)*64.f);
    }
    if(Paused||MenuOpen||Finished)return;
    if(GameTime>=Unit.BossNextSmoke) {
        const int32 Step=FMath::FloorToInt(Unit.BossNextSmoke/.27f)%Stage;
        const auto& Site=FKronexBoss::DamageSites[Step];
        const FVector Origin=(*Pose)[Site.Piece].TransformPosition(Site.Offset);
        if(TankBurnSmoke.Num()==SmokeBudget)TankBurnSmoke.PopFront();
        TankBurnSmoke.Add({Origin+FVector(0,0,23),GameTime,(Step-3)*11.f});
        Unit.BossNextSmoke=GameTime+.27f;
    }
    if(Unit.BossNextSpark==0.f)Unit.BossNextSpark=GameTime+.55f;
    if(GameTime>=Unit.BossNextSpark) {
        const int32 Step=FMath::FloorToInt(Unit.BossNextSpark/.85f)%Stage;
        const auto& Site=FKronexBoss::DamageSites[Step];
        SpawnBossSparks((*Pose)[Site.Piece],Site);
        Unit.BossNextSpark=GameTime+.85f;
    }
}

void ASiegeGameMode::AddKronexDebrisBurn(const FQuat& Billboard,TArray<FSiegeTankBurnSprite>& Fire) {
    const FVector Eye=Camera->GetComponentLocation();
    const FVector Up=-Billboard.GetAxisY();
    for(auto& Debris:KronexDebris) {
        if(!Debris.Settled)continue;
        const FBoxSphereBounds Bounds=KronexMeshes[Debris.Piece]->GetStaticMesh()->GetBounds().TransformBy(Debris.Pose);
        const FVector Anchor=Bounds.Origin+FVector(0,0,Bounds.BoxExtent.Z*.45);
        const float CameraDistance=FVector::Dist(Eye,Anchor);
        const float Visibility=1.f-FMath::SmoothStep(NearDistance,FarDistance,CameraDistance);
        if(Visibility<=0.f)continue;
        const float Seed=FMath::Frac(Debris.BossId*.173f+Debris.Piece*.618f);
        const float Size=FMath::Clamp(float(Bounds.SphereRadius),30.f,68.f);
        AddKronexFlame(Fire,Anchor,Eye,Up,Billboard,Size,Visibility*.96f,FMath::Frac(GameTime*.64f+Seed)*64.f);
        if(!Paused&&!MenuOpen&&GameTime>=Debris.NextSmokeTime) {
            if(TankBurnSmoke.Num()==SmokeBudget)TankBurnSmoke.PopFront();
            TankBurnSmoke.Add({Anchor,GameTime,(Seed-.5f)*40.f});
            Debris.NextSmokeTime=GameTime+.85f+Seed*.5f;
        }
    }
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

void ASiegeGameMode::DrawInfantryBurns(const FQuat& Billboard) {
    TArray<FSiegeTankBurnSprite> Fire;
    const FVector Eye=Camera->GetComponentLocation();
    const FVector Up=Camera->GetUpVector();
    const auto AddFire=[&](const FVector& Anchor,float Height,float Seed,float Remaining,double DepthOffset) {
        const FVector FromEye=Anchor+Up*(Height*.4f)-Eye;
        const float Distance=FromEye.Size();
        const float Opacity=FMath::SmoothStep(0.f,.65f,Remaining)*(1.f-FMath::SmoothStep(NearDistance,FarDistance,Distance));
        if(Opacity<=0.f) return;
        // Bring the card in front of the unit along the view ray, preserving its screen position.
        const double DepthScale=FMath::Clamp(1.-DepthOffset/FMath::Max(1.f,Distance),.01,1.);
        const float Frame=FMath::Frac(GameTime*.78f+Seed)*64.f;
        Fire.Add({FTransform(Billboard,Eye+FromEye*DepthScale,FVector(Height*.0076f,Height*.01f,1)*DepthScale),
            FVector2f(Frame,Opacity)});
    };
    for(const auto& Enemy:Orcs) {
        const float Remaining=Enemy.BurnUntil-GameTime;
        if(Remaining<=0.f) continue;
        const FVector Torso=WorldAt(Enemy.Position.X,Enemy.Position.Y,4)+Up*21.;
        AddFire(Torso,72.f,FMath::Frac(Enemy.Id*.618034f),Remaining,14.);
    }
    for(int32 Index=0;Index<CorpseBurnExpirations.Num();++Index) {
        const float Remaining=CorpseBurnExpirations[Index]-GameTime;
        if(Remaining<=0.f) continue;
        FTransform Body;
        if(!Corpses->GetInstanceTransform(Index,Body)) continue;
        const float Seed=FMath::Frac(FMath::Abs(Body.GetLocation().X*.061f+Body.GetLocation().Y*.037f));
        AddFire(Body.TransformPosition(FVector(8,0,0)),56.f,Seed,Remaining,56.);
        AddFire(Body.TransformPosition(FVector(-15,5,0)),36.f,FMath::Frac(Seed+.37f),Remaining,56.);
    }
    UploadBurnSprites(InfantryBurnFire,Fire);
}

FVector ASiegeGameMode::FlamethrowerEnd(const FSiegePad& Pad) const {
    const FVector Direction=FRotator(0,Pad.Aim,0).Vector();
    const FVector End=Pad.Position+Direction*TowerRange(Pad.Kind,Pad.Level);
    return WorldAt(End.X,End.Y,65.f);
}

void ASiegeGameMode::FireFlamethrower(const FSiegePad& Pad,const FVector& Muzzle) {
    constexpr float JetDuration=.96f;
    const FVector JetEnd=FlamethrowerEnd(Pad);
    const float DamagePerPulse=TowerDamage(Pad);
    const int32 TowerId=Pad.TowerId;
    auto* Jet=Effects.FindByPredicate([TowerId](const FSiegeEffect& Effect) {
        return Effect.Kind==FSiegeEffect::Flamethrower&&Effect.SourceTowerId==TowerId;
    });
    auto& Stream=FlamethrowerStreams.FindOrAdd(TowerId);
    if(!Jet||Jet->MaxLife-Jet->Life>FlameEmissionTime) Stream.NextPuffTime=GameTime;
    if(!Jet) Jet=&Effects.AddDefaulted_GetRef();
    *Jet={Muzzle,JetEnd,JetDuration,JetDuration,FSiegeEffect::Flamethrower};
    Jet->SourceTowerId=TowerId;

    const FVector2f Origin(Muzzle.X,Muzzle.Y);
    const FVector2f Travel(JetEnd.X-Muzzle.X,JetEnd.Y-Muzzle.Y);
    const float Length=Travel.Size();
    const FVector2f Forward=Travel.GetSafeNormal();
    const float FurthestCenter=Length*MaxPuffTravel;
    const float EndRadius=FlamePuffSize(1.f,MaxPuffScale)*PuffLengthScale*.5f;
    // Use the width of the fire cards and their lateral drift, with a round cap at the tip.
    // A pulse hits each ground unit once, independent of the number of rendered cards.
    for(int32 Index=0;Index<Orcs.Num();++Index) {
        const auto& Enemy=Orcs[Index];
        if(!Enemy.Alive||!CanTarget(Pad.Kind,Enemy.Kind)) continue;
        const FVector2f Offset=Enemy.Position-Origin;
        const float Along=FVector2f::DotProduct(Offset,Forward);
        if(Along<0.f||Along>FurthestCenter+EndRadius) continue;
        const float Progress=FMath::Clamp(Along/(Length*MinPuffTravel),0.f,1.f);
        const float Spread=PuffSideSpread*FMath::Square(Progress);
        const float CardRadius=(FlamePuffSize(Progress,MaxPuffScale)+FlamePuffStretch(Progress))*PuffLengthScale*.5f;
        const float Radius=FMath::Lerp(MouthWidth*.1565f,CardRadius,FMath::SmoothStep(0.f,MouthLength*.6f,Along));
        const float Across=FMath::Abs(FVector2f::CrossProduct(Forward,Offset));
        const float PastTip=FMath::Max(0.f,Along-FurthestCenter);
        const float PastSpread=FMath::Max(0.f,Across-Spread);
        if(FMath::Square(PastTip)+FMath::Square(PastSpread)<=FMath::Square(Radius)) {
            Damage(Index,DamagePerPulse,Pad.Kind,TowerId);
        }
    }
}

void ASiegeGameMode::DrawFlamethrowers() {
    if (!Camera) return;
    constexpr float PuffInterval = .025f;
    constexpr float FireLifetime = .46f;
    constexpr float SmokeStart = .31f;
    constexpr float PuffLifetime = .68f;
    constexpr int32 MaxLitStreams = 6;
    struct FLitStream {
        FVector Near, Far, Direction;
        float NearLumens, FarLumens, Distance;
    };
    TArray<FLitStream, TInlineAllocator<MaxLitStreams>> LitStreams;
    TArray<FSiegeTankBurnSprite> Fire, Smoke;
    TSet<int32> ActiveStreams;
    const FVector Eye = Camera->GetComponentLocation();
    const FVector ViewForward = Camera->GetForwardVector();
    const FQuat Billboard = FRotationMatrix::MakeFromXY(Camera->GetRightVector(), -Camera->GetUpVector()).ToQuat();
    for (const auto& Jet : Effects) {
        if (Jet.Kind != FSiegeEffect::Flamethrower) continue;
        const auto* Pad = Pads.FindByPredicate([&Jet](const FSiegePad& P) {
            return P.Kind == FlamethrowerTower && P.TowerId == Jet.SourceTowerId;
        });
        const FVector Muzzle = Pad ? TowerMuzzle(*Pad, 0) : Jet.A;
        const FVector End = Pad ? FlamethrowerEnd(*Pad) : Jet.B;
        const FVector Travel = End - Muzzle;
        if (Travel.IsNearlyZero()) continue;

        ActiveStreams.Add(Jet.SourceTowerId);
        auto& Stream = FlamethrowerStreams.FindOrAdd(Jet.SourceTowerId);
        const float SincePulse = FMath::Max(0.f, Jet.MaxLife - Jet.Life);
        const float EmissionEnd = GameTime - FMath::Max(0.f, SincePulse - FlameEmissionTime);
        // A saved jet supplies its last muzzle and pulse time. Airborne puffs are visual only.
        if (Stream.NextPuffTime < 0.f) Stream.NextPuffTime = FMath::Max(0.f, GameTime - SincePulse);
        Stream.Puffs.RemoveAll([&](const FSiegeFlamePuff& Puff) { return GameTime - Puff.BirthTime >= PuffLifetime; });
        Stream.NextPuffTime = FMath::Max(Stream.NextPuffTime, GameTime - PuffLifetime);
        const FVector Side = FVector::CrossProduct(FVector::UpVector, Travel).GetSafeNormal();
        for (; Stream.NextPuffTime <= EmissionEnd && Stream.Puffs.Num() < 32; Stream.NextPuffTime += PuffInterval) {
            const uint32 Key = HashCombineFast(GetTypeHash(Jet.SourceTowerId), GetTypeHash(Stream.PuffIndex++));
            FRandomStream Random(static_cast<int32>(Key));
            const float Seed = Random.FRand();
            const FVector Spread = Side * Random.FRandRange(-PuffSideSpread, PuffSideSpread) +
                FVector::UpVector * Random.FRandRange(-30.f, 115.f);
            // Each puff keeps the direction it was emitted in, including when the turret retargets.
            Stream.Puffs.Add({Muzzle, Travel * Random.FRandRange(MinPuffTravel, MaxPuffTravel), Spread, Stream.NextPuffTime, Seed});
        }

        const float ViewDistance = FVector::Dist(Eye, (Muzzle + End) * .5);
        const float Coverage = 1.f - FMath::SmoothStep(9600.f, 13200.f, ViewDistance);
        if (Coverage <= 0.f) continue;

        const float MouthOpacity = Coverage * (1.f - FMath::SmoothStep(FlameEmissionTime - .025f, FlameEmissionTime, SincePulse));
        if (MouthOpacity > 0.f) {
            const FVector Bore = Travel.GetSafeNormal2D();
            const FVector Center = Muzzle + Bore * (MouthLength * .5);
            const FQuat Rotation = FRotationMatrix::MakeFromXZ(Bore, Eye - Center).ToQuat();
            const float Phase = FMath::Frac(GameTime * 6.3f + Jet.SourceTowerId * .618034f);
            Fire.Add({FTransform(Rotation, Center, FVector(MouthLength / 100, MouthWidth / 100, 1)),
                FVector2f(-1.f - Phase, MouthOpacity)});
        }

        FVector NearCenter = FVector::ZeroVector, FarCenter = FVector::ZeroVector;
        float NearWeight = 0.f, FarWeight = 0.f;
        for (const auto& Puff : Stream.Puffs) {
            const float Elapsed = GameTime - Puff.BirthTime;
            const float Age = FMath::Clamp(Elapsed / FireLifetime, 0.f, 1.f);
            const float Along = Age * (1.34f - .34f * Age);
            const float SmokeAge = FMath::Clamp((Elapsed - SmokeStart) / (PuffLifetime - SmokeStart), 0.f, 1.f);
            const float Size = FlamePuffSize(Age,FMath::Lerp(.79f, MaxPuffScale, Puff.Seed));
            FVector Center = Puff.Origin + Puff.Travel * Along + Puff.Spread * FMath::Square(Along);
            const float Bend = FMath::SmoothStep(.065f, .44f, Along);
            Center.Z = FMath::Lerp(Puff.Origin.Z, Center.Z + 220.f * Along * (1.f - Along), Bend);
            const double Floor = Height(Center.X, Center.Y) + Size * .24;
            Center.Z = FMath::Lerp(Center.Z, FMath::Max(Center.Z, Floor), FMath::SmoothStep(.09f, .24f, Age));

            if (Age < 1.f) {
                if (Age > .045f) {
                    const FVector Tangent = FMath::Lerp(Puff.Travel.GetSafeNormal2D(), Puff.Travel.GetSafeNormal(), Bend);
                    const FQuat AlongJet = FRotationMatrix::MakeFromZX(-ViewForward, Tangent).ToQuat();
                    const FQuat Rotation = AlongJet * FQuat(FVector::UpVector, (Puff.Seed - .5f) * (.62f + 5.1f * Age));
                    const float Stretch = FlamePuffStretch(Age);
                    const float SeedAndAge = FMath::FloorToFloat(Puff.Seed * 127.f) + FMath::Min(Age, .999f);
                    const float Blend = FMath::SmoothStep(.065f, .24f, Along);
                    Fire.Add({FTransform(Rotation, Center, FVector((Size + Stretch) * PuffLengthScale / 100.f, Size * PuffWidthScale / 100.f, 1)),
                        FVector2f(SeedAndAge, Coverage * Blend)});
                }
                const float NearHeat = 1.f - FMath::SmoothStep(.12f, .37f, Age);
                const float FarHeat = FMath::SmoothStep(.18f, .42f, Age) * (1.f - FMath::SmoothStep(.56f, .90f, Age));
                NearCenter += Center * NearHeat;
                FarCenter += Center * FarHeat;
                NearWeight += NearHeat;
                FarWeight += FarHeat;
            }
            if (SmokeAge > 0.f && Puff.Seed < .38f) {
                const float Fade = FMath::SmoothStep(0.f, .23f, SmokeAge) * (1.f - FMath::SmoothStep(.37f, 1.f, SmokeAge));
                const FVector SmokeCenter = Center + FVector::UpVector * (36.f + 125.f * SmokeAge);
                const float SmokeSize = .01f * (174.f + 169.f * SmokeAge);
                Smoke.Add({FTransform(Billboard, SmokeCenter, FVector(SmokeSize, SmokeSize, 1)),
                    FVector2f(SmokeAge * 63.f, Coverage * Fade * .24f)});
            }
        }
        if (NearWeight + FarWeight > .01f) {
            const float Flicker = .90f + .07f * FMath::Sin(GameTime * 37.f + Jet.SourceTowerId)
                + .04f * FMath::Sin(GameTime * 61.f + Jet.SourceTowerId * 2.f);
            LitStreams.Add({NearCenter / FMath::Max(NearWeight, .001f), FarCenter / FMath::Max(FarWeight, .001f),
                Travel.GetSafeNormal(), 1050.f * FMath::Clamp(NearWeight * .42f, 0.f, 1.f) * Flicker * Coverage,
                3150.f * FMath::Clamp(FarWeight * .23f, 0.f, 1.f) * Flicker * Coverage, ViewDistance});
        }
    }

    for (auto It = FlamethrowerStreams.CreateIterator(); It; ++It) {
        if (!ActiveStreams.Contains(It.Key())) It.RemoveCurrent();
    }
    auto FartherFirst = [&](const FSiegeTankBurnSprite& A, const FSiegeTankBurnSprite& B) {
        return FVector::DotProduct(A.Transform.GetLocation() - B.Transform.GetLocation(), ViewForward) > 0.;
    };
    Fire.StableSort(FartherFirst);
    Smoke.StableSort(FartherFirst);
    UploadBurnSprites(FlamethrowerFire, Fire);
    UploadBurnSprites(FlamethrowerSmoke, Smoke);

    LitStreams.Sort([](const FLitStream& A, const FLitStream& B) { return A.Distance < B.Distance; });
    int32 LightIndex = 0;
    auto Light = [&](FVector Center, const FVector& Direction, float Lumens, bool bNear) {
        if (Lumens < 1.f) return;
        if (LightIndex == FlamethrowerLights.Num()) {
            auto* Component = NewObject<UPointLightComponent>(this);
            Component->SetMobility(EComponentMobility::Movable);
            Component->SetCastShadows(false);
            Component->bUseInverseSquaredFalloff = true;
            Component->SetIntensityUnits(ELightUnits::Lumens);
            Component->bAffectTranslucentLighting = false;
            Component->RegisterComponent();
            FlamethrowerLights.Add(Component);
        }
        auto* Component = FlamethrowerLights[LightIndex++].Get();
        Component->SetLightColor(bNear ? FLinearColor(1.f, .53f, .20f) : FLinearColor(1.f, .32f, .07f));
        Component->SetAttenuationRadius(bNear ? 430.f : 620.f);
        Component->SetSourceRadius(bNear ? 21.f : 52.f);
        Component->SetSourceLength(bNear ? 95.f : 190.f);
        Component->SetVolumetricScatteringIntensity(bNear ? .14f : .19f);
        Component->SetWorldLocationAndRotation(Center + FVector(0, 0, 22), FRotationMatrix::MakeFromZ(Direction).ToQuat());
        Component->SetIntensity(Lumens);
        Component->SetVisibility(true);
    };
    for (int32 Index = 0; Index < FMath::Min(MaxLitStreams, LitStreams.Num()); ++Index) {
        const auto& Stream = LitStreams[Index];
        Light(Stream.Near, Stream.Direction, Stream.NearLumens, true);
        Light(Stream.Far, Stream.Direction, Stream.FarLumens, false);
    }
    for (; LightIndex < FlamethrowerLights.Num(); ++LightIndex) FlamethrowerLights[LightIndex]->SetVisibility(false);
}
