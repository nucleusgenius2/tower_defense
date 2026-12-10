#include "SiegeWorld.h"
#include "SiegeHUDStyle.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "CanvasItem.h"
#include "Engine/Texture2D.h"
#include "RenderUtils.h"
#include "SceneView.h"
#include "Styling/CoreStyle.h"
#include "Engine/Font.h"

using namespace SiegeHUDStyle;

namespace {
const FLinearColor CommandGreen(.39f,1.f,.48f,1);
const FLinearColor RankGold(1,.73f,.12f),RankHighlight(1,.93f,.52f),RankOutline(.09f,.055f,.012f,.9f);
constexpr float ResourceX=18,ResourceY=16,ResourceW=268,ResourceH=82;
constexpr float WavesY=16,WavesH=62;

FString ScatterLabel(float Radius) {
    return TEXT("   ·   Разброс до ")+FString::SanitizeFloat(Radius,0).Replace(TEXT("."),TEXT(","));
}

const FLinearColor& DamageInk(float Multiplier) {
    static const FLinearColor ReducedDamage(FColor(166,166,166));
    return Multiplier<1.f?ReducedDamage:Multiplier>1.f?Danger:Gold;
}

constexpr int32 ArmorIconOffset=int32(ESiegeDamageType::Count);

struct FArmorLabel {
    const TCHAR* Label;
    FLinearColor Ink;
};

const TCHAR* DamageLabel(ESiegeDamageType Type) {
    static constexpr const TCHAR* Labels[]={
        TEXT("Лёгкий"),TEXT("Средний"),TEXT("Мощный"),TEXT("Электрический")
    };
    static_assert(UE_ARRAY_COUNT(Labels)==int32(ESiegeDamageType::Count));
    return Labels[int32(Type)];
}

const FArmorLabel& ArmorLabel(ESiegeArmorType Type) {
    static const FArmorLabel Labels[]={
        {TEXT("Пехотная броня"),Ready},
        {TEXT("Тяжёлая броня"),Ivory},
        {TEXT("Экспериментальная броня"),FLinearColor(.77f,.53f,1.f)},
        {TEXT("Защитное поле"),Teal}
    };
    static_assert(UE_ARRAY_COUNT(Labels)==int32(ESiegeArmorType::Count));
    return Labels[int32(Type)];
}

void DrawPlate(UCanvas& Canvas,FVector2D Origin,FVector2D Size,float Cut,float Scale,
               FLinearColor Top,FLinearColor Bottom,FLinearColor Edge,
               FLinearColor SideLight=FLinearColor::Transparent,float LightDirection=0.f) {
    const double W=Size.X,H=Size.Y;
    const float TopLeft=Origin.X>0.f?Cut:0.f;
    const bool AtBottom=(Origin.Y+H)*Scale>=Canvas.ClipY-.5;
    const float BottomRight=AtBottom?0.f:Cut;
    const float BottomLeft=AtBottom?0.f:TopLeft;
    const FVector2D Points[]={{TopLeft,0},{W-Cut,0},{W,Cut},{W,H-BottomRight},
                              {W-BottomRight,H},{BottomLeft,H},{0,H-BottomLeft},{0,TopLeft}};
    const FVector2D Center=(Origin+Size*.5)*Scale;
    const auto Shade=[&](float X,float Y) {
        return FMath::Lerp(Top,Bottom,Y)+SideLight*(.5f+(X-.5f)*LightDirection);
    };
    const FLinearColor Mid=Shade(.5f,.64f);
    FCanvasTriangleItem Plate(FCanvasUVTri{},GWhiteTexture);
    Plate.BlendMode=SE_BLEND_Translucent;
    Plate.TriangleList.Reset(UE_ARRAY_COUNT(Points));
    for(int32 I=0;I<UE_ARRAY_COUNT(Points);++I) {
        const FVector2D A=Points[I],B=Points[(I+1)%UE_ARRAY_COUNT(Points)];
        FCanvasUVTri& Face=Plate.TriangleList.AddDefaulted_GetRef();
        Face.V0_Pos=Center;
        Face.V1_Pos=(Origin+A)*Scale;
        Face.V2_Pos=(Origin+B)*Scale;
        Face.V0_Color=Mid;
        Face.V1_Color=Shade(float(A.X/W),float(A.Y/H));
        Face.V2_Color=Shade(float(B.X/W),float(B.Y/H));
    }
    Canvas.DrawItem(Plate);
    for(int32 I=0;I<UE_ARRAY_COUNT(Points);++I) {
        const FVector2D A=(Origin+Points[I])*Scale,B=(Origin+Points[(I+1)%UE_ARRAY_COUNT(Points)])*Scale;
        if(A==B)continue;
        FCanvasLineItem Line(A,B);
        Line.LineThickness=FMath::Max(1.f,Scale);
        Line.SetColor(I==0||I==1||I==7?Edge:Edge*.72f);
        Canvas.DrawItem(Line);
    }
}

struct FPadMarkerStyle {
    FLinearColor Glow,Core;
    float HalfWidth,Opacity;
    float HaloOpacity=.24f;
    float OutlineStrength=0.f;
};

void AddPadMarkerStroke(TArray<FCanvasUVTri>& Triangles,TConstArrayView<FVector2D> Points,
                        float Scale,const FPadMarkerStyle& Style) {
    // The translucent outer bands feather the stroke in screen space, including its end caps.
    constexpr float CoreEdge=.22f,OutlineEdge=.38f,HaloEdge=.52f;
    constexpr float SoftOffsets[]={-1.f,-HaloEdge,-CoreEdge,CoreEdge,HaloEdge,1.f};
    constexpr float OutlinedOffsets[]={-1.f,-HaloEdge,-OutlineEdge,-CoreEdge,CoreEdge,OutlineEdge,HaloEdge,1.f};
    const FLinearColor Fade=Style.Glow.CopyWithNewOpacity(0.f),Halo=Style.Glow.CopyWithNewOpacity(Style.HaloOpacity);
    const FLinearColor SoftEdge=FMath::Lerp(Style.Core,Halo,(OutlineEdge-CoreEdge)/(HaloEdge-CoreEdge));
    const FLinearColor Outline=FMath::Lerp(SoftEdge,FLinearColor(.008f,.025f,.013f,.9f),Style.OutlineStrength);
    const FLinearColor SoftColors[]={Fade,Halo,Style.Core,Style.Core,Halo,Fade};
    const FLinearColor OutlinedColors[]={Fade,Halo,Outline,Style.Core,Style.Core,Outline,Halo,Fade};
    const bool bOutlined=Style.OutlineStrength>0.f;
    const TConstArrayView<float> Offsets=bOutlined?MakeArrayView(OutlinedOffsets):MakeArrayView(SoftOffsets);
    const TConstArrayView<FLinearColor> Colors=bOutlined?MakeArrayView(OutlinedColors):MakeArrayView(SoftColors);
    const int32 BandCount=Offsets.Num();
    const float Width=Style.HalfWidth*Scale;
    TArray<FVector2D,TInlineAllocator<8>> Path(Points.GetData(),Points.Num());
    const FVector2D Start=FMath::Lerp(Points[0],Points[1],.26);
    const FVector2D End=FMath::Lerp(Points.Last(),Points[Points.Num()-2],.26);
    Path.Insert(Start,1);
    Path.Insert(End,Path.Num()-1);

    FVector2D PreviousRow[UE_ARRAY_COUNT(OutlinedOffsets)];
    float PreviousOpacity=0.f;
    const auto AddTriangle=[&](FVector2D A,FVector2D B,FVector2D C,FLinearColor ColorA,FLinearColor ColorB,FLinearColor ColorC) {
        FCanvasUVTri& Triangle=Triangles.AddDefaulted_GetRef();
        Triangle.V0_Pos=A;Triangle.V1_Pos=B;Triangle.V2_Pos=C;
        Triangle.V0_Color=ColorA;Triangle.V1_Color=ColorB;Triangle.V2_Color=ColorC;
    };
    const int32 Last=Path.Num()-1;
    for(int32 I=0;I<=Last;++I) {
        const int32 Incoming=FMath::Max(0,I-1),Outgoing=FMath::Min(I,Last-1);
        const FVector2D Before=(Path[Incoming+1]-Path[Incoming]).GetSafeNormal();
        const FVector2D After=(Path[Outgoing+1]-Path[Outgoing]).GetSafeNormal();
        const FVector2D Miter=FVector2D(-Before.Y-After.Y,Before.X+After.X)
            /FMath::Max(.75,1.+FVector2D::DotProduct(Before,After));
        const float RowOpacity=(I==0||I==Last)?0.f:Style.Opacity;
        FVector2D Row[UE_ARRAY_COUNT(OutlinedOffsets)];
        for(int32 Band=0;Band<BandCount;++Band)Row[Band]=Path[I]+Miter*(Width*Offsets[Band]);
        if(I>0) {
            for(int32 Band=1;Band<BandCount;++Band) {
                const FLinearColor Left=Colors[Band-1],Right=Colors[Band];
                const FLinearColor A=Left.CopyWithNewOpacity(Left.A*PreviousOpacity);
                const FLinearColor B=Right.CopyWithNewOpacity(Right.A*PreviousOpacity);
                const FLinearColor C=Right.CopyWithNewOpacity(Right.A*RowOpacity);
                const FLinearColor D=Left.CopyWithNewOpacity(Left.A*RowOpacity);
                AddTriangle(PreviousRow[Band-1],PreviousRow[Band],Row[Band],A,B,C);
                AddTriangle(PreviousRow[Band-1],Row[Band],Row[Band-1],A,C,D);
            }
        }
        for(int32 Band=0;Band<BandCount;++Band)PreviousRow[Band]=Row[Band];
        PreviousOpacity=RowOpacity;
    }
}

void DrawPadMarker(UCanvas& Canvas,const APlayerController& Controller,const FVector& Position,
                   float Scale,TConstArrayView<FVector2D> Outline,const FPadMarkerStyle& Style,
                   TConstArrayView<FVector2D> Accent={}) {
    FCanvasTriangleItem Marker(FCanvasUVTri{},GWhiteTexture);
    Marker.TriangleList.Reset();
    const int32 OutlineTriangles=(Style.OutlineStrength>0.f?56:40)*(Outline.Num()+1);
    Marker.TriangleList.Reserve(OutlineTriangles+(Accent.IsEmpty()?0:120));
    Marker.BlendMode=SE_BLEND_Translucent;
    const FVector2D Directions[]={{1,0},{0,1},{-1,0},{0,-1}};
    for(const FVector2D& Axis:Directions) {
        const FVector2D Perpendicular(-Axis.Y,Axis.X);
        const auto AddStroke=[&](TConstArrayView<FVector2D> Points,const FPadMarkerStyle& Stroke) {
            TArray<FVector2D,TInlineAllocator<6>> Screen;
            for(const FVector2D& Point:Points) {
                const FVector2D Offset=Axis*Point.X+Perpendicular*Point.Y;
                if(!Controller.ProjectWorldLocationToScreen(Position+FVector(Offset.X,Offset.Y,18),Screen.AddDefaulted_GetRef()))
                    return;
            }
            AddPadMarkerStroke(Marker.TriangleList,Screen,Scale,Stroke);
        };
        AddStroke(Outline,Style);
        if(!Accent.IsEmpty())AddStroke(Accent,{Style.Glow,Style.Core,2.8f,.72f});
    }
    if(!Marker.TriangleList.IsEmpty())Canvas.DrawItem(Marker);
}

void DrawTowerMarker(UCanvas& Canvas,const APlayerController& Controller,const FVector& Position,
                     float Scale,bool bSelected) {
    // The angled wings flare out beyond the painted corners.
    const FVector2D Wing[]={{46,111},{75,111},{105,126},{126,105},{111,75},{111,46}};
    const FVector2D Accent[]={{115,134},{134,115}};
    const FPadMarkerStyle Style={{.06f,.59f,1.f},{.55f,.90f,1.f},bSelected?4.8f:3.8f,bSelected?1.f:.72f};
    DrawPadMarker(Canvas,Controller,Position,Scale,Wing,Style,bSelected?TConstArrayView<FVector2D>(Accent):TConstArrayView<FVector2D>());
}

void DrawPlacementMarker(UCanvas& Canvas,const APlayerController& Controller,const FVector& Position,
                         float Scale,bool bHovered,bool bValid) {
    // The straight sides have an inward notch to mark the center of the build site.
    const FVector2D Rail[]={{-66,115},{-22,115},{0,101},{22,115},{66,115}};
    // The dark edge keeps the bright green legible on both grass and sunlit stone.
    constexpr FPadMarkerStyle Available={{.08f,.79f,.28f},{.60f,.98f,.48f},3.8f,.61f,.32f,.52f};
    constexpr FPadMarkerStyle Valid={{.17f,1.f,.27f},{.86f,1.f,.65f},6.8f,1.f,.54f,.68f};
    constexpr FPadMarkerStyle Blocked={{1.f,.16f,.07f},{1.f,.62f,.44f},4.8f,.98f};
    DrawPadMarker(Canvas,Controller,Position,Scale,Rail,bHovered?(bValid?Valid:Blocked):Available);
}

template <int32 PointCount, int32 RingCount>
void DrawFeatheredPolygon(UCanvas& Canvas, const FVector2D& Center, const FVector2D (&Points)[PointCount],
                          const float (&Distances)[RingCount], const FLinearColor (&Colors)[RingCount], FLinearColor CenterColor,
                          bool bRadial=false) {
    FVector2D Normals[PointCount];
    for(int32 I=0;I<PointCount;++I) {
        const FVector2D Edge=(Points[(I+1)%PointCount]-Points[I]).GetSafeNormal();
        Normals[I]=FVector2D(Edge.Y,-Edge.X);
    }
    FVector2D Rings[RingCount][PointCount];
    for(int32 I=0;I<PointCount;++I) {
        const FVector2D& Previous=Normals[(I+PointCount-1)%PointCount];
        const FVector2D& Next=Normals[I];
        const FVector2D Direction=bRadial?Points[I].GetSafeNormal():(Previous+Next)/(1+FVector2D::DotProduct(Previous,Next));
        for(int32 Ring=0;Ring<RingCount;++Ring)
            Rings[Ring][I]=Center+Points[I]+Direction*Distances[Ring];
    }

    FCanvasTriangleItem Polygon(FCanvasUVTri{},GWhiteTexture);
    Polygon.TriangleList.Reset();
    Polygon.TriangleList.Reserve(PointCount*(2*RingCount-1));
    const auto AddTriangle=[&](const FVector2D& A,const FVector2D& B,const FVector2D& C,
                               const FLinearColor& ColorA,const FLinearColor& ColorB,const FLinearColor& ColorC) {
        FCanvasUVTri& Triangle=Polygon.TriangleList.AddDefaulted_GetRef();
        Triangle.V0_Pos=A;Triangle.V1_Pos=B;Triangle.V2_Pos=C;
        Triangle.V0_Color=ColorA;Triangle.V1_Color=ColorB;Triangle.V2_Color=ColorC;
    };
    const bool bFillCenter=CenterColor.A>0||Colors[0].A>0;
    for(int32 I=0;I<PointCount;++I) {
        const int32 Next=(I+1)%PointCount;
        if(bFillCenter)AddTriangle(Center,Rings[0][I],Rings[0][Next],CenterColor,Colors[0],Colors[0]);
        for(int32 Ring=0;Ring<RingCount-1;++Ring) {
            const auto& Inner=Rings[Ring];
            const auto& Outer=Rings[Ring+1];
            AddTriangle(Inner[I],Outer[I],Outer[Next],Colors[Ring],Colors[Ring+1],Colors[Ring+1]);
            AddTriangle(Inner[I],Outer[Next],Inner[Next],Colors[Ring],Colors[Ring+1],Colors[Ring]);
        }
    }
    Polygon.BlendMode=SE_BLEND_Translucent;
    Canvas.DrawItem(Polygon);
}

template <int32 PointCount>
void DrawGoldBadge(UCanvas& Canvas, const FVector2D& Center, const FVector2D (&Points)[PointCount],
                   float Scale, float StrokeWidth, float Opacity=1.f) {
    // Measure the edge transitions in output pixels so HUD scaling preserves the smoothing.
    const float InnerFeather=FMath::Min(.65f,.7f*Scale);
    const float OuterEdge=StrokeWidth*Scale;
    const float Distances[]={-InnerFeather,InnerFeather,FMath::Max(InnerFeather,OuterEdge-.7f),OuterEdge+.7f};
    const FLinearColor Outline=RankOutline.CopyWithNewOpacity(RankOutline.A*Opacity);
    const FLinearColor Colors[]={RankGold.CopyWithNewOpacity(Opacity),Outline,Outline,Outline.CopyWithNewOpacity(0)};
    DrawFeatheredPolygon(Canvas,Center,Points,Distances,Colors,RankHighlight.CopyWithNewOpacity(Opacity));
}

void DrawVeteranStar(UCanvas& Canvas, const FVector2D& Center, float Scale) {
    FVector2D Points[10];
    for(int32 I=0;I<UE_ARRAY_COUNT(Points);++I) {
        const float Angle=-PI*.5f+I*PI/5;
        Points[I]=FVector2D(FMath::Cos(Angle),FMath::Sin(Angle))*(I%2?5.f:12.f)*Scale;
    }
    DrawGoldBadge(Canvas,Center,Points,Scale,1.65f);
}

void DrawRankChevron(UCanvas& Canvas, const FVector2D& Anchor, float Scale, float Progress) {
    const float Rise=1-FMath::Square(1-Progress);
    const FVector2D Center=Anchor-FVector2D(0,(7+44*Rise)*Scale);
    constexpr float HalfStroke=1.15f;
    FVector2D Points[]={FVector2D(-16,8),FVector2D(0,-HalfStroke),FVector2D(16,8),
                        FVector2D(15,10),FVector2D(0,HalfStroke),FVector2D(-15,10)};
    for(FVector2D& Point:Points)Point*=Scale;
    const float Opacity=1-FMath::SmoothStep(.30f,1.f,Progress);
    DrawGoldBadge(Canvas,Center,Points,Scale,1.1f,Opacity);
}

}

