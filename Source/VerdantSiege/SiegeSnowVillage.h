#pragma once

#include "CoreMinimal.h"

class ASiegeGameMode;
class UMaterialInstanceDynamic;

namespace SnowVillage {
constexpr float West=-11200.f, East=-390.f, South=-1200.f, North=-5650.f;
constexpr float PlainChannel=.18f;
constexpr float BranchHalfWidth=570.f;

enum EVillageModel : uint8 { Chalet, StoneHouse, Workshop, Hatchback, Wagon, CargoVan, ModelCount };
enum class EFrontage : uint8 { MainNorth, MainSouth, BackNorth, LowerNorth, LowerSouth, Count };

struct FHomeSite {
    EVillageModel Model;
    EFrontage Frontage;
    float X,Setback,YawOffset,Scale;
};

inline constexpr FHomeSite Homes[]={
    {StoneHouse,EFrontage::MainNorth,-7600,-565,-11,.92f},
    {Chalet,EFrontage::MainNorth,-6910,-595,  3,.92f},
    {StoneHouse,EFrontage::MainNorth,-6230,-560, -6,1.f},
    {Chalet,EFrontage::MainNorth,-5530,-610,  4,.96f},
    {StoneHouse,EFrontage::MainNorth,-4430,-580,  1,.95f},
    {Chalet,EFrontage::MainNorth,-3810,-585, -9,.94f},
    {Chalet,EFrontage::MainSouth,-7410, 620,  4,.92f},
    {StoneHouse,EFrontage::MainSouth,-6670, 575, -4,.95f},
    {Chalet,EFrontage::MainSouth,-5940, 635,  6,.94f},
    {StoneHouse,EFrontage::MainSouth,-5245, 590, -8,1.f},
    {Chalet,EFrontage::MainSouth,-4290, 605,  3,.89f},
    {Chalet,EFrontage::BackNorth,-6760,-535,  8,.91f},
    {StoneHouse,EFrontage::BackNorth,-6105,-520, -3,.95f},
    {Workshop,EFrontage::BackNorth,-5445,-480,  6,.86f},
    {Chalet,EFrontage::BackNorth,-4810,-550, -7,.93f},
    {StoneHouse,EFrontage::LowerNorth,-3720,-665,  0,.96f},
    {Chalet,EFrontage::LowerNorth,-2430,-665,  0,1.02f},
    {StoneHouse,EFrontage::LowerNorth,-1210,-665,  0,.97f},
    {Chalet,EFrontage::LowerNorth, -80,-665,  0,.97f},
    {StoneHouse,EFrontage::LowerNorth, 790,-590,  0,.94f},
    {Chalet,EFrontage::LowerSouth,-3280, 665,  0,.99f},
    {StoneHouse,EFrontage::LowerSouth,-1980, 665,  0,1.02f},
    {Chalet,EFrontage::LowerSouth,-725, 665,  0,.96f},
    {StoneHouse,EFrontage::LowerSouth, 375, 665,  0,.97f},
    {Chalet,EFrontage::LowerSouth, 1240, 665,  0,.95f}
};

struct FParkingLot {
    float X,Y,HalfWidth,HalfDepth;
    int32 Slots, Side;
};

inline constexpr FParkingLot ParkingLots[]={
    {-1555,-1570,357,210,3,1},
    {-3700,-2190,367,216,3,1},
    {-4970,-3120,276,206,3,-1}
};

inline bool InBounds(float X,float Y) {
    return X>West&&X<East&&Y>North&&Y<South;
}

inline float BranchCenter(float Y) {
    return -3130.f+570.f*FMath::SmoothStep(-4110.f,-1410.f,Y);
}

inline float BranchSpan(float Y) {
    return FMath::SmoothStep(-13000.f,-10800.f,Y)*(1.f-FMath::SmoothStep(-1300.f,-1090.f,Y));
}

inline bool NearBranch(float X,float Y,float Margin) {
    return BranchSpan(Y)>.20f&&FMath::Abs(X-BranchCenter(Y))<BranchHalfWidth+Margin;
}

inline float Ease(float Begin,float End,float At) {
    const float T=FMath::Clamp((At-Begin)/(End-Begin),0.f,1.f);
    return T*T*T*(T*(6.f*T-15.f)+10.f);
}

inline float BranchBed(float X,float Y) {
    if(X<-5200.f||X>-1000.f||Y<-13000.f||Y>-1248.f)return 0.f;
    const float Across=FMath::Abs(X-BranchCenter(Y));
    const float Shoulder=1.f-Ease(BranchHalfWidth+145.f,BranchHalfWidth+1425.f,Across);
    return Shoulder*Ease(-13000.f,-10700.f,Y)*(1.f-Ease(-1470.f,-1248.f,Y));
}

inline float MainCenter(float X) {
    const float Junction=FMath::SmoothStep(-2490.f,-630.f,X);
    const float WestTurn=FMath::SmoothStep(3340.f,7310.f,-X);
    return FMath::Lerp(-2565.f,-1265.f,Junction)-210.f*WestTurn;
}

inline float StreetProfile(float Offset,float Width) {
    return FMath::Max(0.f,1.f-FMath::Abs(Offset)/Width);
}

inline float MainStreet(float X,float Y) {
    const float RunIn=FMath::SmoothStep(West,West+460.f,X);
    const float TieIn=1.f-FMath::SmoothStep(-674.f,East,X);
    return StreetProfile(Y-MainCenter(X),386.f)*RunIn*TieIn;
}

inline float BackCenter(float X) {
    return -4110.f-110.f*FMath::Sin((X+4300.f)/2190.f);
}

constexpr float LowerStreetY=2580.f;
constexpr float LowerStreetEnd=1430.f;
constexpr float LowerClearingEnd=2120.f;

inline float FrontageY(EFrontage Frontage,float X) {
    switch(Frontage) {
        case EFrontage::BackNorth:return BackCenter(X);
        case EFrontage::LowerNorth:
        case EFrontage::LowerSouth:return LowerStreetY;
        default:return MainCenter(X);
    }
}

inline bool IsLower(const FHomeSite& Home) {
    return Home.Frontage==EFrontage::LowerNorth||Home.Frontage==EFrontage::LowerSouth;
}

struct FUtilityRun {
    EFrontage Frontage;
    float Begin,End,Offset,PoleHeight;
    int32 Spans;
    bool bSingle=false;
};

inline constexpr float UtilityFeedWest=-13400.f;
inline constexpr FUtilityRun UtilityRuns[]={
    {EFrontage::MainNorth,-7980,-3835,-315,510,6},
    {EFrontage::MainSouth,-7830,-3960,310,490,5},
    {EFrontage::BackNorth,-7120,-4530,-299,474,3},
    {EFrontage::LowerNorth,-4025,1080,-360,378,4,true},
    {EFrontage::LowerSouth,-4005,1365,363,378,4,true}
};

inline float UtilityY(const FUtilityRun& Run,float X) {
    const float Bend=Run.bSingle?425.f*(1.f-Ease(-6490.f,Run.Begin,X)):0.f;
    return FrontageY(Run.Frontage,X)+Run.Offset+Bend;
}

inline bool UtilityFeedClearance(float X,float Y) {
    if(X<UtilityFeedWest||X>-4025.f)return false;
    for(const FUtilityRun& Run:UtilityRuns) {
        if(X<Run.Begin&&FMath::Abs(Y-UtilityY(Run,X))<132.f)return true;
    }
    return false;
}

inline FVector2f HomeLocation(const FHomeSite& Home) {
    return {Home.X,FrontageY(Home.Frontage,Home.X)+Home.Setback};
}

inline float HomeYaw(const FHomeSite& Home) {
    return (Home.Setback>0.f?180.f:0.f)+Home.YawOffset;
}

inline FVector2f HomeEntry(const FHomeSite& Home,float Extra=0.f) {
    const float Depth=Home.Model==Chalet?210.f:Home.Model==StoneHouse?185.f:151.f;
    const float Turn=FMath::DegreesToRadians(HomeYaw(Home));
    const FVector2f Front(-FMath::Sin(Turn),FMath::Cos(Turn));
    return HomeLocation(Home)+Front*(Depth*Home.Scale+Extra);
}

struct FHomeParking {
    float X, Offset;
    EVillageModel Model;
};

inline constexpr FHomeParking HomeParking[]={
    {-3760, 470, Wagon},
    {-3270,-496, Hatchback},
    {-2760, 505, CargoVan},
    {-1510, 500, Hatchback},
    {-775,-490, Wagon},
    {-515,-501,CargoVan},
    {-125,499,Wagon},
    {357,-494,Hatchback},
    {805,495,Wagon}
};

inline FVector2f HomeParkingAt(const FHomeParking& Bay) {
    return {Bay.X,LowerStreetY+Bay.Offset};
}

inline float SouthGrade(float X,float Y) {
    return -13.f+.017f*(Y-1630.f)-.0025f*(X+2150.f);
}

inline float LotProfile(float X,float Y,const FParkingLot& Lot) {
    const FVector2f Corner(FMath::Max(0.f,FMath::Abs(X-Lot.X)-Lot.HalfWidth+68.f),
        FMath::Max(0.f,FMath::Abs(Y-Lot.Y)-Lot.HalfDepth+54.f));
    const float Pad=1.f-FMath::SmoothStep(16.f,114.f,Corner.Size());
    const float Entrance=StreetProfile(X-Lot.X,208.f)*
        (1.f-FMath::SmoothStep(160.f,520.f,FMath::Abs(Y-Lot.Y)));
    return FMath::Max(.63f*Pad,.72f*Entrance);
}

inline float SegmentProfile(FVector2f Point,FVector2f Start,FVector2f End,float Width) {
    if(Point.X<FMath::Min(Start.X,End.X)-Width||Point.X>FMath::Max(Start.X,End.X)+Width||
        Point.Y<FMath::Min(Start.Y,End.Y)-Width||Point.Y>FMath::Max(Start.Y,End.Y)+Width)return 0.f;
    const FVector2f Delta=End-Start;
    const float T=FMath::Clamp(FVector2f::DotProduct(Point-Start,Delta)/Delta.SizeSquared(),0.f,1.f);
    return StreetProfile((Point-Start-Delta*T).Size(),Width);
}

inline float SouthApproach(FVector2f Point,float Width) {
    if(Point.X<-5340.f||Point.X>-3350.f||Point.Y>3400.f||Point.Y<1050.f)return 0.f;
    static const FVector2f Route[]={{-4660,1270},{-4660,1710},{-4540,2110},
        {-4310,2405},{-4015,2555},{-3730,LowerStreetY}};
    float Lane=0.f;
    for(int32 I=1;I<UE_ARRAY_COUNT(Route);++I) {
        Lane=FMath::Max(Lane,SegmentProfile(Point,Route[I-1],Route[I],Width));
    }
    return Lane;
}

inline float SouthClearing(float X,float Y) {
    if(X<-5470.f||X>LowerClearingEnd||Y<1320.f||Y>4220.f)return 0.f;
    const float Width=Ease(-4950.f,-4070.f,X)*(1.f-Ease(1490.f,LowerClearingEnd,X));
    const float TerraceShoulder=290.f*Ease(750.f,1450.f,X);
    const float Plain=Width*Ease(1510.f+TerraceShoulder,1640.f+TerraceShoulder,Y)*(1.f-Ease(3520.f,4220.f,Y));
    const float Approach=Ease(.02f,.60f,SouthApproach({X,Y},780.f))*Ease(1320.f,1670.f,Y);
    return FMath::Max(Plain,Approach);
}

inline float SouthStreet(FVector2f Point) {
    const float Street=SegmentProfile(Point,{-3770,LowerStreetY},{LowerStreetEnd,LowerStreetY},370.f);
    return FMath::Max(Street,SouthApproach(Point,370.f));
}

inline float RidgeLane(FVector2f Point) {
    if(Point.X<-4380.f||Point.X>-1995.f||Point.Y<-4430.f||Point.Y>-2225.f)return 0.f;
    static const FVector2f Route[]={{-4110,-4120},{-3660,-4160},{-3330,-4080},{-3060,-3920},
        {-2840,-3660},{-2670,-3330},{-2500,-3000},{-2270,-2500}};
    float Lane=0.f;
    for(int32 I=1;I<UE_ARRAY_COUNT(Route);++I) {
        Lane=FMath::Max(Lane,SegmentProfile(Point,Route[I-1],Route[I],262.f));
    }
    return Lane;
}

inline float Driveways(FVector2f Point) {
    const bool bLower=Point.Y>0.f;
    if(bLower?(Point.X<-3970.f||Point.X>LowerStreetEnd||Point.Y<1690.f||Point.Y>3510.f):
        (Point.X<-7840.f||Point.X>-3470.f||Point.Y<-4810.f||Point.Y>-1760.f))return 0.f;
    float Driveway=0.f;
    for(const FHomeSite& Home:Homes) {
        if(IsLower(Home)!=bLower||FMath::Abs(Point.X-Home.X)>186.f)continue;
        const FVector2f Curb(Home.X,FrontageY(Home.Frontage,Home.X)+FMath::Sign(Home.Setback)*215.f);
        Driveway=FMath::Max(Driveway,SegmentProfile(Point,Curb,HomeEntry(Home,5.f),145.f));
    }
    return .76f*Driveway;
}

inline float SouthParking(FVector2f Point) {
    float Parking=0.f;
    for(const FHomeParking& Bay:HomeParking) {
        const FVector2f At=HomeParkingAt(Bay);
        const FVector2f Curb(At.X,LowerStreetY+FMath::Sign(Bay.Offset)*218.f);
        Parking=FMath::Max(Parking,SegmentProfile(Point,Curb,At,140.f));
    }
    return .76f*Parking;
}

inline bool HomeClearance(float X,float Y,float Margin) {
    const FVector2f Point(X,Y);
    for(const FHomeSite& Home:Homes) {
        const float HalfWidth=Home.Model==Workshop?180.f:276.f;
        if(FMath::Abs(X-Home.X)>HalfWidth*Home.Scale+Margin)continue;
        const FVector2f At=HomeLocation(Home);
        const float HalfDepth=Home.Model==Chalet?222.f:Home.Model==StoneHouse?205.f:169.f;
        if(FMath::Abs(Y-At.Y)<HalfDepth*Home.Scale+Margin)return true;
    }
    return Driveways(Point)>.13f||(Y>0.f&&(SouthStreet(Point)>.08f||SouthParking(Point)>.10f));
}

inline float Clearing(float X,float Y) {
    if(!InBounds(X,Y))return 0.f;
    // Keep the entire built-up area planar. Feather only into the highway,
    // the western background and the natural scree under the cliff.
    const float RockFoot=-1170.f-1320.f*Ease(2165.f,3210.f,-Y);
    const float WestBlend=Ease(West,-8050.f,X);
    const float EastBlend=1.f-Ease(RockFoot,FMath::Min(RockFoot+915.f,East),X);
    const float NorthBlend=Ease(North,-4870.f,Y);
    const float SouthBlend=1.f-Ease(-1520.f,-1265.f,Y);
    const float Plain=WestBlend*EastBlend*NorthBlend*SouthBlend;
    const float Junction=FMath::SmoothStep(-2110.f,-1550.f,X)*SouthBlend*
        FMath::SmoothStep(.015f,.58f,MainStreet(X,Y));
    return FMath::Max(Plain,Junction);
}

inline float Paint(float X,float Y) {
    if(Y>0.f) {
        if(X<-5480.f||X>LowerClearingEnd||Y<1050.f||Y>4220.f)return 0.f;
        const FVector2f Point(X,Y);
        const float Surface=FMath::Max3(SouthStreet(Point),Driveways(Point),SouthParking(Point));
        return PlainChannel*SouthClearing(X,Y)+(1.f-PlainChannel)*Surface;
    }
    if(!InBounds(X,Y))return 0.f;
    const float CrossStreet=StreetProfile(X+4050.f,302.f)*
        FMath::SmoothStep(-4295.f,-4050.f,Y)*(1.f-FMath::SmoothStep(-2735.f,-2530.f,Y));
    const float BackStreet=StreetProfile(Y-BackCenter(X),324.f)*FMath::SmoothStep(West,West+930.f,X)*
        (1.f-FMath::SmoothStep(-4160.f,-3930.f,X));
    const FVector2f Point(X,Y);
    float Surface=FMath::Max(FMath::Max3(MainStreet(X,Y),CrossStreet,BackStreet),RidgeLane(Point));
    Surface=FMath::Max(Surface,Driveways(Point));
    for(const FParkingLot& Lot:ParkingLots) Surface=FMath::Max(Surface,LotProfile(X,Y,Lot));
    return PlainChannel*Clearing(X,Y)+(1.f-PlainChannel)*Surface;
}

inline float Grade(float X,float Y) {
    return -57.f-.0055f*(Y+1500.f)+.0011f*(X+2100.f);
}

UMaterialInstanceDynamic* MakeSurface(UObject* Outer,UMaterialInstanceDynamic* Ground,
    const TCHAR* Asset,float SnowLine,float SnowAmount);
void Create(ASiegeGameMode& World, UMaterialInstanceDynamic* Ground,
    TFunctionRef<float(float,float)> Height);
}
