#include "SiegeWorld.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace {
constexpr int32 FieldSize=2048;
const FVector2f FieldMin(-2400,-4000),FieldSpan(9600,8000);
TArray<FVector2f> Field;

float Blend(float A,float B,float V) {return FMath::SmoothStep(A,B,V);}
float Hash(int32 X,int32 Y) {
    uint32 H=uint32(X)*1597334677u^uint32(Y)*3812015801u;
    H^=H>>16;H*=2246822519u;H^=H>>13;
    return float(H&0xffffff)/16777215.f;
}
float Noise(float X,float Y) {
    const int32 IX=FMath::FloorToInt(X),IY=FMath::FloorToInt(Y);
    const float U=Blend(0,1,X-IX),V=Blend(0,1,Y-IY);
    return FMath::Lerp(FMath::Lerp(Hash(IX,IY),Hash(IX+1,IY),U),FMath::Lerp(Hash(IX,IY+1),Hash(IX+1,IY+1),U),V);
}
void SplineWeights(float T,float (&W)[4]) {
    const float T2=T*T,T3=T2*T;
    W[0]=(1-3*T+3*T2-T3)/6;W[1]=(4-6*T2+3*T3)/6;
    W[2]=(1+3*T+3*T2-3*T3)/6;W[3]=T3/6;
}
}

FVector2f ASiegeGameMode::SandBedrockAt(float X,float Y) {
    if(Field.IsEmpty()) return FVector2f::ZeroVector;
    const float U=(X-FieldMin.X)/FieldSpan.X*(FieldSize-1),V=(Y-FieldMin.Y)/FieldSpan.Y*(FieldSize-1);
    if(U<1||V<1||U>=FieldSize-2||V>=FieldSize-2) return FVector2f::ZeroVector;
    const int32 IX=FMath::FloorToInt(U),IY=FMath::FloorToInt(V);
    float WX[4],WY[4];SplineWeights(U-IX,WX);SplineWeights(V-IY,WY);
    // Positive cubic weights keep relief and its normal continuous across
    // control texels, without overshooting into the surrounding sand.
    FVector2f Result=FVector2f::ZeroVector;
    for(int32 Row=0;Row<4;++Row) for(int32 Col=0;Col<4;++Col)
        Result+=Field[(IY+Row-1)*FieldSize+IX+Col-1]*(WX[Col]*WY[Row]);
    return Result;
}

float ASiegeGameMode::SandRockEdgeWeight(float X,float Y) {
    // Increase toward both ends of the playable valley and outward into the
    // mountains. This original field retains the agreed inlay layout.
    const float Ends=Blend(650,2100,FMath::Abs(X-2400));
    const float Sides=Blend(1450,3000,FMath::Abs(Y));
    return 1-(1-Ends)*(1-Sides);
}

float ASiegeGameMode::SandMountainProgressAt(float X,float Y) {
    const float Sides=Blend(800,2700,FMath::Abs(Y)-Edge(X,Y>0?1:-1));
    const float Ends=Blend(2700,4200,FMath::Abs(X-2400));
    return 1-(1-Sides)*(1-Ends);
}