void SiegeHUDStyle::DrawAbilityPlusSurface(UCanvas& Canvas,const FBox2D& Bounds,float Scale,bool CanLearn,double Seconds) {
    // The stroke is centered on the contour. Inset it to match the artwork's feathered edge.
    const float Unit=Bounds.GetSize().X/FEdgeDocks::CommandWidth;
    const float StrokeInset=.6f*Unit,Chamfer=10.f*Unit;
    const FVector2D Origin=Bounds.Min+FVector2D(StrokeInset);
    const FVector2D Size=Bounds.GetSize()-FVector2D(2.f*StrokeInset);
    if(CanLearn) {
        const float Direction=2.f*AbilityUpgradeGradient(Seconds)-1.f;
        DrawPlate(Canvas,Origin,Size,Chamfer,Scale,FLinearColor(FColor(161,125,58)),
            FLinearColor(FColor(120,87,36)),Gold,FLinearColor(.23f,.16f,.036f,0.f),Direction);
    } else {
        DrawPlate(Canvas,Origin,Size,Chamfer,Scale,FLinearColor::Black,FLinearColor::Black,
            FLinearColor(FColor(114,111,103)));
    }
}

void SiegeHUDStyle::DrawAbilitySkillSurface(UCanvas& Canvas,const FBox2D& Bounds,float Scale,bool Defense,bool Learned,bool Hover) {
    const FLinearColor BrownTop(FColor(97,76,53)),BrownBottom(FColor(58,45,34));
    const FLinearColor BlueTop(FColor(65,104,145)),BlueBottom(FColor(37,62,92));
    const FLinearColor RedTop(FColor(153,70,55)),RedBottom(FColor(93,45,38));
    const FLinearColor Top=Learned?(Defense?BlueTop:RedTop):BrownTop;
    const FLinearColor Bottom=Learned?(Defense?BlueBottom:RedBottom):BrownBottom;
    const FLinearColor Edge=Learned?(Defense?AbilityDefenseBlue:Danger):Hover?Ivory:Bronze;
    DrawPlate(Canvas,Bounds.Min,Bounds.GetSize(),4.f,Scale,Top,Bottom,Edge);
}

