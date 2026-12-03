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
    OriginalBedrockZoneFractions=FVector2f(RockArea[0]/FMath::Max(1.0,SandArea[0]),RockArea[1]/FMath::Max(1.0,SandArea[1]));

    // Two authored slots follow the marked strip to the left of the original
    // low inlay. Every footprint must fit on flat sand outside the mountains.
    struct FShoulder {
        FVector2f Center,Radius;
        float Heading,Phase,Power,Height,JointScale;
    };
    TArray<FShoulder> Shoulders;
    FVector2f FootAnchor=Focus;
    bool FoundMarkedInlay=false;
    for(const FDeposit& Original:Deposits)if(!Original.Absorbed&&Original.Center.Y<0&&Original.Center.X>=0&&Original.Center.X<1600) {
        if(!FoundMarkedInlay||Original.Center.X<FootAnchor.X){FootAnchor=Original.Center;FoundMarkedInlay=true;}
    }
    const FVector2f Radii[]={FVector2f(165,78),FVector2f(185,68)};
    const float Powers[]={1.8f,2.0f},Heights[]={22,24};
    for(int32 Slot=0;Slot<2;++Slot) {
        const FVector2f Radius=Radii[Slot];
        const float TargetX=FootAnchor.X-400-Slot*840;
        float BestScore=MAX_flt,BestHeading=0;
        FVector2f BestSite=FVector2f::ZeroVector;
        for(float X=TargetX-180;X<=TargetX+180;X+=30)for(float Y=FootAnchor.Y-650;Y<=FootAnchor.Y+450;Y+=25) {
            if(Y>-1250||GroundCoverAt(X,Y).A<.94f)continue;
            const FVector2f At(X,Y),Base=SandBedrockAt(X,Y);
            if(Base.X>.00001f||Base.Y>.00001f)continue;
            bool Clear=true;
            for(const FShoulder& Other:Shoulders)
                Clear&=FVector2f::Distance(At,Other.Center)>(Radius.GetMax()+Other.Radius.GetMax())*1.15f+100;
            for(const FSiegePad& Pad:Pads)
                Clear&=FVector2f::Distance(At,FVector2f(Pad.Position.X,Pad.Position.Y))>Radius.GetMax()*1.55f+250;
            if(!Clear)continue;
            float Contact=MAX_flt,Heading=0;
            // Only the valley-facing foot of the existing mountain qualifies.
            for(float Reach=200;Reach<=500&&Contact==MAX_flt;Reach+=50)for(int32 Direction=-2;Direction<=2;++Direction) {
                const float Angle=-PI*.5f+Direction*.30f;
                const FVector2f TowardMountain(FMath::Cos(Angle),FMath::Sin(Angle));
                const FVector2f P=At+TowardMountain*Reach;
                if(SandBedrockAt(P.X,P.Y).Y>18){Contact=Reach;Heading=Angle+PI*.5f;break;}
            }
            if(Contact==MAX_flt)continue;
            const float CS=FMath::Cos(Heading),SN=FMath::Sin(Heading);
            // The full area, plus the filter margin, must be outside all
            // original relief. A tip cannot land on a slope or an old inlay.
            const float Reach=Radius.GetMax()*1.55f+30;
            for(float DY=-Reach;DY<=Reach&&Clear;DY+=25)for(float DX=-Reach;DX<=Reach;DX+=25) {
                const float U=(DX*CS+DY*SN)/(Radius.X*1.40f+28),V=(-DX*SN+DY*CS)/(Radius.Y*1.40f+28);
                if(U*U+V*V>1)continue;
                const FVector2f P=At+FVector2f(DX,DY),Original=SandBedrockAt(P.X,P.Y);
                if(Original.X>.00001f||Original.Y>.00001f||GroundCoverAt(P.X,P.Y).A<.75f){Clear=false;break;}
            }
            if(!Clear)continue;
            const float Score=FMath::Abs(X-TargetX)+.28f*FMath::Abs(Y-FootAnchor.Y)+Contact*.18f;
            if(Score<BestScore){BestScore=Score;BestSite=At;BestHeading=Heading;}
        }
        if(BestScore<MAX_flt)Shoulders.Add({BestSite,Radius,BestHeading,float(Slot)*3.86f,Powers[Slot],Heights[Slot],float(145+Slot*46)});
    }
    AddedSandOutcrops=Shoulders.Num();
    AddedSandOutcropMaxRise=0;
    float ShoulderFocusScore=MAX_flt;
    FVector2f ShoulderFocus(3000,-1950);
    const TArray<FVector2f> OriginalField=Field;
    ChangedSandMountainSamples=0;
    for(const FShoulder& Shoulder:Shoulders) {
        const float Reach=Shoulder.Radius.GetMax()*1.55f;
        const int32 X0=FMath::Clamp(FMath::FloorToInt((Shoulder.Center.X-Reach-FieldMin.X)/StepX),0,FieldSize-1);
        const int32 X1=FMath::Clamp(FMath::CeilToInt((Shoulder.Center.X+Reach-FieldMin.X)/StepX),0,FieldSize-1);
        const int32 Y0=FMath::Clamp(FMath::FloorToInt((Shoulder.Center.Y-Reach-FieldMin.Y)/StepY),0,FieldSize-1);
        const int32 Y1=FMath::Clamp(FMath::CeilToInt((Shoulder.Center.Y+Reach-FieldMin.Y)/StepY),0,FieldSize-1);
        const float CS=FMath::Cos(Shoulder.Heading),SN=FMath::Sin(Shoulder.Heading);
        for(int32 Row=Y0;Row<=Y1;++Row)for(int32 Col=X0;Col<=X1;++Col) {
            const int32 I=Row*FieldSize+Col;
            const float X=FieldMin.X+Col*StepX,Y=FieldMin.Y+Row*StepY;
            const FVector2f Delta=FVector2f(X,Y)-Shoulder.Center;
            float U=(Delta.X*CS+Delta.Y*SN)/Shoulder.Radius.X;
            float V=(-Delta.X*SN+Delta.Y*CS)/Shoulder.Radius.Y;
            U+=(Noise(X/160+41,Y/145+17)-.5f)*.18f;
            V+=(Noise(X/175+73,Y/130+39)-.5f)*.22f;
            const float Angle=FMath::Atan2(V,U);
            const float Outline=1+.13f*FMath::Sin(3*Angle+Shoulder.Phase)+.075f*FMath::Sin(5*Angle-Shoulder.Phase);
            const float Contour=FMath::Pow(FMath::Pow(FMath::Abs(U),Shoulder.Power)+FMath::Pow(FMath::Abs(V),Shoulder.Power),1/Shoulder.Power)/Outline;
            const float Footprint=1-Blend(.56f,1.05f,Contour);
            if(Footprint<.001f)continue;
            // Refuse any original mountain or low inlay texel, even if a
            // future outline change extends beyond the placement survey.
            if(OriginalField[I].X>.00001f||OriginalField[I].Y>.00001f)continue;
            float Sand=GroundCoverAt(X,Y).A;
            for(const FVector2f Offset:{FVector2f(-28,0),FVector2f(28,0),FVector2f(0,-28),FVector2f(0,28)})
                Sand=FMath::Min(Sand,GroundCoverAt(X+Offset.X,Y+Offset.Y).A);
            const float Gate=Blend(.69f,.96f,Sand)*Blend(700,830,FMath::Abs(Y)-Edge(X,Y>0?1:-1));
            if(Gate<.001f)continue;
            // Jittered fracture seeds make unequal plates. A broad dust apron
            // buries their ends; the joints only modulate positive new relief.
            const float Warp=(Noise(X/190+31,Y/170+67)-.5f)*.22f;
            const float A=(Delta.X*CS+Delta.Y*SN)/Shoulder.JointScale+Warp;
            const float B=(-Delta.X*SN+Delta.Y*CS)/(Shoulder.JointScale*.83f)-Warp;
            const int32 CX=FMath::FloorToInt(A),CY=FMath::FloorToInt(B);
            float First=MAX_flt,Second=MAX_flt,Plate=0;
            for(int32 DY=-2;DY<=2;++DY)for(int32 DX=-2;DX<=2;++DX) {
                const int32 IX=CX+DX,IY=CY+DY;
                if(Hash(IX+int32(Shoulder.Center.X)+13,IY+int32(Shoulder.Center.Y)-47)<.28f)continue;
                const float PX=IX+.1f+.8f*Hash(IX+int32(Shoulder.Center.X),IY+31);
                const float PY=IY+.1f+.8f*Hash(IX+71,IY+int32(Shoulder.Center.Y));
                const float D=FMath::Square(PX-A)+FMath::Square(PY-B);
                if(D<First){Second=First;First=D;Plate=Hash(IX+37,IY+91);}else Second=FMath::Min(Second,D);
            }
            const float Joint=Blend(3,Shoulder.JointScale*.14f,(FMath::Sqrt(Second)-FMath::Sqrt(First))*Shoulder.JointScale);
            const float Shelf=Footprint*Gate;
            const float Rise=Shelf*(.18f+.82f*Joint)*Shoulder.Height*(.45f+.55f*Plate);
            Field[I].Y=FMath::Max(Field[I].Y,Rise);
            Field[I].X=FMath::Max(Field[I].X,Shelf*(.13f+.87f*Joint));
            AddedSandOutcropMaxRise=FMath::Max(AddedSandOutcropMaxRise,Rise);
        }
        const float Score=FVector2f::DistSquared(Shoulder.Center,FVector2f(3000,-1950));
        if(Score<ShoulderFocusScore){ShoulderFocusScore=Score;ShoulderFocus=Shoulder.Center;}
    }
    // Refresh the existing control map, including its height channel, so the
    // material, terrain geometry and verification all see the same shelves.
    RockArea[0]=RockArea[1]=0;
    for(int32 Row=0;Row<FieldSize;++Row)for(int32 Col=0;Col<FieldSize;++Col) {
        const int32 I=Row*FieldSize+Col;
        if((OriginalField[I].X>.00001f||OriginalField[I].Y>.00001f)&&Field[I]!=OriginalField[I])++ChangedSandMountainSamples;
        const float X=FieldMin.X+Col*StepX,Y=FieldMin.Y+Row*StepY;
        Pixels[I]=FColor(FMath::RoundToInt(Field[I].X*255),FMath::RoundToInt(FMath::Clamp(Field[I].Y/300,0.f,1.f)*255),0,255);
        const float Growth=SandMountainProgressAt(X,Y);
        const int32 Zone=Growth<.20f?0:Growth>.75f?1:-1;
        if(Zone>=0)RockArea[Zone]+=Field[I].X;
    }
    SandOutcropReviewFocus=WorldAt(ShoulderFocus.X,ShoulderFocus.Y,8);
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
    UE_LOG(LogTemp,Display,TEXT("Foot inlays: %d local footprints, %.2fcm maximum relief; %d original mountain samples changed; original inlay %.1f, %.1f; review %.1f, %.1f."),AddedSandOutcrops,AddedSandOutcropMaxRise,ChangedSandMountainSamples,Focus.X,Focus.Y,ShoulderFocus.X,ShoulderFocus.Y);
    for(const FShoulder& Shoulder:Shoulders)UE_LOG(LogTemp,Display,TEXT("Foot inlay location: %.1f, %.1f; %.1f x %.1fcm."),Shoulder.Center.X,Shoulder.Center.Y,Shoulder.Radius.X*2,Shoulder.Radius.Y*2);
    for(const FDeposit& Original:Deposits)if(!Original.Absorbed)UE_LOG(LogTemp,Display,TEXT("Original low inlay: %.1f, %.1f."),Original.Center.X,Original.Center.Y);
}