void ASiegeGameMode::PrepareSandBedrock() {
    struct FDeposit { FVector2f Center,Radius; float Heading; bool Absorbed=false; };
    TArray<FDeposit> Deposits;
    SandRockSites.Reset();
    FRandomStream Random(481731);
    // Separate deposits, with a guaranteed sand gap between their footprints.
    // Only the probability increases outward; deposits never merge into a
    // continuous rock covering along the border.
    for(int32 Row=0;Row<9;++Row) for(int32 Col=0;Col<10;++Col) {
        const FVector2f Cell(-1900+Col*930,-3500+Row*875);
        const float Perimeter=SandRockEdgeWeight(Cell.X,Cell.Y);
        if(Random.FRand()>FMath::Lerp(.17f,.68f,Perimeter)) continue;
        for(int32 Attempt=0;Attempt<24;++Attempt) {
            const FVector2f At=Cell+FVector2f(Random.FRandRange(-310,310),Random.FRandRange(-270,270));
            if(GroundCoverAt(At.X,At.Y).A<.92f||FMath::Abs(At.Y)-Edge(At.X,At.Y>0?1:-1)<800) continue;
            FVector2f Radius(Random.FRandRange(210,320),Random.FRandRange(165,255));
            if(At.X>5450&&FMath::Abs(At.Y)>2300) Radius*=1.8f;
            bool Clear=true;
            for(const FDeposit& Other:Deposits)
                Clear&=FVector2f::Distance(At,Other.Center)>Radius.GetMax()+Other.Radius.GetMax()+180;
            for(const FSiegePad& Pad:Pads)
                Clear&=FVector2f::Distance(At,FVector2f(Pad.Position.X,Pad.Position.Y))>Radius.GetMax()+235;
            if(!Clear) continue;
            Deposits.Add({At,Radius,float(Random.FRandRange(-.55f,.55f))});
            SandRockSites.Add(At);
            break;
        }
    }
    auto BroadAt=[&](float X,float Y,float Growth,float WarpX,float WarpY) {
        const float Region=Noise((X+WarpX)/1150+37,(Y+WarpY)/810+11)*.72f+Noise(X/430+83,Y/370+29)*.28f;
        const float Cut=FMath::Lerp(.70f,.48f,Blend(0,.65f,Growth));
        const float Broad=Blend(Cut-.045f,Cut+.075f,Region)*Blend(.04f,.25f,Growth);
        const float Shoulder=.55f*Blend(.08f,.55f,Broad)+.45f*Blend(.45f,.95f,Broad);
        const float Ridge=Noise(X/630+61,Y/570+23);
        return FVector2f(Broad,FMath::Min(300.f,FMath::Pow(Growth,1.8f)*(110+Ridge*135+Region*55)*Shoulder));
    };
    // If an old inlay conflicts with a new slope, retire the whole inlay.
    // The mountain field never routes around it or cuts a circular hole.
    AbsorbedSandInlays=0;
    SandRockSites.Reset();
    for(FDeposit& Deposit:Deposits) {
        const float Radius=Deposit.Radius.GetMax();
        for(int32 Row=-10;Row<=10&&!Deposit.Absorbed;++Row) for(int32 Col=-10;Col<=10;++Col) {
            if(Row*Row+Col*Col>100)continue;
            const FVector2f At=Deposit.Center+FVector2f(Col,Row)*(Radius/10);
            if(GroundCoverAt(At.X,At.Y).A<.69f)continue;
            const float X=At.X,Y=At.Y;
            const float WarpX=(Noise(X/490+17,Y/370+61)-.5f)*225+(Noise(X/145+91,Y/210+3)-.5f)*38;
            const float WarpY=(Noise(Y/460+43,X/390+21)-.5f)*185+(Noise(Y/170+14,X/220+77)-.5f)*32;
            const FVector2f Broad=BroadAt(X,Y,SandMountainProgressAt(X,Y),WarpX,WarpY);
            if(Broad.X>.45f&&Broad.Y>40){Deposit.Absorbed=true;break;}
        }
        if(Deposit.Absorbed)++AbsorbedSandInlays;else SandRockSites.Add(Deposit.Center);
    }
    Field.Reset();
    Field.SetNumZeroed(FieldSize*FieldSize);
    TArray<float> AddedHeights;AddedHeights.SetNumZeroed(Field.Num());
    TArray<int32> ApprovedIndices;
    TArray<FVector2f> ApprovedValues;
    ApprovedInlaySamples=ChangedApprovedInlaySamples=0;
    SandMountainMaxSlope=0;
    TArray<FColor> Pixels;Pixels.SetNumZeroed(Field.Num());
    double SandArea[2]={},RockArea[2]={};
    float BestFocus=MAX_flt,MaxRise=0;
    FVector2f Focus(3900,-1950);
    for(int32 Row=0;Row<FieldSize;++Row) for(int32 Col=0;Col<FieldSize;++Col) {
        const float X=FieldMin.X+Col*FieldSpan.X/(FieldSize-1),Y=FieldMin.Y+Row*FieldSpan.Y/(FieldSize-1);
        float Sand=GroundCoverAt(X,Y).A;
        if(Sand<.69f) continue;
        // Erode the eligibility mask by the cubic filter's support radius.
        // Otherwise a small height tail can leak across a painted sand edge.
        for(const FVector2f Offset:{FVector2f(-28,0),FVector2f(28,0),FVector2f(0,-28),FVector2f(0,28)})
            Sand=FMath::Min(Sand,GroundCoverAt(X+Offset.X,Y+Offset.Y).A);
        float Gate=Blend(.69f,.96f,Sand)*Blend(430,680,FMath::Abs(Y)-Edge(X,Y>0?1:-1));
        Gate*=Blend(260,380,FMath::Abs(Y-RoadCenter(X)));
        Gate*=Blend(0,180,FMath::Min(FMath::Min(X-FieldMin.X,FieldMin.X+FieldSpan.X-X),
            FMath::Min(Y-FieldMin.Y,FieldMin.Y+FieldSpan.Y-Y)));
        if(Gate<.001f) continue;
        for(const FSiegePad& Pad:Pads) {
            Gate*=Blend(220,300,FVector2D::Distance(FVector2D(X,Y),FVector2D(Pad.Position)));
        }
        if(Gate<.001f) continue;

        const float WarpX=(Noise(X/490+17,Y/370+61)-.5f)*225+(Noise(X/145+91,Y/210+3)-.5f)*38;
        const float WarpY=(Noise(Y/460+43,X/390+21)-.5f)*185+(Noise(Y/170+14,X/220+77)-.5f)*32;
        const float Region=Noise((X+WarpX)/590+37,(Y+WarpY)/410+11)*.72f+Noise(X/240+83,Y/210+29)*.28f;
        const float Perimeter=SandRockEdgeWeight(X,Y);
        float Outcrop=0;
        for(const FDeposit& Deposit:Deposits) {
            if(Deposit.Absorbed)continue;
            const FVector2f Delta=FVector2f(X,Y)-Deposit.Center;
            if(Delta.SizeSquared()>FMath::Square(Deposit.Radius.GetMax()*1.42f)) continue;
            const float CS=FMath::Cos(Deposit.Heading),SN=FMath::Sin(Deposit.Heading);
            const FVector2f Local((Delta.X*CS+Delta.Y*SN)/Deposit.Radius.X,
                (-Delta.X*SN+Delta.Y*CS)/Deposit.Radius.Y);
            const float Ragged=(Noise(X/110+11,Y/95+39)-.5f)*.16f;
            Outcrop=FMath::Max(Outcrop,1-Blend(.60f,1.0f,Local.Size()+Ragged));
        }

        float Exposure=0,Rise=0;
        if(Outcrop>.001f) {
            const float U=(X+.24f*Y+WarpX)/345,V=(Y-.12f*X+WarpY)/260;
            const int32 CX=FMath::FloorToInt(U),CY=FMath::FloorToInt(V);
            float First=MAX_flt,Second=MAX_flt,Plate=0;
            for(int32 DY=-2;DY<=2;++DY) for(int32 DX=-2;DX<=2;++DX) {
                const int32 IX=CX+DX,IY=CY+DY;
                // Missing seeds and full-cell jitter give different-sized
                // natural fragments instead of a tightly packed paving grid.
                if(Hash(IX+219,IY-137)<.39f) continue;
                const float PX=IX+.02f+Hash(IX,IY)*.96f,PY=IY+.02f+Hash(IX+117,IY-83)*.96f;
                const float D=FMath::Square(PX-U)+FMath::Square(PY-V);
                if(D<First){Second=First;First=D;Plate=Hash(IX+51,IY+93);}else Second=FMath::Min(Second,D);
            }
            const float Gap=FMath::Lerp(38.f,67.f,Noise(X/530+81,Y/410+24));
            const float Joint=Blend(Gap*.18f,Gap,(FMath::Sqrt(Second)-FMath::Sqrt(First))*260);
            // A low weathered shelf, broken into uneven plates by sand-filled
            // joints. Two level shoulders read as erosion, with open sand in
            // between; this does not turn the entire sand biome into rock.
            const float Mass=Outcrop*(.18f+.82f*Joint)*(14+Plate*15+Perimeter*7);
            const float Cap=Outcrop*Joint*Blend(.48f,.67f,Region)*(4+Plate*7);
            const float FarEnd=Blend(5350,5800,X)*Blend(2100,2600,FMath::Abs(Y));
            Rise=(Mass+Cap)*Gate*(1+FarEnd*1.15f);
            Exposure=Gate*Outcrop*(.20f+.80f*Joint);
        }
        const int32 I=Row*FieldSize+Col;
        Field[I]=FVector2f(Exposure,Rise);

        // Non-overlapping agreed inlays retain their original shape. New
        // slopes grow continuously through retired inlay locations.
        const float Growth=SandMountainProgressAt(X,Y);
        const FVector2f Broad=BroadAt(X,Y,Growth,WarpX,WarpY);
        if(Outcrop>.001f&&Broad.X<.000001f){ApprovedIndices.Add(I);ApprovedValues.Add(Field[I]);}
        const float AddedMask=Gate*Broad.X;
        AddedHeights[I]=Broad.Y*Gate;
        Field[I].X=FMath::Max(Field[I].X,AddedMask);
        Pixels[I]=FColor(FMath::RoundToInt(Field[I].X*255),0,0,255);
        const int32 Zone=Growth<.20f?0:Growth>.75f?1:-1;
        if(Zone>=0){SandArea[Zone]+=Gate;RockArea[Zone]+=Field[I].X;}
        if(Exposure>.55f&&Rise>15&&X>0&&X<4800&&Y<-1400&&Y>-2800) {
            const float Score=FVector2f::DistSquared(FVector2f(X,Y),FVector2f(3000,-1950));
            if(Score<BestFocus){BestFocus=Score;Focus=FVector2f(X,Y);}
        }
    }
    // Limit the NEW relief to a gentle incline. The original inlays are not
    // filtered or rescaled. Forward/backward erosion lowers cliffs without
    // extending any height outside the sand eligibility mask.
    const float StepX=FieldSpan.X/(FieldSize-1),StepY=FieldSpan.Y/(FieldSize-1);
    const float RunX=StepX*.60f,RunY=StepY*.60f,RunDiagonal=FMath::Sqrt(StepX*StepX+StepY*StepY)*.60f;
    for(int32 Row=0;Row<FieldSize;++Row) for(int32 Col=0;Col<FieldSize;++Col) {
        const int32 I=Row*FieldSize+Col;float& H=AddedHeights[I];
        if(Col>0)H=FMath::Min(H,AddedHeights[I-1]+RunX);
        if(Row>0)H=FMath::Min(H,AddedHeights[I-FieldSize]+RunY);
        if(Row>0&&Col>0)H=FMath::Min(H,AddedHeights[I-FieldSize-1]+RunDiagonal);
        if(Row>0&&Col+1<FieldSize)H=FMath::Min(H,AddedHeights[I-FieldSize+1]+RunDiagonal);
    }
    for(int32 Row=FieldSize-1;Row>=0;--Row) for(int32 Col=FieldSize-1;Col>=0;--Col) {
        const int32 I=Row*FieldSize+Col;float& H=AddedHeights[I];
        if(Col+1<FieldSize)H=FMath::Min(H,AddedHeights[I+1]+RunX);
        if(Row+1<FieldSize)H=FMath::Min(H,AddedHeights[I+FieldSize]+RunY);
        if(Row+1<FieldSize&&Col>0)H=FMath::Min(H,AddedHeights[I+FieldSize-1]+RunDiagonal);
        if(Row+1<FieldSize&&Col+1<FieldSize)H=FMath::Min(H,AddedHeights[I+FieldSize+1]+RunDiagonal);
    }
    float FarScore[2]={MAX_flt,MAX_flt};
    FVector2f RimFocus[2]={FVector2f(3000,-3000),FVector2f(3000,3000)};
    for(int32 Row=0;Row<FieldSize;++Row) for(int32 Col=0;Col<FieldSize;++Col) {
        const int32 I=Row*FieldSize+Col;
        Field[I].Y=FMath::Max(Field[I].Y,AddedHeights[I]);
        MaxRise=FMath::Max(MaxRise,Field[I].Y);
        Pixels[I].G=FMath::RoundToInt(FMath::Clamp(Field[I].Y/300,0.f,1.f)*255);
        if(Col>0&&Col+1<FieldSize&&Row>0&&Row+1<FieldSize) {
            const float DX=(AddedHeights[I+1]-AddedHeights[I-1])/(2*StepX);
            const float DY=(AddedHeights[I+FieldSize]-AddedHeights[I-FieldSize])/(2*StepY);
            SandMountainMaxSlope=FMath::Max(SandMountainMaxSlope,FMath::Sqrt(DX*DX+DY*DY));
        }
        const float X=FieldMin.X+Col*StepX,Y=FieldMin.Y+Row*StepY;
        if(AddedHeights[I]>80&&Field[I].X>.70f&&X>1200&&X<4500&&FMath::Abs(Y)>2350&&FMath::Abs(Y)<3500) {
            const int32 Side=Y>0?1:0;
            const float Score=FVector2f::DistSquared(FVector2f(X,Y),FVector2f(3000,Side?3000:-3000));
            if(Score<FarScore[Side]){FarScore[Side]=Score;RimFocus[Side]=FVector2f(X,Y);}
        }
    }
    ApprovedInlaySamples=ApprovedIndices.Num();
    for(int32 I=0;I<ApprovedIndices.Num();++I)
        if(!Field[ApprovedIndices[I]].Equals(ApprovedValues[I],.0001f))++ChangedApprovedInlaySamples;
    BedrockZoneFractions=FVector2f(RockArea[0]/FMath::Max(1.0,SandArea[0]),RockArea[1]/FMath::Max(1.0,SandArea[1]));
    SandBedrockControl=UTexture2D::CreateTransient(FieldSize,FieldSize,PF_B8G8R8A8);
    SandBedrockControl->SRGB=false;SandBedrockControl->NeverStream=true;SandBedrockControl->Filter=TF_Trilinear;
    SandBedrockControl->AddressX=SandBedrockControl->AddressY=TA_Clamp;
    auto* Data=SandBedrockControl->GetPlatformData();
    auto StoreMip=[](FTexture2DMipMap& Mip,TConstArrayView<FColor> Colors){
        Mip.BulkData.Lock(LOCK_READ_WRITE);FMemory::Memcpy(Mip.BulkData.Realloc(Colors.Num()*sizeof(FColor)),Colors.GetData(),Colors.Num()*sizeof(FColor));Mip.BulkData.Unlock();
    };
    StoreMip(Data->Mips[0],Pixels);
    for(int32 Size=FieldSize;Size>1;Size/=2) {
        const int32 NextSize=Size/2;TArray<FColor> Next;Next.SetNumUninitialized(NextSize*NextSize);
        for(int32 Y=0;Y<NextSize;++Y) for(int32 X=0;X<NextSize;++X) {
            int32 R=0,G=0;
            for(int32 DY=0;DY<2;++DY) for(int32 DX=0;DX<2;++DX){const FColor C=Pixels[(Y*2+DY)*Size+X*2+DX];R+=C.R;G+=C.G;}
            Next[Y*NextSize+X]=FColor(R/4,G/4,0,255);
        }
        auto* Mip=new FTexture2DMipMap();Mip->SizeX=Mip->SizeY=NextSize;Mip->SizeZ=1;Data->Mips.Add(Mip);
        StoreMip(*Mip,Next);Pixels=MoveTemp(Next);
    }
    SandBedrockControl->UpdateResource();Resources.Add(SandBedrockControl);
    GroundMaterial->SetTextureParameterValue(TEXT("BedrockControl"),SandBedrockControl);
    BedrockReviewFocus=WorldAt(Focus.X,Focus.Y,8);
    SandInlayReviewFocus=BedrockReviewFocus;
    FarSandRockReviewFocus=WorldAt(RimFocus[0].X,RimFocus[0].Y,12);
    NearSideMountainReviewFocus=WorldAt(RimFocus[1].X,RimFocus[1].Y,12);
    UE_LOG(LogTemp,Display,TEXT("Sand rock sections: %d inlays retained, %d overlapping inlays retired, %d/%d retained samples altered; foothills %.2f%%, outer slopes %.2f%% rock; %.1fcm relief; slope %.3f, no loose scan props or protective holes."),
        SandRockSites.Num(),AbsorbedSandInlays,ChangedApprovedInlaySamples,ApprovedInlaySamples,BedrockZoneFractions.X*100,BedrockZoneFractions.Y*100,MaxRise,SandMountainMaxSlope);
}