void ASiegeHUD::Text(const FString& V,float X,float Y,float Size,FLinearColor C,bool Center,bool Bold) {
    // Rasterize vector glyphs at the final display size instead of enlarging
    // the engine's fixed bitmap font, including at 1440p/4K and fractional DPI.
    const float FontSize=FMath::Max(7.f,FMath::RoundToFloat(Size*Scale*.75f));
    if(!UIFont) {
        UIFont=NewObject<UFont>(this);UIFont->FontCacheType=EFontCacheType::Runtime;
        UIFont->GetMutableInternalCompositeFont()=*FCoreStyle::GetDefaultFont();
    }
    FCanvasTextItem Item(FVector2D(FMath::RoundToFloat(X*Scale),FMath::RoundToFloat(Y*Scale)),
        FText::FromString(V),FSlateFontInfo(UIFont,FontSize,Bold?TEXT("Bold"):TEXT("Regular")),C);
    Item.bCentreX=Center;Item.EnableShadow(FLinearColor(0,0,0,.35f));Canvas->DrawItem(Item);
}
void ASiegeHUD::Rect(float X,float Y,float W,float H,FLinearColor C){DrawRect(C,X*Scale,Y*Scale,W*Scale,H*Scale);}
void ASiegeHUD::Frame(float X,float Y,float W,float H,FLinearColor Accent,float Opacity) {
    const float Cut=FMath::Min(9.f,H*.19f);
    Rect(X+Cut,Y+H,W-2*Cut,3.f,Shadow);
    DrawPlate(*Canvas,{X,Y},{W,H},Cut,Scale,
        GlassLight.CopyWithNewOpacity(Opacity*.86f),GlassDark.CopyWithNewOpacity(Opacity),Bronze);
    Rect(X+Cut+3,Y+3,W-2*Cut-6,1.f,EdgeColor.CopyWithNewOpacity(.42f));
    const float Keyline=FMath::Min(W*.22f,104.f);
    Rect(X+Cut,Y,Keyline,1.2f,Accent);
    Rect(X+Cut,Y+1.2f,Keyline,2.f,Accent.CopyWithNewOpacity(.14f));
}

void ASiegeHUD::ControlSurface(float X,float Y,float W,float H,FLinearColor Accent,bool Hover,bool Active,bool Enabled) {
    const float Mix=!Enabled?.04f:Active?.42f:Hover?.24f:.09f;
    const FLinearColor Top=FMath::Lerp(GlassLight,Accent,Mix).CopyWithNewOpacity(.92f);
    const FLinearColor Bottom=FMath::Lerp(GlassDark,Accent,Mix*.37f).CopyWithNewOpacity(.96f);
    const FLinearColor Rim=Active||Hover?Accent:Bronze.CopyWithNewOpacity(Enabled?.66f:.37f);
    DrawPlate(*Canvas,{X,Y},{W,H},4.f,Scale,Top,Bottom,Rim);
    if(Active||Hover) {
        Rect(X+5,Y+2,W-10,1.f,Accent.CopyWithNewOpacity(Active?.62f:.28f));
        if(Active)Rect(X+8,Y+H-3,W-16,2.f,Accent);
    }
}

void ASiegeHUD::CommandTileSurface(const FBox2D& Bounds,bool Hover,bool Active) {
    const FLinearColor Face=Active?Ivory:Hover?FLinearColor(FColor(65,58,45)):FLinearColor(FColor(22,23,23));
    const float Cut=5.f*Bounds.GetSize().X/FEdgeDocks::CommandWidth;
    DrawPlate(*Canvas,Bounds.Min,Bounds.GetSize(),Cut,Scale,Face,
        Active?FMath::Lerp(Ivory,Gold,.52f):GlassDark,Active||Hover?Gold:Bronze);
}

void ASiegeHUD::Meter(float X,float Y,float W,float H,float Fraction,FLinearColor Fill) {
    Rect(X,Y,W,H,EdgeColor);
    Rect(X+1,Y+1,W-2,H-2,GlassDark);
    const float Value=(W-2)*FMath::Clamp(Fraction,0.f,1.f);
    if(Value>0) {
        Rect(X+1,Y+1,Value,H-2,Fill.CopyWithNewOpacity(.83f));
        Rect(X+1,Y+1,Value,1,Fill);
    }
}

