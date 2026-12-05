#include "SiegeWorld.h"
#include "Async/ParallelFor.h"

namespace {
constexpr int32 ForestFieldSize=1024;
const FVector2f Low(-2400,-4000),Span(9600,8000);
TArray<FVector2f> ForestField;
float Blend(float A,float B,float V){return FMath::SmoothStep(A,B,V);}
float Hash(int32 X,int32 Y){uint32 H=uint32(X)*1597334677u^uint32(Y)*3812015801u;H^=H>>16;H*=2246822519u;H^=H>>13;return float(H&0xffffff)/16777215.f;}
float Noise(float X,float Y){const int32 IX=FMath::FloorToInt(X),IY=FMath::FloorToInt(Y);const float U=Blend(0,1,X-IX),V=Blend(0,1,Y-IY);return FMath::Lerp(FMath::Lerp(Hash(IX,IY),Hash(IX+1,IY),U),FMath::Lerp(Hash(IX,IY+1),Hash(IX+1,IY+1),U),V);}
void Weights(float T,float (&W)[4]){const float T2=T*T,T3=T2*T;W[0]=(1-3*T+3*T2-T3)/6;W[1]=(4-6*T2+3*T3)/6;W[2]=(1+3*T+3*T2-3*T3)/6;W[3]=T3/6;}

// The same broad strata, two shoulders and slope limit as the restored sand
// generator. A separate field keeps every existing sand vertex unchanged.
FVector2f RawForestRockAt(float X,float Y,float Growth) {
    X+=1100;Y+=1700;
    const float WarpX=(Noise(X/490+17,Y/370+61)-.5f)*225+(Noise(X/145+91,Y/210+3)-.5f)*38;
    const float WarpY=(Noise(Y/460+43,X/390+21)-.5f)*185+(Noise(Y/170+14,X/220+77)-.5f)*32;
    const float Region=Noise((X+WarpX)/1150+37,(Y+WarpY)/810+11)*.72f+Noise(X/430+83,Y/370+29)*.28f;
    const float Cut=FMath::Lerp(.70f,.48f,Blend(0,.65f,Growth));
    const float Broad=Blend(Cut-.045f,Cut+.075f,Region)*Blend(.04f,.25f,Growth);
    const float Shoulder=.55f*Blend(.08f,.55f,Broad)+.45f*Blend(.45f,.95f,Broad);
    const float Ridge=Noise(X/630+61,Y/570+23);
    return FVector2f(Broad,FMath::Min(300.f,FMath::Pow(Growth,1.8f)*(110+Ridge*135+Region*55)*Shoulder));
}

float PlateInterior(FVector2f P,const FVector2f* Outline,int32 Count) {
    float Inside=MAX_flt;
    for(int32 I=0;I<Count;++I) {
        const FVector2f A=Outline[I],E=Outline[(I+1)%Count]-A,D=P-A;
        Inside=FMath::Min(Inside,(E.X*D.Y-E.Y*D.X)/E.Size());
    }
    return Inside;
}

FVector2f EntranceRockAt(float X,float Y,float FootDistance) {
    if(X<-1350||X>260||Y<880||Y>2750)return FVector2f::ZeroVector;
    // Interlocking, oblique rock beds extend from the existing mountain.
    // Straight fractured faces and uneven shelves replace radial hill caps.
    static const FVector2f MainBed[]={{-1040,1950},{-760,1510},{-420,1110},{-170,1060},
        {40,1250},{-390,1810},{-780,2180}};
    static const FVector2f RearBed[]={{-1000,2300},{-790,1980},{-450,1710},{-170,1750},
        {80,1970},{-230,2230},{-640,2470},{-910,2500}};
    const FVector2f P(X+(Noise(X/240+19,Y/190+41)-.5f)*78,
        Y+(Noise(Y/270+73,X/220+11)-.5f)*66);
    const float A=PlateInterior(P,MainBed,UE_ARRAY_COUNT(MainBed));
    const float B=PlateInterior(P,RearBed,UE_ARRAY_COUNT(RearBed));
    const float MainShelf=.37f*Blend(-150,45,A)+.43f*Blend(25,155,A)+.20f*Blend(135,235,A);
    const float RearShelf=.32f*Blend(-160,60,B)+.50f*Blend(35,145,B)+.18f*Blend(145,240,B);
    const float MainTop=132+Noise(X/340+13,Y/290+59)*22+.014f*(Y-1300);
    const float RearTop=155+Noise(X/380+81,Y/310+17)*31-.016f*(X+450);
    const float Fault=Blend(8,26,FMath::Abs(X*.64f+Y*.77f-975+(Noise(X/210+71,Y/190+3)-.5f)*34));
    const float Relief=FMath::Max(MainShelf*MainTop,RearShelf*RearTop)*(.84f+.16f*Fault);
    return FVector2f(Blend(-90,55,FMath::Max(A,B)),Relief)*Blend(360,570,FootDistance);
}
}

FVector2f ASiegeGameMode::ForestMountainAt(float X,float Y) {
    if(ForestField.IsEmpty())return FVector2f::ZeroVector;
    const float U=(X-Low.X)/Span.X*(ForestFieldSize-1);
    const float V=FMath::Clamp((Y-Low.Y)/Span.Y*(ForestFieldSize-1),1.f,float(ForestFieldSize-3));
    if(U<1||U>=ForestFieldSize-2)return FVector2f::ZeroVector;
    const int32 IX=FMath::FloorToInt(U),IY=FMath::FloorToInt(V);
    float WX[4],WY[4];Weights(U-IX,WX);Weights(V-IY,WY);
    FVector2f Result=FVector2f::ZeroVector;
    for(int32 Row=0;Row<4;++Row)for(int32 Col=0;Col<4;++Col)
        Result+=ForestField[(IY+Row-1)*ForestFieldSize+IX+Col-1]*(WX[Col]*WY[Row]);
    return Result;
}

