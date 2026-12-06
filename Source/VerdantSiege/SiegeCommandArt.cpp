#include "SiegeWorld.h"
#include "SiegeHUDStyle.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"
#include "GeomTools.h"
#include "RenderUtils.h"
#include "TextureResource.h"

namespace {
void DownsampleCommandIcon(TArray<FColor>& Pixels,int32 Size) {
    const int32 Half=Size/2;
    for(int32 Y=0;Y<Half;++Y)for(int32 X=0;X<Half;++X) {
        const int32 Source=2*(Y*Size+X);
        const int32 Alpha=Pixels[Source].A+Pixels[Source+1].A+Pixels[Source+Size].A+Pixels[Source+Size+1].A;
        Pixels[Y*Half+X]=FColor(255,255,255,uint8((Alpha+2)/4));
    }
    Pixels.SetNum(Half*Half,EAllowShrinking::No);
}

UTexture2D* MakeHUDIcon(TFunctionRef<double(FVector2D)> DistanceToInk) {
    // Retain 36, 72 and 144 px as filtered levels of the vector master.
    constexpr int32 BaseSize=36,MasterSize=BaseSize*4,Raster=MasterSize*2;
    constexpr double Feather=16./Raster;
    TArray<FColor> Pixels;
    Pixels.SetNumUninitialized(Raster*Raster);
    for(int32 Y=0;Y<Raster;++Y)for(int32 X=0;X<Raster;++X) {
        const FVector2D Point((X+.5)*32./Raster,(Y+.5)*32./Raster);
        const double Coverage=1.-FMath::SmoothStep(-Feather,Feather,DistanceToInk(Point));
        Pixels[Y*Raster+X]=FColor(255,255,255,uint8(FMath::RoundToInt(255.*Coverage)));
    }
    DownsampleCommandIcon(Pixels,Raster);
    UTexture2D* Texture=UTexture2D::CreateTransient(MasterSize,MasterSize,PF_B8G8R8A8,NAME_None,
        TConstArrayView64<uint8>(reinterpret_cast<const uint8*>(Pixels.GetData()),Pixels.Num()*sizeof(FColor)));
    if(Texture) {
        for(int32 Size=MasterSize;Size>BaseSize;Size/=2) {
            DownsampleCommandIcon(Pixels,Size);
            const int32 Half=Size/2;
            FTexture2DMipMap* Mip=new FTexture2DMipMap(Half,Half,1);
            Texture->GetPlatformData()->Mips.Add(Mip);
            const int64 Bytes=Pixels.Num()*sizeof(FColor);
            Mip->BulkData.Lock(LOCK_READ_WRITE);
            FMemory::Memcpy(Mip->BulkData.Realloc(Bytes),Pixels.GetData(),Bytes);
            Mip->BulkData.Unlock();
        }
        Texture->SRGB=false;
        Texture->Filter=TF_Trilinear;
        Texture->LODGroup=TEXTUREGROUP_UI;
        Texture->NeverStream=true;
        Texture->UpdateResource();
    }
    return Texture;
}

UTexture2D* MakeCommandIcon(bool Sell) {
    static const FVector2D DollarCurve[]={
        {22,8.8},{20.1,7.3},{17.5,6.6},{14.3,6.7},{11.6,7.7},{10.1,9.6},{10.1,11.7},
        {11.5,13.4},{14.1,14.5},{18.3,15.6},{20.9,16.9},{22.1,18.7},{22,20.9},
        {20.5,22.9},{17.9,24.1},{14.8,24.4},{11.9,23.6},{9.5,21.8}
    };
    static const FVector2D DollarBar[]={{15.9,3.8},{15.9,27.5}};
    static const FVector2D Wrench[]={
        {-4.5,-9.6},{-4.2,-12.3},{-2,-13.85},{-1.74,-9.9},{0,-8.7},{1.74,-9.9},{2,-13.85},
        {4.2,-12.3},{4.5,-9.6},{3.9,-7.6},{2.1,-5.6},{1.35,-4.1},{1.58,11.8},{.75,13.2},
        {-.75,13.2},{-1.58,11.8},{-1.35,-4.1},{-2.1,-5.6},{-3.9,-7.6}
    };
    TArray<FVector2D,TInlineAllocator<UE_ARRAY_COUNT(Wrench)>> AngledWrench;
    for(const FVector2D& Point:Wrench)AngledWrench.Add(Point.GetRotated(-43.)+FVector2D(16,16));

    const auto Distance=[](const FVector2D& Point,TConstArrayView<FVector2D> Path,bool Filled=false) {
        double Closest=UE_DOUBLE_BIG_NUMBER;
        bool Inside=false;
        const int32 EdgeCount=Filled?Path.Num():Path.Num()-1;
        for(int32 I=0;I<EdgeCount;++I) {
            const FVector2D Start=Path[I],End=Path[(I+1)%Path.Num()],Segment=End-Start;
            const double T=FMath::Clamp(FVector2D::DotProduct(Point-Start,Segment)/Segment.SizeSquared(),0.,1.);
            Closest=FMath::Min(Closest,FVector2D::DistSquared(Point,Start+Segment*T));
            if(Filled&&((Start.Y>Point.Y)!=(End.Y>Point.Y))&&
                Point.X<Start.X+(Point.Y-Start.Y)*Segment.X/Segment.Y)Inside=!Inside;
        }
        return (Inside?-1.:1.)*FMath::Sqrt(Closest);
    };

    const FVector2D CoinCenter(16,16);
    return MakeHUDIcon([&](FVector2D Point) {
        if(Sell) {
            const FVector2D Glyph=(Point-CoinCenter)/.66+FVector2D(15.8,15.65);
            const double Dollar=.66*FMath::Min(Distance(Glyph,DollarCurve)-1.11,Distance(Glyph,DollarBar)-.84);
            const double Coin=FMath::Abs(FVector2D::Distance(Point,CoinCenter)-11.1)-.72;
            return FMath::Min(Dollar,Coin);
        }
        return Distance(Point,MakeArrayView(AngledWrench),true);
    });
}

UTexture2D* MakeAbilityPlus() {
    return MakeHUDIcon([](FVector2D Point) {
        Point-=FVector2D(16,16);
        const FVector2D P(FMath::Abs(Point.X),FMath::Abs(Point.Y));
        constexpr double Arm=10.5;
        const double Bar=FMath::Min(FVector2D(FMath::Max(P.X-Arm,0.),P.Y).Size(),
            FVector2D(P.X,FMath::Max(P.Y-Arm,0.)).Size());
        return Bar-1.3;
    });
}
struct FCommandFace {
    FVector A,B,C,Normal;
    FIntVector Neighbors=FIntVector(-1);
};

struct FCommandModel {
    TArray<FCommandFace> Faces;