void ASiegeHUD::TowerStatusBars() {
    constexpr float Width=52,Height=14;
    for(const FSiegePad& Tower:Game->Pads) {
        if(Tower.Kind<0||Tower.Health>=FSiegePad::MaxHealth)continue;
        FVector2D Screen;
        if(!PlayerOwner->ProjectWorldLocationToScreen(Game->TowerStatusAnchor(Tower),Screen))continue;
        Screen/=Scale;
        const float X=Screen.X-Width*.5f,Y=Screen.Y-Height;
        const float Fraction=FMath::Clamp(Tower.Health/FSiegePad::MaxHealth,0.f,1.f);
        const FLinearColor Fill=Fraction<=.3f?Danger:Fraction<=.6f?Gold:Ready;
        Rect(X,Y,Width,Height,GlassDark);
        Text(FString::Printf(TEXT("%d%%"),FMath::Clamp(FMath::FloorToInt(Fraction*100),1,99)),
            Screen.X,Y-1,10,Ivory,true);
        Meter(X,Y+Height-4,Width,4,Fraction,Fill);
        if(Tower.Repairing)CommandIcon(ESiegeTowerCommand::Repair,FVector2D(Screen.X,Y-14),27,Teal);
    }
}

void ASiegeHUD::DrawCombatIcon(int32 Index,FVector2D Center,float Size) {
    const FVector2D Origin=(Center-FVector2D(Size*.5f))*Scale;
    DrawTexture(Game->CombatIcons[Index],Origin.X,Origin.Y,Size*Scale,Size*Scale,
        0,0,1,1,FLinearColor::White,BLEND_Translucent);
}

void ASiegeHUD::EnemyStatus(float Height,bool InspectHoveredEnemy) {
    const auto* LocalPlayer=PlayerOwner->GetLocalPlayer();
    FSceneViewProjectionData Projection;
    if(Game->Orcs.IsEmpty()||!LocalPlayer||!LocalPlayer->ViewportClient||
       !LocalPlayer->GetProjectionData(LocalPlayer->ViewportClient->Viewport,Projection))return;
    const FMatrix ViewProjection=Projection.ComputeViewProjectionMatrix();
    const FIntRect ViewRect=Projection.GetConstrainedViewRect();
    const auto Project=[&](FVector World,FVector2D& Screen) {
        if(!FSceneView::ProjectWorldToScreen(World,ViewRect,ViewProjection,Screen))return false;
        Screen/=Scale;
        return true;
    };
    const auto StatusAnchor=[&](const FSiegeOrc& Unit,FVector2D& Screen) {
        const float Offset=Unit.Kind==FSiegeOrc::KronexKind?190.f:60.f;
        return Project(Game->EnemyLocation(Unit)+FVector(0,0,Offset),Screen);
    };
    const auto ShowsCharge=[](const FSiegeOrc& Unit) {
        return Unit.TeslaCharge>0&&Unit.ArmorType()==ESiegeArmorType::Experimental;
    };

    const FSiegeOrc* Hovered=nullptr;
    double Nearest=1.;
    for(const FSiegeOrc& Unit:Game->Orcs) {
        if(!Unit.Alive)continue;
        if(InspectHoveredEnemy) {
            FVector2D Center;
            const float Radius=Unit.Kind==0?16.f:Unit.Kind==FSiegeOrc::KronexKind?42.f:25.f;
            if(Project(Game->EnemyLocation(Unit),Center)) {
                const double Distance=FVector2D::DistSquared(Mouse,Center)/FMath::Square(Radius);
                if(Distance<Nearest){Nearest=Distance;Hovered=&Unit;}
            }
        }
        if(!ShowsCharge(Unit))continue;
        FVector2D Anchor;
        if(!StatusAnchor(Unit,Anchor)||Anchor.X<0||Anchor.X>1600||Anchor.Y<0||Anchor.Y>Height)continue;
        const float X=FMath::Clamp(float(Anchor.X),76.f,1524.f),Y=FMath::Clamp(float(Anchor.Y),50.f,Height-25.f);
        const FString Label=FString::Printf(TEXT("Заряд %d / %d"),Unit.TeslaCharge,FSiegeOrc::TeslaHitsToStun);
        const float Fill=float(Unit.TeslaCharge)/FSiegeOrc::TeslaHitsToStun;
        Frame(X-75,Y-22,150,25,Teal,.94f);
        DrawCombatIcon(int32(ESiegeDamageType::Electric),{X-62,Y-10},22);
        Text(Label,X-49,Y-19,10,Teal);
        Meter(X-49,Y-6,117,5,Fill,Teal);
    }
    if(Hovered) {
        FVector2D Anchor;
        if(!StatusAnchor(*Hovered,Anchor))return;
        const ESiegeArmorType Armor=Hovered->ArmorType();
        const auto& Style=ArmorLabel(Armor);
        const float X=FMath::Clamp(float(Anchor.X),107.f,1493.f);
        const float Y=FMath::Clamp(float(Anchor.Y),56.f,Height-25.f)-(ShowsCharge(*Hovered)?50.f:26.f);
        Frame(X-106,Y,212,26,Style.Ink,.96f);
        DrawCombatIcon(ArmorIconOffset+int32(Armor),{X-91,Y+13},24);
        Text(Style.Label,X-74,Y+6,11,Style.Ink);
    }
}