void ASiegeGameMode::PrepareForestMountains() {
    ForestField.Init(FVector2f::ZeroVector,ForestFieldSize*ForestFieldSize);
    ParallelFor(ForestFieldSize, [this](int32 Row) {
        const float Y=Low.Y+Row*Span.Y/(ForestFieldSize-1);
        for(int32 Col=0;Col<ForestFieldSize;++Col) {
            const float X=Low.X+Col*Span.X/(ForestFieldSize-1);
            const float D=FMath::Abs(Y)-Edge(X,Y>0?1:-1);
            const FVector2f EntranceRock=EntranceRockAt(X,Y,D);
            if(D<=1100&&EntranceRock.Y<=0)continue;
            float Sand=GroundCoverAt(X,Y).A;
            // Include the interior of the cubic sampling footprint: a ring alone
            // can miss a small painted sand island between the field vertices.
            for(int32 DY=-2;DY<=2&&Sand<.06f;++DY)for(int32 DX=-2;DX<=2&&Sand<.06f;++DX)
                Sand=FMath::Max(Sand,GroundCoverAt(X+DX*12,Y+DY*12).A);
            for(int32 I=0;I<16&&Sand<.06f;++I) {
                const float A=I*PI/8;
                Sand=FMath::Max(Sand,GroundCoverAt(X+FMath::Cos(A)*60,Y+FMath::Sin(A)*60).A);
            }
            const float Gate=1-Blend(.015f,.06f,Sand);
            if(Gate<=0)continue;
            FVector2f Rock=RawForestRockAt(X,Y,Blend(1100,2750,D));
            Rock.X=FMath::Max(Rock.X,EntranceRock.X);Rock.Y=FMath::Max(Rock.Y,EntranceRock.Y);
            ForestField[Row*ForestFieldSize+Col]=Rock*Gate;
        }
    });
    const float StepX=Span.X/(ForestFieldSize-1),StepY=Span.Y/(ForestFieldSize-1);
    const float RunX=StepX*.60f,RunY=StepY*.60f,RunDiagonal=FMath::Sqrt(StepX*StepX+StepY*StepY)*.60f;
    for(int32 Row=0;Row<ForestFieldSize;++Row)for(int32 Col=0;Col<ForestFieldSize;++Col) {
        const int32 I=Row*ForestFieldSize+Col;float& H=ForestField[I].Y;
        if(Col>0)H=FMath::Min(H,ForestField[I-1].Y+RunX);
        if(Row>0)H=FMath::Min(H,ForestField[I-ForestFieldSize].Y+RunY);
        if(Row>0&&Col>0)H=FMath::Min(H,ForestField[I-ForestFieldSize-1].Y+RunDiagonal);
        if(Row>0&&Col+1<ForestFieldSize)H=FMath::Min(H,ForestField[I-ForestFieldSize+1].Y+RunDiagonal);
    }
    for(int32 Row=ForestFieldSize-1;Row>=0;--Row)for(int32 Col=ForestFieldSize-1;Col>=0;--Col) {
        const int32 I=Row*ForestFieldSize+Col;float& H=ForestField[I].Y;
        if(Col+1<ForestFieldSize)H=FMath::Min(H,ForestField[I+1].Y+RunX);
        if(Row+1<ForestFieldSize)H=FMath::Min(H,ForestField[I+ForestFieldSize].Y+RunY);
        if(Row+1<ForestFieldSize&&Col>0)H=FMath::Min(H,ForestField[I+ForestFieldSize-1].Y+RunDiagonal);
        if(Row+1<ForestFieldSize&&Col+1<ForestFieldSize)H=FMath::Min(H,ForestField[I+ForestFieldSize+1].Y+RunDiagonal);
    }
    ForestMountainMaxHeight=ForestMountainMaxSlope=0;
    float Best=MAX_flt;FVector2f Focus(5200,-3000);
    for(int32 Row=1;Row<ForestFieldSize-1;++Row)for(int32 Col=1;Col<ForestFieldSize-1;++Col) {
        const int32 I=Row*ForestFieldSize+Col;
        const float X=Low.X+Col*StepX,Y=Low.Y+Row*StepY,H=ForestField[I].Y;
        ForestMountainMaxHeight=FMath::Max(ForestMountainMaxHeight,H);
        const float DX=(ForestField[I+1].Y-ForestField[I-1].Y)/(2*StepX),DY=(ForestField[I+ForestFieldSize].Y-ForestField[I-ForestFieldSize].Y)/(2*StepY);
        ForestMountainMaxSlope=FMath::Max(ForestMountainMaxSlope,FMath::Sqrt(DX*DX+DY*DY));
        const float Score=FVector2f::DistSquared(FVector2f(X,Y),FVector2f(5200,-3000));
        if(H>125&&ForestField[I].X>.75f&&Score<Best){Best=Score;Focus=FVector2f(X,Y);}
    }
    GreenMountainReviewFocus=WorldAt(Focus.X,Focus.Y,12);
    UE_LOG(LogTemp,Display,TEXT("Forest rock mountains: %.1fcm maximum relief, %.3f maximum slope; separate positive relief on grass, restored sand untouched."),ForestMountainMaxHeight,ForestMountainMaxSlope);
}