    FCommandModel(const TArray<FVector2D>& Outline,const TArray<FVector2D>& Hole={},double Depth=2.8,double Bevel=.65) {
        TArray<TArray<FVector2D>> Loops;
        FGeomTools2D::CorrectPolygonWinding(Loops.AddDefaulted_GetRef(),Outline,false);
        if(!Hole.IsEmpty())FGeomTools2D::CorrectPolygonWinding(Loops.AddDefaulted_GetRef(),Hole,true);

        TArray<TArray<FVector2D>> Faces2D;
        const double Shoulder=Depth-Bevel;
        for(const auto& Loop:Loops) {
            auto& Inset=Faces2D.AddDefaulted_GetRef();
            for(int32 I=0;I<Loop.Num();++I) {
                const FVector2D Point=Loop[I];
                const FVector2D Before=(Point-Loop[(I+Loop.Num()-1)%Loop.Num()]).GetSafeNormal();
                const FVector2D After=(Loop[(I+1)%Loop.Num()]-Point).GetSafeNormal();
                const FVector2D Inward(-Before.Y-After.Y,Before.X+After.X);
                Inset.Add(Point+Inward*(Bevel/FMath::Max(.6,1.+FVector2D::DotProduct(Before,After))));
            }
            for(int32 A=0;A<Loop.Num();++A) {
                const int32 B=(A+1)%Loop.Num();
                Quad(FVector(Loop[A],-Shoulder),FVector(Loop[B],-Shoulder),FVector(Loop[B],Shoulder),FVector(Loop[A],Shoulder));
                Quad(FVector(Loop[A],Shoulder),FVector(Loop[B],Shoulder),FVector(Inset[B],Depth),FVector(Inset[A],Depth));
                Quad(FVector(Inset[A],-Depth),FVector(Inset[B],-Depth),FVector(Loop[B],-Shoulder),FVector(Loop[A],-Shoulder));
            }
        }
        if(Faces2D.Num()>1)Faces2D=FGeomTools2D::ReducePolygons(Faces2D,{false,true});
        for(const auto& Face:Faces2D) {
            TArray<FVector2D> Triangles;
            if(!ensure(FGeomTools2D::TriangulatePoly(Triangles,Face)))continue;
            for(int32 I=0;I<Triangles.Num();I+=3) {
                const auto& A=Triangles[I];const auto& B=Triangles[I+1];const auto& C=Triangles[I+2];
                Triangle(FVector(A,Depth),FVector(B,Depth),FVector(C,Depth));
                Triangle(FVector(C,-Depth),FVector(B,-Depth),FVector(A,-Depth));
            }
        }
        LinkFaces();
    }