void ASiegeHUD::VeteranMarkers() {
    constexpr float RankAnimationDuration=1.1f;
    const double Now=GetWorld()->GetRealTimeSeconds();
    for(const auto& P:Game->Pads) {
        if(!P.Head||P.Experience<ASiegeGameMode::KillsPerBar)continue;
        const int32 Upgrades=P.Level-1;
        const FTransform& Head=P.Head->GetComponentTransform();
        const FVector RearAnchor=Head.TransformPositionNoScale(FVector(-95-4*Upgrades,0,145+12*Upgrades));
        FVector2D S;
        if(PlayerOwner->ProjectWorldLocationToScreen(RearAnchor,S)&&
           S.X>=16*Scale&&S.Y>=20*Scale&&S.X<=Canvas->ClipX-16*Scale&&S.Y<=Canvas->ClipY-20*Scale) {
            if(ASiegeGameMode::IsVeteran(P)) {
                DrawVeteranStar(*Canvas,S,Scale);
            } else {
                const FVector2D Marker=S/Scale;
                const int32 Count=ASiegeGameMode::VeteranBars(P);
                for(int32 I=0;I<Count;++I){const float Y=Marker.Y-I*6;Rect(Marker.X-11,Y-1,22,6,RankOutline);Rect(Marker.X-9,Y,18,4,RankGold);Rect(Marker.X-9,Y,18,1,RankHighlight);}
            }
        }
        const double Elapsed=Now-P.RankAnimationStart;
        if(P.RankAnimationStart>=0&&Elapsed<RankAnimationDuration) {
            const FVector ChevronOrigin=Head.TransformPositionNoScale(FVector(-28-4*Upgrades,0,45));
            if(PlayerOwner->ProjectWorldLocationToScreen(ChevronOrigin,S))
                DrawRankChevron(*Canvas,S,Scale,float(Elapsed/RankAnimationDuration));
        }
    }
}
void ASiegeHUD::ResourceBar() {
    const float X=ResourceX,Y=ResourceY,W=ResourceW,H=ResourceH;
    const float Health=FMath::Clamp(Game->Lives/float(ASiegeGameMode::MaxLives),0.f,1.f);
    const FLinearColor HP=Health<=.3f?Danger:Health<=.6f?Gold:Ready;
    Frame(X,Y,W,H,HP);
    Rect(X+142,Y+12,1,H-24,EdgeColor);
    Text(TEXT("ЗДОРОВЬЕ БАЗЫ"),X+16,Y+13,11,Muted);
    Text(FString::Printf(TEXT("%d / %d"),Game->Lives,ASiegeGameMode::MaxLives),X+16,Y+30,20,HP,false,true);
    Meter(X+16,Y+59,111,8,Health,HP);
    Text(TEXT("РЕСУРСЫ"),X+156,Y+13,11,Muted);
    const FString Balance=Game->UsesTestRules()?TEXT("$∞"):FString::Printf(TEXT("$%d"),Game->Gold);
    Text(Balance,X+156,Y+31,Balance.Len()>8?17.f:22.f,Gold,false,true);
}
bool ASiegeHUD::Button(const FString& Label,float X,float Y,float W,float H,bool Active) {
    const bool Hover=Mouse.X>=X&&Mouse.X<=X+W&&Mouse.Y>=Y&&Mouse.Y<=Y+H;
    ControlSurface(X,Y,W,H,Gold,Hover,Active);
    Text(Label,X+W*.5f,Y+H*.5f-8,14,Active?Gold:Ivory,true,Active);
    return Hover&&WasClick;
}
void ASiegeHUD::DrawTowerRange(FVector Position,float Radius,float Opacity) {
    constexpr int32 Segments=128;
    const auto* LocalPlayer=PlayerOwner->GetLocalPlayer();
    FSceneViewProjectionData Projection;
    if(!LocalPlayer||!LocalPlayer->ViewportClient||
       !LocalPlayer->GetProjectionData(LocalPlayer->ViewportClient->Viewport,Projection))return;
    const FMatrix ViewProjection=Projection.ComputeViewProjectionMatrix();
    const FIntRect ViewRect=Projection.GetConstrainedViewRect();

    constexpr float GroundOffset=3.f;
    FVector2D Center;
    const FVector Origin=Game->WorldAt(Position.X,Position.Y,GroundOffset);
    if(!FSceneView::ProjectWorldToScreen(Origin,ViewRect,ViewProjection,Center))return;

    FVector2D Points[Segments];
    double MinRadiusSquared=TNumericLimits<double>::Max();
    for(int32 I=0;I<Segments;++I) {
        const double Angle=2.*PI*I/Segments;
        const FVector WorldPoint=Game->WorldAt(Position.X+FMath::Cos(Angle)*Radius,
            Position.Y+FMath::Sin(Angle)*Radius,GroundOffset);
        if(!FSceneView::ProjectWorldToScreen(WorldPoint,ViewRect,ViewProjection,Points[I]))return;
        Points[I]-=Center;
        MinRadiusSquared=FMath::Min(MinRadiusSquared,Points[I].SizeSquared());
    }
    double SignedArea=0.;
    for(int32 I=0;I<Segments;++I)SignedArea+=FVector2D::CrossProduct(Points[I],Points[(I+1)%Segments]);
    if(SignedArea<0.) {
        for(int32 I=0;I<Segments/2;++I)Swap(Points[I],Points[Segments-1-I]);
    }

    // A broad inward falloff scales with the projected circle. The bright rim stays sharp when zooming in.
    const float InnerGlow=.30f*float(FMath::Sqrt(MinRadiusSquared));
    const float RimWidth=FMath::Min(.055f*InnerGlow,3.2f*Scale);
    const float Distances[]={
        -InnerGlow,-.64f*InnerGlow,-.37f*InnerGlow,-.19f*InnerGlow,-.09f*InnerGlow,
        -RimWidth,-.34f*RimWidth,0.f
    };
    const FLinearColor Colors[]={
        {1,.018f,.010f,.045f*Opacity},{1,.020f,.010f,.075f*Opacity},
        {1,.025f,.014f,.145f*Opacity},{1,.039f,.022f,.255f*Opacity},
        {1,.069f,.044f,.41f*Opacity},{1,.155f,.112f,.70f*Opacity},
        {1,.44f,.36f,Opacity},{1,.44f,.36f,0}
    };
    // Keep the fill bands on their spokes as the projected rim crosses steep slopes.
    DrawFeatheredPolygon(*Canvas,Center,Points,Distances,Colors,FLinearColor(1,.018f,.010f,.035f*Opacity),/*bRadial=*/true);
}
void ASiegeHUD::DrawHUD() {
    Super::DrawHUD();if(!Canvas||!PlayerOwner)return;
    Game=Cast<ASiegeGameMode>(GetWorld()->GetAuthGameMode());if(!Game)return;
    Scale=Canvas->ClipX/1600.f;float H=Canvas->ClipY/Scale;
    if(!Game->ReadyToPlay) {
        CommandIcon(ESiegeTowerCommand::Repair,{-64,-64},FEdgeDocks::CommandGlyphSize,Ivory);
        CommandIcon(ESiegeTowerCommand::Sell,{-64,-64},FEdgeDocks::CommandGlyphSize,Ivory);
        AbilityPlus({-64,-64},FEdgeDocks::CommandGlyphSize,Ivory);
        // Populate the runtime font atlases behind the loading screen, so
        // opening a menu never reveals partially uploaded letters or digits.
        const FString Glyphs=TEXT("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 АБВГДЕЁЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯабвгдеёжзийклмнопрстуфхцчшщъыьэюя /+$%-×∞—·:.,[]()");
        for(float Size:{8.f,9.f,10.f,11.f,12.f,13.f,14.f,15.f,16.f,17.f,18.f,20.f,21.f,22.f,29.f,30.f,31.f})
            Text(Glyphs,0,-100,Size,Ivory);
        for(float Size:{14.f,16.f,17.f,18.f,19.f,20.f,22.f,24.f,31.f,35.f})Text(Glyphs,0,-100,Size,Ivory,false,true);
        return;
    }
    if(Game->DesignPhoto){VeteranMarkers();return;}
    float MX=-100,MY=-100;bool HasMouse=PlayerOwner->GetMousePosition(MX,MY);Mouse=FVector2D(MX/Scale,MY/Scale);WasClick=PlayerOwner->WasInputKeyJustPressed(EKeys::LeftMouseButton);
    if(Game->PreviewPointer.X>=0){MX=Game->PreviewPointer.X;MY=Game->PreviewPointer.Y;HasMouse=true;Mouse=Game->PreviewPointer/Scale;WasClick=Game->PreviewClick;Game->PreviewClick=false;}
    if(Game->ChooseMissionAtStartup){FrontEndMenu(H);return;}
    const bool MenuClick=WasClick;
    if(Game->MenuOpen){WasClick=false;HasMouse=false;}
    const float Bottom=H-172;
    const float LearnSlide=FMath::SmoothStep(0.f,.18f,float(GetWorld()->GetRealTimeSeconds()-Game->AbilityLearnedAt));
    const bool ShowKronexAttack=Game->UsesTestRules()&&!Game->Stress;
    const FEdgeDocks Docks(H,ASiegeGameMode::BuildTowerCount,Game->AbilityProgress.Learned.Num(),LearnSlide,ShowKronexAttack);
    const float BuildY=Docks.Build.Min.Y,BuildScale=Docks.BuildScale;
    const ESiegeTowerCommand Commands[]={ESiegeTowerCommand::Sell,ESiegeTowerCommand::Repair};
    const TCHAR* CommandLabels[]={TEXT("Продать"),TEXT("Ремонт")};
    int32 HoverCommand=INDEX_NONE;
    for(int32 I=0;I<UE_ARRAY_COUNT(Commands);++I) {
        if(FEdgeDocks::Contains(Docks.CommandTile(I),Mouse))HoverCommand=I;
    }
    const bool OverResources=Mouse.X>=ResourceX&&Mouse.X<=ResourceX+ResourceW&&Mouse.Y>=ResourceY&&Mouse.Y<=ResourceY+ResourceH;
    const bool OverWeather=Mouse.X>=WeatherX&&Mouse.X<=WeatherX+2*WeatherW+WeatherGap
        &&Mouse.Y>=WeatherY&&Mouse.Y<=WeatherY+WeatherH;
    const bool OverFireLaserButton=FEdgeDocks::Contains(FireLaserButton,Mouse);
    if(MenuButton(TEXT("Огненный лазер"),FireLaserButton.Min.X,FireLaserButton.Min.Y,
        FireLaserButton.GetSize().X,WeatherH,false,Game->CanPreviewFireLaser())) {
        Game->PreviewFireLaser();
    }
    const bool OverBlackSunLaserButton=FEdgeDocks::Contains(BlackSunLaserButton,Mouse);
    if(MenuButton(TEXT("Чёрное солнце · проба"),BlackSunLaserButton.Min.X,BlackSunLaserButton.Min.Y,
        BlackSunLaserButton.GetSize().X,WeatherH,false,Game->CanPreviewBlackSunLaser())) {
        Game->PreviewBlackSunLaser();
    }
    const bool OverTankShotButton=FEdgeDocks::Contains(TankShotButton,Mouse);
    if(MenuButton(TEXT("Танковый выстрел"),TankShotButton.Min.X,TankShotButton.Min.Y,
        TankShotButton.GetSize().X,WeatherH,false,Game->CanPreviewTankShot())) {
        Game->PreviewTankShot();
    }
    const bool OverPreviewButtons=OverFireLaserButton||OverBlackSunLaserButton||OverTankShotButton;
    if(OverPreviewButtons)WasClick=false;
    const bool ShowBossAttack=!Game->Stress&&!Game->Finished&&Game->HasActiveKronex();
    const bool ShowWaveTimer=!ShowBossAttack&&!Game->Stress&&!Game->Finished&&Game->Wave==0;
    const float WavesW=ShowWaveTimer?478.f:(Game->Stress?216.f:374.f);
    const float WavePanelH=WavesH+(ShowBossAttack?27.f:0.f);
    const float WavesX=(1600-WavesW)*.5f;
    const bool OverWaves=Mouse.X>=WavesX&&Mouse.X<=WavesX+WavesW&&Mouse.Y>=WavesY&&Mouse.Y<=WavesY+WavePanelH;
    constexpr float ControlsX=1252,ControlW=156,ControlH=34,ControlsGap=10;
    const float SpeedX=ControlsX+ControlW+ControlsGap,ControlsY=H-145;
    bool OverUI=(Game->Selected>=0&&Mouse.X>=620&&Mouse.X<=1228&&Mouse.Y>=Bottom&&Mouse.Y<=Bottom+148)||OverResources||OverWeather||OverPreviewButtons||OverWaves||Docks.Covers(Mouse,ShowKronexAttack,Game->AbilityMenuOpen)
        ||(Mouse.X>=ControlsX&&Mouse.X<=SpeedX+ControlW&&Mouse.Y>=ControlsY&&Mouse.Y<=ControlsY+ControlH);
    const bool bPointerInWorld=HasMouse&&!OverUI;
    Game->UpdatePlacement(FVector2D(MX,MY),bPointerInWorld);
    const int32 HitPad=bPointerInWorld&&Game->BuildKind<0&&Game->AimedAbility==ESiegeAbility::None&&!Game->AbilityMenuOpen?
        Game->FindPadAtScreen(FVector2D(MX,MY),8):INDEX_NONE;
    const int32 HoverTower=Game->Pads.IsValidIndex(HitPad)&&Game->Pads[HitPad].Kind>=0?HitPad:INDEX_NONE;
    const FKeyState* LeftMouse=PlayerOwner->PlayerInput?PlayerOwner->PlayerInput->GetKeyState(EKeys::LeftMouseButton):nullptr;
    const bool DoubleClick=HasMouse&&Game->PreviewPointer.X<0&&LeftMouse&&!LeftMouse->EventCounts[IE_DoubleClick].IsEmpty();
    if(WasClick&&HandleAbilityInput(Docks,bPointerInWorld,{MX,MY}))WasClick=false;
    if((WasClick||DoubleClick)&&HoverCommand!=INDEX_NONE&&!Game->Finished) {
        const ESiegeTowerCommand Command=Commands[HoverCommand];
        Game->SetTowerCommand(Game->GetTowerCommand()==Command?ESiegeTowerCommand::None:Command);
    } else if(WasClick&&Game->GetTowerCommand()!=ESiegeTowerCommand::None) {
        Game->ApplyTowerCommand(HoverTower);
        if(!OverUI)WasClick=false;
    }
    AbilityWorldEffects(bPointerInWorld,{MX,MY});
    if(Game->Pads.IsValidIndex(Game->Selected)&&Game->Pads[Game->Selected].Kind>=0) {
        const auto& Pad=Game->Pads[Game->Selected];
        DrawTowerRange(Pad.Position,ASiegeGameMode::TowerRange(Pad.Kind,Pad.Level),1.f);
    }
    const bool bPlacing=Game->BuildKind>=0;
    for(int32 I=0;I<Game->Pads.Num();++I) {
        const FSiegePad& Pad=Game->Pads[I];
        if(bPlacing) {
            const bool bHovered=Game->PlacementPad==I;
            if(bHovered||Pad.Kind<0)DrawPlacementMarker(*Canvas,*PlayerOwner,Pad.Position,Scale,bHovered,Game->PlacementValid);
        } else if(Pad.Kind>=0) {
            const bool bSelected=Game->Selected==I;
            if(HoverTower==I||bSelected)DrawTowerMarker(*Canvas,*PlayerOwner,Pad.Position,Scale,bSelected);
        }
    }
    VeteranMarkers();
    if(Game->PlacementVisible) {
        FLinearColor Color=Game->PlacementValid?FLinearColor(.1f,1,.3f):FLinearColor(1,.18f,.12f);
        DrawTowerRange(Game->PlacementPosition,ASiegeGameMode::TowerRange(Game->BuildKind),.82f);
        const TCHAR* Hint=Game->PlacementValid?TEXT("ЛКМ — построить"):Game->PlacementPad<0?TEXT("Нужна свободная платформа"):Game->Pads[Game->PlacementPad].Kind>=0?TEXT("Платформа занята"):TEXT("Недостаточно долларов");
        float X=FMath::Clamp(float(Mouse.X+22),8.f,1310.f),Y=FMath::Clamp(float(Mouse.Y+26),8.f,H-70);
        Frame(X-8,Y-5,280,28,Color,.96f);Text(Hint,X+2,Y+2,11,Color);
    }
    TowerStatusBars();
    EnemyStatus(H,bPointerInWorld&&!Game->Stress&&!bPlacing&&HoverTower==INDEX_NONE&&
        Game->AimedAbility==ESiegeAbility::None&&!Game->AbilityMenuOpen);
    for(const FSiegeNumber& Number:Game->Numbers) {
        FVector2D Screen;
        const bool bHitProjected=PlayerOwner->ProjectWorldLocationToScreen(Number.Position,Screen);
        const float Rise=Number.Age*32.f;
        if(Number.Damage>0&&bHitProjected&&Number.Age<FSiegeNumber::DamageDuration) {
            const float Opacity=FMath::Min(1.f,(FSiegeNumber::DamageDuration-Number.Age)*3.f);
            Text(FString::FromInt(Number.Damage),Screen.X/Scale,Screen.Y/Scale-Rise,10,
                DamageInk(Number.DamageMultiplier).CopyWithNewOpacity(Opacity),true);
        }
        if(Number.Reward<=0)continue;

        const FBox& Bounds=Number.InfantryRewardBounds;
        if(Bounds.IsValid&&Bounds.Min!=Bounds.Max) {
            if(!PlayerOwner->ProjectWorldLocationToScreen(Bounds.GetCenter(),Screen))continue;
            // Anchor the sum over the group and clear its highest damage label in screen space.
            FVector Corners[8];
            Bounds.GetVertices(Corners);
            for(const FVector& Corner:Corners) {
                FVector2D Projected;
                if(PlayerOwner->ProjectWorldLocationToScreen(Corner,Projected))Screen.Y=FMath::Min(Screen.Y,Projected.Y);
            }
        } else if(!bHitProjected)continue;
        const float Opacity=FMath::Min(1.f,(FSiegeNumber::RewardDuration-Number.Age)*3.f);
        Text(FString::Printf(TEXT("+$%d"),Number.Reward),Screen.X/Scale,Screen.Y/Scale-Rise-38.f,17,CommandGreen.CopyWithNewOpacity(Opacity),true);
    }

    ResourceBar();
    const bool bRain=Game->IsRainyWeather();
    const bool Winter=Game->IsSnowMission();
    if(Button(Winter?TEXT("СНЕГ"):TEXT("ДЕНЬ"),WeatherX,WeatherY,WeatherW,WeatherH,!bRain))Game->SetRainyWeather(false);
    if(Button(Winter?TEXT("ПОЗЁМКА"):TEXT("ДОЖДЬ"),WeatherX+WeatherW+WeatherGap,WeatherY,WeatherW,WeatherH,bRain))Game->SetRainyWeather(true);

    Frame(WavesX,WavesY,WavesW,WavePanelH,ShowBossAttack?Danger:Gold);
    const float StatsY=WavesY+(ShowBossAttack?35.f:9.f);
    const int32 WavesLeft=Game->WavesLeft();
    if(ShowBossAttack) {
        Rect(WavesX+13,WavesY+8,WavesW-26,21,Danger.CopyWithNewOpacity(.14f));
        Text(TEXT("Атака босса"),800,WavesY+8,18,Danger,true,true);
    }
    const float ColumnW=WavesW/(Game->Stress?2.f:ShowWaveTimer?4.f:3.f);
    int32 Column=0;
    const auto Stat=[&](const TCHAR* Label,const FString& Value,FLinearColor Color) {
        const float Left=WavesX+ColumnW*Column++;
        if(Column>1)Rect(Left,StatsY+2,1,34,EdgeColor);
        Text(Label,Left+ColumnW*.5f,StatsY,10,Muted,true);
        Text(Value,Left+ColumnW*.5f,StatsY+13,18,Color,true,true);
    };
    if(!Game->Stress)Stat(TEXT("ВОЛН ОСТАЛОСЬ"),FString::FromInt(WavesLeft),Gold);
    Stat(TEXT("ВРАГИ"),FString::FromInt(Game->Alive),ShowBossAttack?Danger:Ivory);
    Stat(TEXT("УБИТО"),FString::FromInt(Game->Kills),Teal);
    if(ShowWaveTimer)Stat(TEXT("ДО ВОЛНЫ"),FString::Printf(TEXT("%d с"),FMath::CeilToInt(Game->TimeUntilFirstWave())),Gold);
    if(!Game->Stress)
        Meter(WavesX+14,WavesY+WavePanelH-11,WavesW-28,5,1.f-WavesLeft/float(ASiegeGameMode::TutorialWaveCount),Gold);

    Frame(0,BuildY,Docks.Build.GetSize().X,Docks.Build.GetSize().Y,Gold,.78f);
    const float BuildTitleX=8*BuildScale,BuildTitleY=BuildY+5*BuildScale;
    DrawPlate(*Canvas,{BuildTitleX,BuildTitleY},{172*BuildScale,21*BuildScale},4*BuildScale,Scale,
        GlassLight,GlassDark,Bronze);
    Text(TEXT("СТРОИТЕЛЬСТВО"),BuildTitleX+86*BuildScale,BuildTitleY+2*BuildScale,13*BuildScale,Gold,true,true);
    Rect(8*BuildScale,BuildY+28*BuildScale,Docks.Build.GetSize().X-16*BuildScale,BuildScale,EdgeColor);
    int32 HoverBuild=-1;
    const float Tile=FEdgeDocks::TileSize*BuildScale,Footer=FEdgeDocks::PriceHeight*BuildScale,ArtSize=Tile-2*BuildScale;
    for(int32 I=0;I<ASiegeGameMode::BuildTowerCount;++I) {
        const int32 Kind=ASiegeGameMode::BuildTowerKinds[I];
        const FBox2D Bounds=Docks.TowerTile(I);
        const float X=Bounds.Min.X,CardY=Bounds.Min.Y;
        const bool Hover=FEdgeDocks::Contains(Bounds,Mouse);
        if(Hover)HoverBuild=Kind;
        const bool Selected=Game->BuildKind==Kind;
        const FLinearColor Border=Selected?Gold:Hover?Ivory:Bronze;
        Rect(X,CardY,Tile,Tile+Footer,Border);
        // Keep the original portrait, including its background and full UV rectangle.
        DrawTexture(Game->BuildPortraits[Kind],(X+BuildScale)*Scale,(CardY+BuildScale)*Scale,
            ArtSize*Scale,ArtSize*Scale,0,0,1,1,FLinearColor::White,BLEND_Opaque);
        Rect(X+BuildScale,CardY+Tile,ArtSize,Footer-BuildScale,
            Selected?FMath::Lerp(GlassDark,Gold,.19f):GlassDark);
        Rect(X+Tile-21*BuildScale,CardY+Tile+3*BuildScale,BuildScale,12*BuildScale,EdgeColor);
        const float LabelY=CardY+Tile+3*BuildScale;
        Text(FString::Printf(TEXT("$%d"),ASiegeGameMode::TowerCost(Kind)),X+5*BuildScale,LabelY,11*BuildScale,Gold);
        Text(FString::FromInt(I+1),X+49*BuildScale,LabelY,11*BuildScale,Selected?Ivory:Muted,true);
        if(Hover&&WasClick)Game->BeginPlacement(Kind);
    }
    if(Game->Pads.IsValidIndex(Game->Selected)&&Game->Pads[Game->Selected].Kind>=0) {
        auto& P=Game->Pads[Game->Selected];const auto& Spec=ASiegeGameMode::TowerSpec(P.Kind);
        const float X=620,Y=Bottom;Frame(X,Y,608,148,Spec.Color);
        Text(Spec.Name,X+18,Y+12,19,Ivory,false,true);
        const bool bFortress=P.Kind==ASiegeGameMode::FortressTower;
        const bool bViolet=bFortress&&ASiegeGameMode::IsVeteran(P);
        if(bFortress) {
            Text(FString::Printf(TEXT("УРОВЕНЬ %d  ·  %s ЛУЧ"),P.Level,bViolet?TEXT("ФИОЛЕТОВЫЙ"):TEXT("СИНИЙ")),
                X+350,Y+17,11,bViolet?FLinearColor(.75f,.25f,1):Spec.Color);
        } else Text(FString::Printf(TEXT("УЛУЧШЕНИЯ  %d / 3"),P.Level-1),X+380,Y+17,11,Spec.Color);
        Rect(X+18,Y+40,572,1,EdgeColor);
        const float Damage=ASiegeGameMode::TowerDamage(P),Reload=ASiegeGameMode::TowerReload(P.Kind,P.Level);
        const TCHAR* Bonus=ASiegeGameMode::IsVeteran(P)?TEXT(" (+30%)"):TEXT("");
        const bool bFlamethrower=P.Kind==ASiegeGameMode::FlamethrowerTower;
        FString DamageText=FString::Printf(TEXT("%s урон %.0f%s"),DamageLabel(Spec.DamageType),Damage,Bonus);
        DamageText+=P.Kind==ASiegeGameMode::PulseTower?FString::Printf(TEXT(" за попадание   ·   Перезарядка %.2f с"),Reload):
            bFlamethrower?FString::Printf(TEXT(" каждые %.2f с"),Reload):bFortress?
            FString::Printf(TEXT(" за 4 с   ·   Перезарядка %.2f с"),Reload):FString::Printf(TEXT("   ·   %.2f с / выстрел"),Reload);
        DrawCombatIcon(int32(Spec.DamageType),{X+30,Y+61},26);
        Text(DamageText,X+51,Y+54,12,Ivory);
        const TCHAR* Targeting=P.Kind==3?TEXT("Только воздух"):bFlamethrower?TEXT("Конус огня"):
            Spec.Splash>0?TEXT("По площади"):P.Kind==ASiegeGameMode::TeslaTower?TEXT("Оглушает экспериментальные цели"):TEXT("Одна цель");
        FString RangeText=FString::Printf(TEXT("Дальность %.0f   ·   %s"),ASiegeGameMode::TowerRange(P.Kind,P.Level),Targeting);
        if(P.Kind==ASiegeGameMode::PulseTower)RangeText+=FString::Printf(TEXT("   ·   Радиус %.0f"),Spec.Splash);
        if(Spec.ScatterRadius>0.f)RangeText+=ScatterLabel(Spec.ScatterRadius);
        Text(RangeText,X+18,Y+78,11,Muted);
        if(P.Level<ASiegeGameMode::MaxTowerLevel) {
            const int32 Price=ASiegeGameMode::UpgradeCost(P.Level);
            if(Button(FString::Printf(TEXT("УЛУЧШИТЬ  [U]   $%d"),Price),X+330,Y+103,260,32,Game->CanAfford(Price)))Game->Upgrade(Game->Selected);
        } else Text(TEXT("МАКСИМАЛЬНОЕ УЛУЧШЕНИЕ"),X+330,Y+112,10,Gold);
        Text(ASiegeGameMode::IsVeteran(P)?TEXT("ВЕТЕРАН  ·  УРОН +30%"):FString::Printf(TEXT("Ветеранство: %d / %d убийств"),P.Experience,ASiegeGameMode::VeteranKills),X+18,Y+113,10,ASiegeGameMode::IsVeteran(P)?Gold:Muted);
    }
    if(Button(Game->Paused?TEXT("ПРОДОЛЖИТЬ"):TEXT("ПАУЗА  [P]"),ControlsX,ControlsY,ControlW,ControlH,Game->Paused))Game->SetPaused(!Game->Paused);
    if(Button(FString::Printf(TEXT("×%.0f  [F]"),Game->Speed),SpeedX,ControlsY,ControlW,ControlH))Game->SetSpeed();
    Rect(620,H-28,608,21,GlassDark.CopyWithNewOpacity(.88f));
    if(Game->BuildKind>=0) {
        Text(TEXT("ЛКМ — ПОСТРОИТЬ    ПКМ — ОТМЕНА    1—8 — БАШНЯ    ESC — МЕНЮ"),632,H-24,11,Gold);
    } else if(Game->AimedAbility!=ESiegeAbility::None) {
        Text(TEXT("ЛКМ — ПРИМЕНИТЬ    ПКМ / ESC — ОТМЕНА"),632,H-24,11,Gold);
    } else {
        Text(TEXT("КРАЙ ЭКРАНА / СКМ — СДВИГ    КОЛЕСО — МАСШТАБ    Q/E — ПОВОРОТ    PGUP/PGDN — НАКЛОН"),632,H-24,11,Muted);
    }
    if(Game->PreviewTooltip>=0)HoverBuild=Game->PreviewTooltip;
    if(HoverBuild>=0&&HoverBuild<ASiegeGameMode::TowerTypes) {
        int32 I=HoverBuild;const auto& Spec=ASiegeGameMode::TowerSpec(I);
        const float X=8,Y=BuildY-206;Frame(X,Y,470,198,Spec.Color,.96f);
        Text(Spec.Name,X+20,Y+13,19,Ivory,false,true);Rect(X+18,Y+44,434,1,EdgeColor);
        Text(I==3?TEXT("Только воздушные цели"):TEXT("Наземные цели"),X+20,Y+54,11,Spec.Color);
        Text(Spec.Description,X+20,Y+75,10,Ivory);
        DrawCombatIcon(int32(Spec.DamageType),{X+31,Y+105},26);
        FString DamageText=FString::Printf(TEXT("%s урон %.0f"),DamageLabel(Spec.DamageType),Spec.Damage);
        if(I==ASiegeGameMode::PulseTower) {
            DamageText+=FString::Printf(TEXT(" за попадание   ·   Перезарядка %.2f с"),Spec.Reload);
        } else if(I==ASiegeGameMode::FlamethrowerTower) {
            DamageText+=FString::Printf(TEXT(" каждые %.2f с"),Spec.Reload);
            Text(TEXT("Поражает несколько целей одной струёй"),X+20,Y+120,11,Muted);
        } else if(I==ASiegeGameMode::FortressTower) {
            DamageText+=FString::Printf(TEXT(" за 4 с   ·   Перезарядка %.2f с"),Spec.Reload);
            Text(TEXT("После гибели пехотинца луч переходит на следующего"),X+20,Y+120,11,Muted);
        } else {
            DamageText+=FString::Printf(TEXT("   ·   %.2f с / выстрел"),Spec.Reload);
            if(I==ASiegeGameMode::TeslaTower)
                Text(FString::Printf(TEXT("Попаданий для стана %d   ·   Стан %.0f с   ·   Интервал %.0f с"),
                    FSiegeOrc::TeslaHitsToStun,FSiegeOrc::StunDuration,FSiegeOrc::StunInterval),X+20,Y+120,11,Muted);
        }
        if(Spec.Splash>0) {
            FString AreaText=FString::Printf(TEXT("Радиус поражения %.0f"),Spec.Splash);
            if(Spec.ScatterRadius>0.f)AreaText+=ScatterLabel(Spec.ScatterRadius);
            Text(AreaText,X+20,Y+120,11,Muted);
        }
        Text(DamageText,X+52,Y+98,12,Ivory);
        Text(FString::Printf(TEXT("Дальность %.0f    ·    Цена $%d"),Spec.Range,Spec.Cost),X+20,Y+144,12,Gold);
        Rect(X+20,Y+166,430,1,EdgeColor);
        for(int32 ArmorIndex=0;ArmorIndex<int32(ESiegeArmorType::Count);++ArmorIndex) {
            const auto Armor=ESiegeArmorType(ArmorIndex);
            const float IconX=X+31+ArmorIndex*106;
            DrawCombatIcon(ArmorIconOffset+ArmorIndex,{IconX,Y+181},26);
            const float Multiplier=ASiegeGameMode::DamageMultiplier(Spec.DamageType,Armor);
            const int32 Percent=FMath::RoundToInt(100.f*Multiplier);
            Text(FString::Printf(TEXT("%d%%"),Percent),IconX+17,Y+174,11,DamageInk(Multiplier));
        }
    }
    Frame(0,Docks.Commands.Min.Y,Docks.Commands.GetSize().X,Docks.Commands.GetSize().Y,Gold,.88f);
    for(int32 I=0;I<UE_ARRAY_COUNT(Commands);++I) {
        const FBox2D Bounds=Docks.CommandTile(I);
        const bool Active=Game->GetTowerCommand()==Commands[I],Enabled=!Game->Finished;
        const bool Hover=HoverCommand==I&&!Game->MenuOpen&&Enabled;
        const FLinearColor Ink=Active?GlassDark:Enabled?Ivory:Muted*.64f;
        const float Unit=Docks.WidgetScale;
        CommandTileSurface(Bounds,Hover,Active);
        Rect(Bounds.Min.X+5*Unit,Bounds.Max.Y-14*Unit,Bounds.GetSize().X-10*Unit,Unit,Active?Bronze:EdgeColor);
        CommandIcon(Commands[I],FVector2D(Bounds.GetCenter().X,Bounds.Min.Y+18*Unit),FEdgeDocks::CommandGlyphSize*Unit,Ink);
        Text(CommandLabels[I],Bounds.GetCenter().X,Bounds.Max.Y-13*Unit,10*Unit,Ink,true,Active);
    }
    AbilityDock(Docks);
    if(ShowKronexAttack&&MenuButton(TEXT("Атака Кронекса"),0,Docks.Kronex.Min.Y,
        Docks.Kronex.GetSize().X,Docks.Kronex.GetSize().Y,true,Game->CanLaunchKronexAttack())) {
        Game->LaunchKronexAttack();
    }
    if(Game->NoticeTime>0) {
        Frame(598,H-216,630,34,Teal,.96f);Text(Game->Notice,612,H-207,12,Ivory);
    }
    if(Game->Stress)Text(TEXT("F9: ПРОВЕРКА 8000 СОЛДАТ  /  R: ВЕРНУТЬСЯ К ИГРЕ"),520,164,12,Gold);
    if(Game->Finished) {
        const float Y=H*.37f;
        const FLinearColor Outcome=Game->Lives>0?Ready:Danger;
        Frame(460,Y,680,168,Outcome,.98f);
        Text(Game->Lives>0?TEXT("ПРОХОД УДЕРЖАН"):TEXT("ОБОРОНА ПРОРВАНА"),800,Y+25,31,Outcome,true,true);
        Rect(494,Y+70,612,1,EdgeColor);
        Text(FString::Printf(TEXT("Побеждено солдат: %d"),Game->Kills),800,Y+81,16,Ivory,true);
        if(Button(TEXT("НАЧАТЬ ЗАНОВО  [R]"),650,Y+115,300,34,true))Game->Reset();
    }
    OverUI|=HoverBuild>=0;
    if(WasClick&&!OverUI&&!Game->Finished) {
        if(Game->BuildKind>=0)Game->ConfirmPlacement();
        else Game->Selected=HoverTower;
    }
    if(WasClick)Game->UpdatePlacement(FVector2D(MX,MY),HasMouse&&!OverUI);
    if(Game->AbilityMenuOpen)AbilityMenu(Docks);
    if(HasMouse&&Game->GetTowerCommand()!=ESiegeTowerCommand::None)TowerCommandCursor(HoverTower);
    if(Game->MenuOpen){WasClick=MenuClick;EscapeMenu(H);}
}