    void Triangle(const FVector& A,const FVector& B,const FVector& C) {
        const FVector Normal=FVector::CrossProduct(B-A,C-A).GetSafeNormal();
        if(!Normal.IsNearlyZero())Faces.Add({A,B,C,Normal});
    }

    void Quad(const FVector& A,const FVector& B,const FVector& C,const FVector& D) {
        Triangle(A,B,C);
        Triangle(A,C,D);
    }

    void LinkFaces() {
        TMap<FVector,int32> Vertices;
        TMap<FIntPoint,FIntPoint> Edges;
        for(int32 Index=0;Index<Faces.Num();++Index) {
            FCommandFace& Face=Faces[Index];
            const int32 Corners[]={Vertices.FindOrAdd(Face.A,Vertices.Num()),
                Vertices.FindOrAdd(Face.B,Vertices.Num()),Vertices.FindOrAdd(Face.C,Vertices.Num())};
            for(int32 I=0;I<3;++I) {
                const int32 A=Corners[I],B=Corners[(I+1)%3];
                const FIntPoint Edge(FMath::Min(A,B),FMath::Max(A,B));
                if(const FIntPoint* Match=Edges.Find(Edge)) {
                    Face.Neighbors[I]=Match->X;
                    Faces[Match->X].Neighbors[Match->Y]=Index;
                } else Edges.Add(Edge,FIntPoint(Index,I));
            }
        }
    }
};

const FCommandModel& CommandModel(ESiegeTowerCommand Command) {
    static const FCommandModel Dollar({
        {-1.4,-16},{1.4,-16},{1.4,-12.4},{4.3,-11.8},{6.7,-10.5},{8.1,-8.7},{5.5,-6.7},
        {4.2,-8},{2.3,-9},{.2,-9.3},{-2.4,-9},{-4.3,-8},{-4.9,-6.5},{-4.5,-5.2},
        {-2.9,-4.1},{1.8,-2.6},{5.2,-1.1},{7.3,.7},{8.2,3.1},{7.9,5.8},{6.4,8.1},
        {4.3,9.7},{1.4,10.6},{1.4,15.2},{-1.4,15.2},{-1.4,10.8},{-4.2,10.3},{-6.7,9},
        {-8.8,6.8},{-6,4.8},{-4.5,6.4},{-2.4,7.4},{0,7.7},{2.6,7.2},{4.4,6},{5,4.4},
        {4.6,2.9},{3.05,1.7},{-2.4,-.2},{-5.5,-1.6},{-7.4,-3.45},{-8.15,-5.8},{-7.9,-8.2},
        {-6.4,-10.25},{-4.2,-11.65},{-1.4,-12.45}
    },{},1.62,.48);
    static const FCommandModel Wrench({
        {-4.9,-13.4},{-3.7,-15.15},{-2.4,-15.9},{-2.28,-11.5},{-1.35,-10.2},{1.35,-10.2},
        {2.28,-11.5},{2.4,-15.9},{3.7,-15.15},{4.9,-13.4},{5.35,-11},{4.85,-8.8},{3.7,-7},
        {2.1,-5.65},{1.4,-4.1},{1.27,6.1},{1.85,7.3},{3.2,8.5},{4.05,10.25},{4.2,12.1},
        {3.45,13.9},{2,15.35},{0,16},{-2,15.35},{-3.45,13.9},{-4.2,12.1},{-4.05,10.25},
        {-3.2,8.5},{-1.85,7.3},{-1.27,6.1},{-1.4,-4.1},{-2.1,-5.65},{-3.7,-7},{-4.85,-8.8},{-5.35,-11}
    },{{0,9.1},{2.1,10.25},{2.1,12.65},{0,13.8},{-2.1,12.65},{-2.1,10.25}},1.28,.34);
    return Command==ESiegeTowerCommand::Sell?Dollar:Wrench;
}

struct FVisibleCommandFace {
    FVector A,B,C,Normal;
    double Depth;
    int32 Index;
};

void DrawCommandModel(UCanvas& Canvas,ESiegeTowerCommand Command,const FVector2D& Center,float Size,
                      const FQuat& Pose) {
    const bool Sell=Command==ESiegeTowerCommand::Sell;
    const FLinearColor Metal=Sell?FLinearColor(.88f,.51f,.13f):FLinearColor(.42f,.55f,.66f);
    const FLinearColor Reflection=Sell?FLinearColor(1.f,.89f,.56f):FLinearColor(.78f,.90f,1.f);
    const FVector Light=FVector(-.52,-.64,.91).GetSafeNormal();
    const FVector Halfway=(Light+FVector::ZAxisVector).GetSafeNormal();
    const FVector Bounce=FVector(.72,.4,.41).GetSafeNormal();
    const auto Shade=[&](const FVector& P,const FVector& N) {
        const float Diffuse=FMath::Max(0.,FVector::DotProduct(Light,N));
        const float Rim=FMath::Max(0.,FVector::DotProduct(Bounce,N));
        const float Shine=FMath::Pow(FMath::Max(0.,FVector::DotProduct(Halfway,N)),18.);
        const float Strip=FMath::Exp(-FMath::Square((P.Y+P.X*.48+3.)/5.));
        return (Metal*(.24f+.57f*Diffuse+.22f*Rim)+Reflection*(.28f*Shine+.18f*Strip*Diffuse)).CopyWithNewOpacity(1.f);
    };
    TArray<FVisibleCommandFace,TInlineAllocator<192>> Visible;
    const auto& Faces=CommandModel(Command).Faces;
    TArray<uint8,TInlineAllocator<256>> Facing;
    Facing.Init(0,Faces.Num());
    for(int32 Index=0;Index<Faces.Num();++Index) {
        const FCommandFace& Face=Faces[Index];
        const FVector Normal=Pose.RotateVector(Face.Normal);
        if(Normal.Z<=.001)continue;
        Facing[Index]=1;
        const FVector A=Pose.RotateVector(Face.A),B=Pose.RotateVector(Face.B),C=Pose.RotateVector(Face.C);
        Visible.Add({A,B,C,Normal,(A.Z+B.Z+C.Z)/3.,Index});
    }
    Visible.Sort([](const FVisibleCommandFace& A,const FVisibleCommandFace& B){return A.Depth<B.Depth;});

    const double Unit=Size/32.;
    const auto Project=[&](const FVector& Point){return Center+FVector2D(Point.X,Point.Y)*Unit;};
    FCanvasTriangleItem Item(FCanvasUVTri{},GWhiteTexture);
    Item.BlendMode=SE_BLEND_Translucent;
    Item.TriangleList.Reset(Visible.Num()*3);
    const auto Add=[&](FVector2D A,FVector2D B,FVector2D C,FLinearColor ColorA,FLinearColor ColorB,FLinearColor ColorC) {
        FCanvasUVTri& Triangle=Item.TriangleList.AddDefaulted_GetRef();
        Triangle.V0_Pos=A;Triangle.V1_Pos=B;Triangle.V2_Pos=C;
        Triangle.V0_Color=ColorA;Triangle.V1_Color=ColorB;Triangle.V2_Color=ColorC;
    };
    const FVector2D Offset(Size*.018,Size*.033);
    const FLinearColor Shadow(.008f,.010f,.012f,.61f);
    for(const auto& Face:Visible)
        Add(Project(Face.A)+Offset,Project(Face.B)+Offset,Project(Face.C)+Offset,Shadow,Shadow,Shadow);
    // Feather only the projected silhouette. Shared edges between visible faces stay opaque.
    for(const auto& Face:Visible) {
        const auto& Neighbors=Faces[Face.Index].Neighbors;
        const FVector Corners[]={Face.A,Face.B,Face.C};
        for(int32 I=0;I<3;++I) {
            if(Neighbors[I]>=0&&Facing[Neighbors[I]])continue;
            const FVector& From=Corners[I];const FVector& To=Corners[(I+1)%3];
            const FVector2D A=Project(From),B=Project(To),Delta=B-A;
            const FVector2D Fringe=FVector2D(Delta.Y,-Delta.X).GetSafeNormal()*.85;
            if(Fringe.IsNearlyZero())continue;
            FLinearColor ColorA=Shade(From,Face.Normal),ColorB=Shade(To,Face.Normal);
            ColorA.A*=.56f;ColorB.A*=.56f;
            const FLinearColor FadeA=ColorA.CopyWithNewOpacity(0.f),FadeB=ColorB.CopyWithNewOpacity(0.f);
            Add(A,B,B+Fringe,ColorA,ColorB,FadeB);
            Add(A,B+Fringe,A+Fringe,ColorA,FadeB,FadeA);
        }
    }
    for(const auto& Face:Visible)
        Add(Project(Face.A),Project(Face.B),Project(Face.C),Shade(Face.A,Face.Normal),Shade(Face.B,Face.Normal),Shade(Face.C,Face.Normal));
    Canvas.DrawItem(Item);
}
}

void ASiegeHUD::CommandIcon(ESiegeTowerCommand Command,const FVector2D& Center,float Size,FLinearColor Ink) {
    const bool Sell=Command==ESiegeTowerCommand::Sell;
    auto& Texture=Sell?SellIconTexture:RepairIconTexture;
    if(!Texture)Texture=MakeCommandIcon(Sell);
    if(Texture)DrawTexture(Texture,(Center.X-Size*.5f)*Scale,(Center.Y-Size*.5f)*Scale,Size*Scale,Size*Scale,
        0,0,1,1,Ink,BLEND_Translucent);
}

void ASiegeHUD::AbilityPlus(const FVector2D& Center,float Size,FLinearColor Ink) {
    if(!AbilityPlusTexture)AbilityPlusTexture=MakeAbilityPlus();
    if(AbilityPlusTexture)DrawTexture(AbilityPlusTexture,(Center.X-Size*.5f)*Scale,(Center.Y-Size*.5f)*Scale,
        Size*Scale,Size*Scale,0,0,1,1,Ink,BLEND_Translucent);
}

void ASiegeHUD::TowerCommandCursor(int32 HoverPad) {
    using namespace SiegeHUDStyle;
    const ESiegeTowerCommand Command=Game->GetTowerCommand();
    const bool Sell=Command==ESiegeTowerCommand::Sell;
    const bool OverTower=Game->Pads.IsValidIndex(HoverPad)&&Game->Pads[HoverPad].Kind>=0;
    const float H=Canvas->ClipY/Scale;
    const bool MoveLeft=Mouse.X>1540.f;
    const bool MoveDown=Mouse.Y<55.f;
    const FVector2D Center=Mouse+FVector2D(MoveLeft?-29:29,MoveDown?29:-28);
    const double Seconds=GetWorld()->GetRealTimeSeconds()-Game->GetTowerCommandStart();
    const double Phase=Seconds*(Sell?2.9:3.5);
    const double Roll=Sell?.05*FMath::Sin(Phase):.71+.11*FMath::Sin(Phase);
    const double Turn=(Sell?.93:1.07)*FMath::Sin(Phase-.36);
    const double Pitch=-.18+.11*FMath::Sin(Phase+.2);
    const FQuat Pose=FQuat(FVector::ZAxisVector,Roll)*FQuat(FVector::XAxisVector,Pitch)*FQuat(FVector::YAxisVector,Turn);
    DrawCommandModel(*Canvas,Command,Center*Scale,(Sell?42.f:47.f)*Scale,Pose);

    // A fixed pointer marks the click location throughout both animations.
    const FVector2D Tip=Mouse*Scale;
    FCanvasTriangleItem Border(Tip,Tip+FVector2D(1,13)*Scale,Tip+FVector2D(11,8)*Scale,GWhiteTexture);
    Border.SetColor(GlassDark);
    Canvas->DrawItem(Border);
    FCanvasTriangleItem Pointer(Tip,Tip+FVector2D(2,10)*Scale,Tip+FVector2D(8,7)*Scale,GWhiteTexture);
    Pointer.SetColor(OverTower?Gold:Ivory);
    Canvas->DrawItem(Pointer);
    if(!OverTower)return;

    const FSiegePad& Tower=Game->Pads[HoverPad];
    FString Label;
    FLinearColor Color=Ivory;
    if(Sell) {
        Label=FString::Printf(TEXT("Продать за $%d"),Game->SaleRefund(Tower));
        Color=Gold;
    } else if(Tower.Repairing) {
        Label=TEXT("Башня ремонтируется");
    } else if(Tower.Health>=FSiegePad::MaxHealth) {
        Label=TEXT("Ремонт не требуется");
    } else {
        const int32 Cost=Game->RepairCost(Tower);
        if(!Game->CanAfford(Cost))Color=Danger;
        Label=FString::Printf(TEXT("Ремонт $%d · %.1f с"),Cost,FMath::Max(.1f,Game->RepairSeconds(Tower)));
    }
    constexpr float Width=198.f;
    const float X=FMath::Clamp(float(Mouse.X)+(MoveLeft?-Width-15.f:15.f),5.f,1595.f-Width);
    const float Y=FMath::Clamp(float(Mouse.Y)+(MoveDown?-30.f:17.f),5.f,H-29.f);
    Frame(X,Y,Width,24,Color,.97f);
    Text(Label,X+9,Y+4,12,Color);
}
