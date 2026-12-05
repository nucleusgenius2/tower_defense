#include "SiegeWorld.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "CanvasItem.h"
#include "Engine/Texture2D.h"
#include "GeomTools.h"
#include "RenderUtils.h"
#include "Styling/CoreStyle.h"
#include "Engine/Font.h"

namespace {
const FLinearColor Ivory(.90f,.88f,.76f,1),Muted(.45f,.53f,.48f,1),Gold(.78f,.59f,.27f,1),Cyan(.25f,.76f,.78f,1);
const FLinearColor Panel(.018f,.030f,.028f,.95f),EdgeColor(.19f,.25f,.21f,1);
const FLinearColor CommandGreen(.39f,1.f,.48f,1);
const FLinearColor RankGold(1,.73f,.12f),RankHighlight(1,.93f,.52f),RankOutline(.09f,.055f,.012f,.9f);
constexpr float ResourceX=18,ResourceY=16,ResourceW=268,ResourceH=82;
constexpr float WeatherX=1390,WeatherY=28,WeatherW=90,WeatherH=34,WeatherGap=4;
constexpr float WavesW=228,WavesH=46,WavesX=(1600-WavesW)*.5f,WavesY=16;

template <int32 PointCount, int32 RingCount>
void DrawBadgePolygon(UCanvas& Canvas, const FVector2D& Center, const FVector2D (&Points)[PointCount],
                      const float (&Distances)[RingCount], const FLinearColor (&Colors)[RingCount], FLinearColor CenterColor) {
    FVector2D Normals[PointCount];
    for(int32 I=0;I<PointCount;++I) {
        const FVector2D Edge=(Points[(I+1)%PointCount]-Points[I]).GetSafeNormal();
        Normals[I]=FVector2D(Edge.Y,-Edge.X);
    }
    FVector2D Rings[RingCount][PointCount];
    for(int32 I=0;I<PointCount;++I) {
        const FVector2D& Previous=Normals[(I+PointCount-1)%PointCount];
        const FVector2D& Next=Normals[I];
        const FVector2D Miter=(Previous+Next)/(1+FVector2D::DotProduct(Previous,Next));
        for(int32 Ring=0;Ring<RingCount;++Ring)
            Rings[Ring][I]=Center+Points[I]+Miter*Distances[Ring];
    }

    TArray<FCanvasUVTri> Triangles;
    Triangles.Reserve(PointCount*(2*RingCount-1));
    const auto AddTriangle=[&](const FVector2D& A,const FVector2D& B,const FVector2D& C,
                               const FLinearColor& ColorA,const FLinearColor& ColorB,const FLinearColor& ColorC) {
        FCanvasUVTri& Triangle=Triangles.AddDefaulted_GetRef();
        Triangle.V0_Pos=A;Triangle.V1_Pos=B;Triangle.V2_Pos=C;
        Triangle.V0_Color=ColorA;Triangle.V1_Color=ColorB;Triangle.V2_Color=ColorC;
    };
    for(int32 I=0;I<PointCount;++I) {
        const int32 Next=(I+1)%PointCount;
        AddTriangle(Center,Rings[0][I],Rings[0][Next],CenterColor,Colors[0],Colors[0]);
        for(int32 Ring=0;Ring<RingCount-1;++Ring) {
            const auto& Inner=Rings[Ring];
            const auto& Outer=Rings[Ring+1];
            AddTriangle(Inner[I],Outer[I],Outer[Next],Colors[Ring],Colors[Ring+1],Colors[Ring+1]);
            AddTriangle(Inner[I],Outer[Next],Inner[Next],Colors[Ring],Colors[Ring+1],Colors[Ring]);
        }
    }
    FCanvasTriangleItem Badge(Triangles,GWhiteTexture);
    Badge.BlendMode=SE_BLEND_Translucent;
    Canvas.DrawItem(Badge);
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
    DrawBadgePolygon(Canvas,Center,Points,Distances,Colors,RankHighlight.CopyWithNewOpacity(Opacity));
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

struct FCommandGlyph {
    explicit FCommandGlyph(std::initializer_list<FVector2D> Points) : Contour(Points) {
        verify(FGeomTools2D::TriangulatePoly(Fill,Contour));
    }

    TArray<FVector2D> Contour,Fill;
};

void DrawCommandGlyph(UCanvas& Canvas,const FCommandGlyph& Glyph,const FVector2D& Center,float Size,
                      float Angle,FLinearColor Light,FLinearColor Shade) {
    constexpr float ArtSize=32.f;
    const float Unit=Size/ArtSize;
    const FVector2D Right=FVector2D(1,0).GetRotated(Angle),Down(-Right.Y,Right.X);
    const auto Place=[&](const FVector2D& Point) {
        return Center+(Right*(Point.X-ArtSize*.5f)+Down*(Point.Y-ArtSize*.5f))*Unit;
    };
    const auto Color=[&](const FVector2D& Point){return FMath::Lerp(Light,Shade,float(Point.Y/ArtSize));};
    TArray<FCanvasUVTri> Triangles;
    const int32 Count=Glyph.Contour.Num();
    Triangles.Reserve(Glyph.Fill.Num()/3+4*Count);
    const auto Triangle=[&](FVector2D A,FVector2D B,FVector2D C,FLinearColor CA,FLinearColor CB,FLinearColor CC) {
        FCanvasUVTri& Item=Triangles.AddDefaulted_GetRef();
        Item.V0_Pos=A;Item.V1_Pos=B;Item.V2_Pos=C;
        Item.V0_Color=CA;Item.V1_Color=CB;Item.V2_Color=CC;
    };
    for(int32 I=0;I<Glyph.Fill.Num();I+=3) {
        const FVector2D& A=Glyph.Fill[I];
        const FVector2D& B=Glyph.Fill[I+1];
        const FVector2D& C=Glyph.Fill[I+2];
        Triangle(Place(A),Place(B),Place(C),Color(A),Color(B),Color(C));
    }

    // Use a feather in output pixels so the silhouettes stay readable at low resolution.
    const FLinearColor Stroke(.007f,.015f,.012f),Transparent=Stroke.CopyWithNewOpacity(0.f);
    const float StrokeWidth=FMath::Clamp(Unit,.7f,1.6f);
    struct FIconVertex {FVector2D Face,Edge,Fringe;};
    TArray<FIconVertex,TInlineAllocator<48>> Vertices;
    for(int32 I=0;I<Count;++I) {
        const FVector2D Face=Place(Glyph.Contour[I]);
        const FVector2D A=(Face-Place(Glyph.Contour[(I+Count-1)%Count])).GetSafeNormal();
        const FVector2D B=(Place(Glyph.Contour[(I+1)%Count])-Face).GetSafeNormal();
        const FVector2D Miter=FVector2D(A.Y+B.Y,-A.X-B.X)/FMath::Max(.65,1.+FVector2D::DotProduct(A,B));
        Vertices.Add({Face,Face+Miter*StrokeWidth,Face+Miter*(StrokeWidth+.75f)});
    }
    for(int32 I=0;I<Count;++I) {
        const FIconVertex& A=Vertices[I];
        const FIconVertex& B=Vertices[(I+1)%Count];
        Triangle(A.Face,A.Edge,B.Edge,Stroke,Stroke,Stroke);
        Triangle(A.Face,B.Edge,B.Face,Stroke,Stroke,Stroke);
        Triangle(A.Edge,A.Fringe,B.Fringe,Stroke,Transparent,Transparent);
        Triangle(A.Edge,B.Fringe,B.Edge,Stroke,Transparent,Stroke);
    }
    FCanvasTriangleItem Icon(Triangles,GWhiteTexture);
    Icon.BlendMode=SE_BLEND_Translucent;
    Canvas.DrawItem(Icon);
}
}
void ASiegeHUD::Text(const FString& V,float X,float Y,float Size,FLinearColor C,bool Center) {
    // Rasterize vector glyphs at the final display size instead of enlarging
    // the engine's fixed bitmap font, including at 1440p/4K and fractional DPI.
    const float FontSize=FMath::Max(7.f,FMath::RoundToFloat(Size*Scale*.75f));
    if(!UIFont) {
        UIFont=NewObject<UFont>(this);UIFont->FontCacheType=EFontCacheType::Runtime;
        UIFont->GetMutableInternalCompositeFont()=*FCoreStyle::GetDefaultFont();
    }
    FCanvasTextItem Item(FVector2D(FMath::RoundToFloat(X*Scale),FMath::RoundToFloat(Y*Scale)),
        FText::FromString(V),FSlateFontInfo(UIFont,FontSize,TEXT("Regular")),C);
    Item.bCentreX=Center;Item.EnableShadow(FLinearColor(0,0,0,.35f));Canvas->DrawItem(Item);
}
void ASiegeHUD::Rect(float X,float Y,float W,float H,FLinearColor C){DrawRect(C,X*Scale,Y*Scale,W*Scale,H*Scale);}
void ASiegeHUD::Frame(float X,float Y,float W,float H) {
    const FVector2D Points[]={{X+12,Y},{X+W-12,Y},{X+W,Y+12},{X+W,Y+H-12},
        {X+W-12,Y+H},{X+12,Y+H},{X,Y+H-12},{X,Y+12}};
    TArray<FCanvasUVTri> Triangles;
    for(int32 I=0;I<UE_ARRAY_COUNT(Points);++I) {
        FCanvasUVTri& Triangle=Triangles.AddDefaulted_GetRef();
        Triangle.V0_Pos=FVector2D(X+W*.5f,Y+H*.5f)*Scale;
        Triangle.V1_Pos=Points[I]*Scale;
        Triangle.V2_Pos=Points[(I+1)%UE_ARRAY_COUNT(Points)]*Scale;
        Triangle.V0_Color=Triangle.V1_Color=Triangle.V2_Color=FLinearColor(.020f,.027f,.029f,.98f);
    }
    FCanvasTriangleItem Fill(Triangles,GWhiteTexture);
    Fill.BlendMode=SE_BLEND_Translucent;
    Canvas->DrawItem(Fill);
    for(int32 I=0;I<UE_ARRAY_COUNT(Points);++I) {
        const FVector2D A=Points[I]*Scale,B=Points[(I+1)%UE_ARRAY_COUNT(Points)]*Scale;
        DrawLine(A.X,A.Y,B.X,B.Y,FLinearColor(.10f,.12f,.12f),6*Scale);
        DrawLine(A.X,A.Y,B.X,B.Y,I<4?FLinearColor(.42f,.40f,.30f):FLinearColor(.22f,.26f,.25f),2*Scale);
    }
    Rect(X+16,Y+6,W-32,1,FLinearColor(.60f,.54f,.34f));
    Rect(X+16,Y+H-7,W-32,1,FLinearColor(.12f,.16f,.16f));
}

void ASiegeHUD::CommandIcon(ESiegeTowerCommand Command,const FVector2D& Center,float Size,bool Animated) {
    static const FCommandGlyph Dollar{
        {14,1},{18,1},{18,4},{21,4.5},{24,6},{26,9},{22,11},{20,8.7},{17,8},{14,8},
        {11,9.2},{10.5,11},{12.3,12.7},{16.5,14},{20.8,15.3},{24,17.3},{25.8,20.6},{25.5,23.5},
        {23.5,26.3},{20.4,27.8},{18,28.2},{18,31},{14,31},{14,28.1},{11,27.6},{7.8,26},{5.8,23},
        {10,20.8},{12,23},{15,24},{18,24},{20.5,22.8},{20.9,21.3},{19.4,19.7},{15.4,18.6},
        {11.6,17.4},{8,15.4},{6,12.5},{6.3,9.3},{8,6.5},{11,4.8},{14,4}
    };
    static const FCommandGlyph Wrench{
        {17.2,7.8},{19.6,4.2},{23.6,2.3},{27.5,2.2},{23.4,6.6},{24,9.7},{27.2,10.2},{31,6.3},
        {30.6,11.3},{28.3,14.7},{24.8,16.4},{20.7,16.3},{9.2,28.6},{6.4,30},{3.9,29},
        {2.8,26.7},{3.9,24},{16.8,12.7}
    };
    if(Command==ESiegeTowerCommand::Sell) {
        DrawCommandGlyph(*Canvas,Dollar,Center*Scale,Size*Scale,0.f,
            FLinearColor(.75f,1.f,.62f),FLinearColor(.24f,.75f,.38f));
    } else {
        const float Angle=Animated?float(18.*FMath::Sin(GetWorld()->GetRealTimeSeconds()*2.*PI*1.6)):0.f;
        DrawCommandGlyph(*Canvas,Wrench,Center*Scale,Size*Scale,Angle,
            FLinearColor(1.f,.92f,.65f),FLinearColor(.72f,.49f,.21f));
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
        const float Fraction=Tower.Health/FSiegePad::MaxHealth;
        const float Fill=(Width-2)*Fraction;
        Rect(X,Y,Width,Height,FLinearColor(.015f,.029f,.022f,.98f));
        Rect(X+1,Y+1,Width-2,Height-2,FLinearColor(.047f,.16f,.09f,.94f));
        Rect(X+1,Y+1,Fill,Height-2,FLinearColor(.12f,.52f,.23f));
        Rect(X+1,Y+1,Fill,1,FLinearColor(.42f,.81f,.48f));
        Text(FString::Printf(TEXT("%d%%"),FMath::Clamp(FMath::FloorToInt(Fraction*100),1,99)),
            Screen.X,Y+1,11,FLinearColor::White,true);
        if(Tower.Repairing)CommandIcon(ESiegeTowerCommand::Repair,FVector2D(Screen.X,Y-14),27);
    }
}

void ASiegeHUD::TowerCommandCursor(int32 HoverPad) {
    const ESiegeTowerCommand Command=Game->GetTowerCommand();
    if(Command==ESiegeTowerCommand::Sell) {
        // The tip sits at the actual click location, below the dollar sign.
        const FVector2D Tip=Mouse*Scale;
        FCanvasTriangleItem Arrow(Tip,Tip+FVector2D(1,14)*Scale,Tip+FVector2D(11,8)*Scale,GWhiteTexture);
        Arrow.SetColor(Ivory);
        Canvas->DrawItem(Arrow);
        CommandIcon(Command,Mouse+FVector2D(5,-15),26);
    } else {
        CommandIcon(Command,Mouse,36,true);
    }
    if(!Game->Pads.IsValidIndex(HoverPad)||Game->Pads[HoverPad].Kind<0)return;
    const FSiegePad& Tower=Game->Pads[HoverPad];
    FString Label;
    FLinearColor Color=Ivory;
    if(Command==ESiegeTowerCommand::Sell) {
        Label=FString::Printf(TEXT("Продать за $%d"),Game->SaleRefund(Tower));
        Color=CommandGreen;
    } else if(Tower.Repairing) {
        Label=TEXT("Башня ремонтируется");
    } else if(Tower.Health>=FSiegePad::MaxHealth) {
        Label=TEXT("Ремонт не требуется");
    } else {
        const int32 Cost=Game->RepairCost(Tower);
        if(!Game->CanAfford(Cost))Color=FLinearColor(1,.43f,.35f);
        Label=FString::Printf(TEXT("Ремонт $%d · %.1f с"),Cost,FMath::Max(.1f,Game->RepairSeconds(Tower)));
    }
    const float X=FMath::Clamp(float(Mouse.X)+24,8.f,1390.f);
    const float Y=FMath::Clamp(float(Mouse.Y)+20,8.f,Canvas->ClipY/Scale-30.f);
    Rect(X,Y,196,25,Panel);
    Text(Label,X+9,Y+5,12,Color);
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
    // Techfront resource_bar.rcss: a 280x110 frame with 16px nine-patch borders.
    // Keep the corners intact when adapting its two rows for base HP and dollars.
    if(Game->ResourceFrame) {
        const float XS[]={X,X+16,X+W-16,X+W},YS[]={Y,Y+16,Y+H-16,Y+H};
        const float U[]={0,16.f/280,264.f/280,1},V[]={0,16.f/110,94.f/110,1};
        for(int32 Row=0;Row<3;++Row)for(int32 Col=0;Col<3;++Col)
            DrawTexture(Game->ResourceFrame,XS[Col]*Scale,YS[Row]*Scale,(XS[Col+1]-XS[Col])*Scale,(YS[Row+1]-YS[Row])*Scale,
                U[Col],V[Row],U[Col+1]-U[Col],V[Row+1]-V[Row],FLinearColor::White,BLEND_Translucent);
    } else Rect(X,Y,W,H,Panel);

    const float Health=FMath::Clamp(Game->Lives/float(ASiegeGameMode::MaxLives),0.f,1.f);
    const FLinearColor HP=Health<=.3f?FLinearColor(1,.28f,.28f):Health<=.6f?FLinearColor(.96f,.87f,.34f):FLinearColor(.40f,.89f,.40f);
    const FLinearColor ResourceGold(1,.75f,.34f),Label(.60f,.69f,.74f);
    Text(TEXT("HP БАЗЫ"),X+16,Y+12,11,Label);
    Text(FString::Printf(TEXT("%d / %d"),Game->Lives,ASiegeGameMode::MaxLives),X+164,Y+10,15,HP);
    Rect(X+16,Y+32,W-32,7,FLinearColor(.025f,.045f,.055f));
    Rect(X+17,Y+33,(W-34)*Health,5,HP);
    if(Health>0)Rect(X+17,Y+33,(W-34)*Health,1,FLinearColor(.8f,1,.85f,.55f));
    Rect(X+16,Y+46,W-32,1,FLinearColor(.32f,.39f,.43f));
    Text(TEXT("РЕСУРСЫ В ДОЛЛАРАХ"),X+16,Y+57,10,Label);
    const FString Balance=Game->UsesTestRules()?TEXT("$∞"):FString::Printf(TEXT("$%d"),Game->Gold);
    Text(Balance,X+164,Y+53,17,ResourceGold);
}
bool ASiegeHUD::Button(const FString& Label,float X,float Y,float W,float H,bool Active) {
    bool Hover=Mouse.X>=X&&Mouse.X<=X+W&&Mouse.Y>=Y&&Mouse.Y<=Y+H;
    Rect(X,Y,W,H,Active?FLinearColor(.12f,.22f,.18f,.98f):Hover?FLinearColor(.08f,.13f,.11f,.98f):Panel);
    Rect(X,Y,W,1,Active?Gold:EdgeColor);Rect(X,Y+H-1,W,1,Active?Gold:EdgeColor);
    Rect(X,Y,1,H,Active?Gold:EdgeColor);Rect(X+W-1,Y,1,H,Active?Gold:EdgeColor);
    Text(Label,X+14,Y+H*.5f-8,14,Active?Gold:Ivory);
    return Hover&&WasClick;
}
void ASiegeHUD::Ring(FVector P,float Radius,FLinearColor C,float Thickness) {
    FVector2D Previous=FVector2D::ZeroVector;bool Has=false;
    for(int32 I=0;I<=48;++I) {
        float A=I*2*PI/48;FVector2D Screen;
        if(PlayerOwner->ProjectWorldLocationToScreen(P+FVector(FMath::Cos(A)*Radius,FMath::Sin(A)*Radius,3),Screen)) {
            if(Has)DrawLine(Previous.X,Previous.Y,Screen.X,Screen.Y,C,Thickness*Scale);Previous=Screen;Has=true;
        }
    }
}
void ASiegeHUD::DrawHUD() {
    Super::DrawHUD();if(!Canvas||!PlayerOwner)return;
    Game=Cast<ASiegeGameMode>(GetWorld()->GetAuthGameMode());if(!Game)return;
    Scale=Canvas->ClipX/1600.f;float H=Canvas->ClipY/Scale;
    if(!Game->ReadyToPlay) {
        // Populate the runtime font atlases behind the loading screen, so
        // opening a menu never reveals partially uploaded letters or digits.
        const FString Glyphs=TEXT("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 АБВГДЕЁЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯабвгдеёжзийклмнопрстуфхцчшщъыьэюя /+$%-×∞—·:.,[]()");
        for(float Size:{8.f,9.f,10.f,11.f,12.f,13.f,14.f,15.f,16.f,17.f,18.f,21.f,22.f,29.f,30.f})
            Text(Glyphs,0,-100,Size,Ivory);
        Rect(0,0,1600,H,FLinearColor(.012f,.020f,.025f,1));
        Text(TEXT("VERDANT SIEGE"),800,H*.5f-55,30,Ivory,true);
        Rect(680,H*.5f-8,240,1,EdgeColor);
        Text(TEXT("Загрузка"),800,H*.5f+16,18,Ivory,true);
        Text(Game->LoadingStatus,800,H*.5f+49,13,Muted,true);
        return;
    }
    VeteranMarkers();
    if(Game->DesignPhoto)return;
    float MX=-100,MY=-100;bool HasMouse=PlayerOwner->GetMousePosition(MX,MY);Mouse=FVector2D(MX/Scale,MY/Scale);WasClick=PlayerOwner->WasInputKeyJustPressed(EKeys::LeftMouseButton);
    if(Game->PreviewPointer.X>=0){MX=Game->PreviewPointer.X;MY=Game->PreviewPointer.Y;HasMouse=true;Mouse=Game->PreviewPointer/Scale;WasClick=Game->PreviewClick;Game->PreviewClick=false;}
    const bool MenuClick=WasClick;
    if(Game->MenuOpen){WasClick=false;HasMouse=false;}
    const float Bottom=H-172;
    constexpr float BuildX=24;
    // Fit the strip to the reference height and keep it inside narrow viewports.
    const float BuildScale=FMath::Min(1.f,H/900.f);
    const float BuildY=H-172*BuildScale;
    const float BuildW=574*BuildScale,BuildH=148*BuildScale;
    constexpr float CommandsX=24,CommandsW=124,CommandsH=80,CommandTileW=48,CommandTileH=45;
    constexpr float CommandFooterH=13,CommandArtH=CommandTileH-CommandFooterH-1;
    const float CommandsY=FMath::Max(ResourceY+ResourceH+18,FMath::Min(H*.45f,BuildY-308.f));
    const float CommandTileY=CommandsY+25;
    const ESiegeTowerCommand Commands[]={ESiegeTowerCommand::Sell,ESiegeTowerCommand::Repair};
    const TCHAR* CommandLabels[]={TEXT("Продать"),TEXT("Ремонт")};
    const float CommandTileX[]={CommandsX+11,CommandsX+65};
    const bool OverCommands=Mouse.X>=CommandsX&&Mouse.X<CommandsX+CommandsW&&Mouse.Y>=CommandsY&&Mouse.Y<CommandsY+CommandsH;
    int32 HoverCommand=INDEX_NONE;
    for(int32 I=0;I<UE_ARRAY_COUNT(Commands);++I) {
        if(Mouse.X>=CommandTileX[I]&&Mouse.X<CommandTileX[I]+CommandTileW&&
           Mouse.Y>=CommandTileY&&Mouse.Y<CommandTileY+CommandTileH)HoverCommand=I;
    }
    const bool OverResources=Mouse.X>=ResourceX&&Mouse.X<=ResourceX+ResourceW&&Mouse.Y>=ResourceY&&Mouse.Y<=ResourceY+ResourceH;
    const bool OverWeather=Mouse.X>=WeatherX&&Mouse.X<=WeatherX+2*WeatherW+WeatherGap
        &&Mouse.Y>=WeatherY&&Mouse.Y<=WeatherY+WeatherH;
    const bool OverBuild=Mouse.X>=BuildX&&Mouse.X<BuildX+BuildW&&Mouse.Y>=BuildY&&Mouse.Y<BuildY+BuildH;
    const bool OverWaves=!Game->Stress&&Mouse.X>=WavesX&&Mouse.X<=WavesX+WavesW&&Mouse.Y>=WavesY&&Mouse.Y<=WavesY+WavesH;
    bool OverUI=(Game->Selected>=0&&Mouse.X>=620&&Mouse.X<=1228&&Mouse.Y>=Bottom&&Mouse.Y<=Bottom+148)||OverResources||OverWeather||OverBuild||OverWaves||OverCommands
        ||(Mouse.X>=1252&&Mouse.X<=1574&&Mouse.Y>=H-145&&Mouse.Y<=H-18);
    Game->UpdatePlacement(FVector2D(MX,MY),HasMouse&&!OverUI);
    const int32 HoverPad=!HasMouse||OverUI?INDEX_NONE:Game->BuildKind>=0?Game->PlacementPad:Game->FindPadAtScreen(FVector2D(MX,MY),8);
    const FKeyState* LeftMouse=PlayerOwner->PlayerInput?PlayerOwner->PlayerInput->GetKeyState(EKeys::LeftMouseButton):nullptr;
    const bool DoubleClick=HasMouse&&Game->PreviewPointer.X<0&&LeftMouse&&!LeftMouse->EventCounts[IE_DoubleClick].IsEmpty();
    if((WasClick||DoubleClick)&&HoverCommand!=INDEX_NONE&&!Game->Finished) {
        const ESiegeTowerCommand Command=Commands[HoverCommand];
        Game->SetTowerCommand(Game->GetTowerCommand()==Command?ESiegeTowerCommand::None:Command);
    } else if(WasClick&&Game->GetTowerCommand()!=ESiegeTowerCommand::None) {
        Game->ApplyTowerCommand(HoverPad);
        if(!OverUI)WasClick=false;
    }
    if(Game->Pads.IsValidIndex(Game->Selected)&&Game->Pads[Game->Selected].Kind>=0) {
        auto& P=Game->Pads[Game->Selected];float Range=ASiegeGameMode::TowerRange(P.Kind,P.Level);
        Ring(P.Position,Range,FLinearColor(.31f,.75f,.65f,.26f),1);
    }
    for(int32 I=0;I<Game->Pads.Num();++I) {
        const auto& P=Game->Pads[I];bool Selected=Game->Selected==I,Hover=HoverPad==I;
        const bool CommandTarget=Game->GetTowerCommand()!=ESiegeTowerCommand::None;
        if(Selected||(Hover&&(!CommandTarget||P.Kind>=0))||(Game->BuildKind>=0&&P.Kind<0)) {
            FLinearColor Outline=Selected?Gold:Game->BuildKind>=0?(Hover?(Game->PlacementValid?FLinearColor(.1f,1,.3f):FLinearColor(1,.12f,.08f)):FLinearColor(.2f,.75f,.4f,.35f)):Ivory;
            for(int32 Side=0;Side<4;++Side) {
                const FVector Corners[]={FVector(-102,-102,25),FVector(102,-102,25),FVector(102,102,25),FVector(-102,102,25)};
                FVector2D A,B;PlayerOwner->ProjectWorldLocationToScreen(P.Position+Corners[Side],A);PlayerOwner->ProjectWorldLocationToScreen(P.Position+Corners[(Side+1)%4],B);
                DrawLine(A.X,A.Y,B.X,B.Y,Outline,(Selected||Hover?2:1)*Scale);
            }
        }
    }
    if(Game->PlacementVisible) {
        FLinearColor Color=Game->PlacementValid?FLinearColor(.1f,1,.3f):FLinearColor(1,.18f,.12f);
        Ring(Game->PlacementPosition,ASiegeGameMode::TowerRange(Game->BuildKind),FLinearColor(Color.R,Color.G,Color.B,.22f),1);
        const TCHAR* Hint=Game->PlacementValid?TEXT("ЛКМ — построить"):Game->PlacementPad<0?TEXT("Нужна свободная платформа"):Game->Pads[Game->PlacementPad].Kind>=0?TEXT("Платформа занята"):TEXT("Недостаточно долларов");
        float X=FMath::Clamp(float(Mouse.X+22),8.f,1310.f),Y=FMath::Clamp(float(Mouse.Y+26),8.f,H-70);
        Rect(X-8,Y-5,280,28,FLinearColor(.02f,.03f,.025f,.9f));Text(Hint,X,Y,11,Color);
    }
    TowerStatusBars();
    for(const FSiegeNumber& Number:Game->Numbers) {
        FVector2D Screen;
        const bool bHitProjected=PlayerOwner->ProjectWorldLocationToScreen(Number.Position,Screen);
        const float Rise=Number.Age*32.f;
        if(Number.Damage>0&&bHitProjected&&Number.Age<FSiegeNumber::DamageDuration) {
            const float Opacity=FMath::Min(1.f,(FSiegeNumber::DamageDuration-Number.Age)*3.f);
            Text(FString::FromInt(Number.Damage),Screen.X/Scale,Screen.Y/Scale-Rise,10,FLinearColor(1,.88f,.56f,Opacity),true);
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
    if(Button(TEXT("ДЕНЬ"),WeatherX,WeatherY,WeatherW,WeatherH,!bRain))Game->SetRainyWeather(false);
    if(Button(TEXT("ДОЖДЬ"),WeatherX+WeatherW+WeatherGap,WeatherY,WeatherW,WeatherH,bRain))Game->SetRainyWeather(true);

    if(!Game->Stress) {
        Frame(WavesX,WavesY,WavesW,WavesH);
        Text(FString::Printf(TEXT("ОСТАЛОСЬ ВОЛН  %d"),Game->WavesLeft()),800,WavesY+14,17,Ivory,true);
    }
    Frame(BuildX,BuildY,BuildW,BuildH);
    Rect(BuildX+17*BuildScale,BuildY+17*BuildScale,3*BuildScale,15*BuildScale,Gold);
    Text(TEXT("СТРОИТЕЛЬСТВО"),BuildX+28*BuildScale,BuildY+17*BuildScale,13*BuildScale,Ivory);
    Text(TEXT("ОБОРОНА"),BuildX+470*BuildScale,BuildY+19*BuildScale,10*BuildScale,Muted);
    Rect(BuildX+17*BuildScale,BuildY+40*BuildScale,BuildW-34*BuildScale,BuildScale,EdgeColor);
    int32 HoverBuild=-1;
    const float Tile=60*BuildScale,Footer=19*BuildScale,ArtSize=Tile-2*BuildScale;
    const float CardY=BuildY+49*BuildScale;
    for(int32 I=0;I<ASiegeGameMode::TowerTypes;++I) {
        const float X=BuildX+(13+I*61)*BuildScale;
        const bool Hover=Mouse.X>=X&&Mouse.X<X+Tile&&Mouse.Y>=CardY&&Mouse.Y<CardY+Tile+Footer;
        if(Hover)HoverBuild=I;
        const bool Selected=Game->BuildKind==I;
        const FLinearColor Border=Selected?Cyan:Hover?Ivory:FLinearColor(.34f,.38f,.36f);
        Rect(X,CardY,Tile,Tile+Footer,Border);
        DrawTexture(Game->BuildPortraits[I],(X+BuildScale)*Scale,(CardY+BuildScale)*Scale,
            ArtSize*Scale,ArtSize*Scale,0,0,1,1,FLinearColor::White,BLEND_Opaque);
        Rect(X+BuildScale,CardY+Tile,ArtSize,Footer-BuildScale,
            Selected?FLinearColor(.035f,.10f,.10f):FLinearColor(.023f,.029f,.028f));
        const float LabelY=CardY+Tile+3*BuildScale;
        Text(FString::Printf(TEXT("$%d"),ASiegeGameMode::TowerCost(I)),X+5*BuildScale,LabelY,11*BuildScale,Gold);
        Text(FString::FromInt(I+1),X+46*BuildScale,LabelY,11*BuildScale,Selected?Cyan:Muted,true);
        if(Hover&&WasClick)Game->BeginPlacement(I);
    }
    if(Game->Pads.IsValidIndex(Game->Selected)&&Game->Pads[Game->Selected].Kind>=0) {
        auto& P=Game->Pads[Game->Selected];const auto& Spec=ASiegeGameMode::TowerSpec(P.Kind);
        const float X=620,Y=Bottom;Frame(X,Y,608,148);
        Text(Spec.Name,X+18,Y+15,14,Ivory);
        Text(FString::Printf(TEXT("УЛУЧШЕНИЯ  %d / 3"),P.Level-1),X+380,Y+17,11,Spec.Color);
        Rect(X+18,Y+40,572,1,EdgeColor);
        const float Damage=ASiegeGameMode::TowerDamage(P),Reload=ASiegeGameMode::TowerReload(P.Kind,P.Level);
        const TCHAR* Bonus=ASiegeGameMode::IsVeteran(P)?TEXT(" (+30%)"):TEXT("");
        const bool bFlamethrower=P.Kind==ASiegeGameMode::FlamethrowerTower;
        const FString DamageText=bFlamethrower?
            FString::Printf(TEXT("Урон %.0f%s каждые %.2f с"),Damage,Bonus,Reload):ASiegeGameMode::IsSustainedLaserTower(P.Kind)?
            FString::Printf(TEXT("Урон %.0f%s за 4 с   ·   Перезарядка %.2f с"),Damage,Bonus,Reload):
            FString::Printf(TEXT("Урон %.0f%s   ·   %.2f с / выстрел"),Damage,Bonus,Reload);
        Text(DamageText,X+18,Y+54,12,Ivory);
        Text(FString::Printf(TEXT("Дальность %.0f   ·   %s"),ASiegeGameMode::TowerRange(P.Kind,P.Level),P.Kind==3?TEXT("Только воздух"):bFlamethrower?TEXT("Конус огня"):Spec.Splash>0?TEXT("По площади"):TEXT("Одна цель")),X+18,Y+78,11,Muted);
        if(P.Level<ASiegeGameMode::MaxTowerLevel) {
            const int32 Price=ASiegeGameMode::UpgradeCost(P.Level);
            if(Button(FString::Printf(TEXT("УЛУЧШИТЬ  [U]   $%d"),Price),X+330,Y+103,260,32,Game->CanAfford(Price)))Game->Upgrade(Game->Selected);
        } else Text(TEXT("МАКСИМАЛЬНОЕ УЛУЧШЕНИЕ"),X+330,Y+112,10,Gold);
        Text(ASiegeGameMode::IsVeteran(P)?TEXT("ВЕТЕРАН  ·  УРОН +30%"):FString::Printf(TEXT("Ветеранство: %d / %d убийств"),P.Experience,ASiegeGameMode::VeteranKills),X+18,Y+113,10,ASiegeGameMode::IsVeteran(P)?Gold:Muted);
    }
    if(Button(Game->Paused?TEXT("ПРОДОЛЖИТЬ"):TEXT("ПАУЗА  [P]"),1252,H-145,156,34,Game->Paused))Game->SetPaused(!Game->Paused);
    if(Button(FString::Printf(TEXT("×%.0f  [F]"),Game->Speed),1418,H-145,156,34))Game->SetSpeed();
    if(!Game->Finished&&!Game->Stress&&Game->Wave==0)
        Text(FString::Printf(TEXT("ДО ПЕРВОЙ ВОЛНЫ  %d С"),FMath::CeilToInt(Game->TimeUntilFirstWave())),1264,H-82,13,Ivory);
    Text(FString::Printf(TEXT("ВРАГИ  %d    ПОБЕЖДЕНО  %d"),Game->Alive,Game->Kills),1264,H-37,11,Muted);
    Text(TEXT("КРАЙ ЭКРАНА / СКМ — СДВИГ    КОЛЕСО — МАСШТАБ    Q/E — ПОВОРОТ    PGUP/PGDN — НАКЛОН"),620,H-25,9,Muted);
    if(Game->BuildKind>=0)Text(TEXT("ЛКМ — ПОСТРОИТЬ    ПКМ — ОТМЕНА    1—9 — БАШНЯ    ESC — МЕНЮ"),620,H-47,10,Ivory);
    if(Game->PreviewTooltip>=0)HoverBuild=Game->PreviewTooltip;
    if(HoverBuild>=0&&HoverBuild<ASiegeGameMode::TowerTypes) {
        int32 I=HoverBuild;const auto& Spec=ASiegeGameMode::TowerSpec(I);
        float X=BuildX+12,Y=BuildY-210;Frame(X,Y,470,198);
        Text(Spec.Name,X+20,Y+17,15,Ivory);Rect(X+18,Y+44,434,1,EdgeColor);
        Text(I==3?TEXT("Только воздушные цели"):TEXT("Наземные цели"),X+20,Y+57,11,Spec.Color);
        Text(Spec.Description,X+20,Y+80,10,Ivory);
        if(I==ASiegeGameMode::FlamethrowerTower) {
            Text(FString::Printf(TEXT("Урон %.0f каждые %.2f с"),Spec.Damage,Spec.Reload),X+20,Y+108,12,Ivory);
            Text(TEXT("Поражает несколько целей одной струёй"),X+20,Y+132,11,Muted);
        } else if(ASiegeGameMode::IsSustainedLaserTower(I)) {
            Text(FString::Printf(TEXT("Урон %.0f за 4 с   ·   Перезарядка %.2f с"),Spec.Damage,Spec.Reload),X+20,Y+108,12,Ivory);
            Text(TEXT("После гибели пехотинца луч переходит на следующего"),X+20,Y+132,11,Muted);
        } else {
            Text(FString::Printf(TEXT("Урон: %.0f    ·    Выстрел: %.2f с"),Spec.Damage,Spec.Reload),X+20,Y+108,12,Ivory);
            Text(Spec.Splash>0?FString::Printf(TEXT("Радиус поражения: %.0f"),Spec.Splash):TEXT("Без урона соседним целям"),X+20,Y+132,11,Muted);
        }
        Text(FString::Printf(TEXT("Дальность: %.0f    ·    Цена: $%d"),Spec.Range,Spec.Cost),X+20,Y+158,12,Gold);
        Text(TEXT("Базовая башня + 3 улучшения через выбор и [U]"),X+20,Y+180,9,Muted);
    }
    Frame(CommandsX,CommandsY,CommandsW,CommandsH);
    Text(TEXT("КОМАНДЫ"),CommandsX+CommandsW*.5f,CommandsY+10,11,Ivory,true);
    for(int32 I=0;I<UE_ARRAY_COUNT(Commands);++I) {
        const float X=CommandTileX[I],CenterX=X+CommandTileW*.5f;
        const bool Active=Game->GetTowerCommand()==Commands[I];
        const bool Hover=HoverCommand==I&&!Game->MenuOpen&&!Game->Finished;
        Rect(X,CommandTileY,CommandTileW,CommandTileH,Active?Cyan:Hover?Ivory:EdgeColor);
        Rect(X+1,CommandTileY+1,CommandTileW-2,CommandArtH,
            Active?FLinearColor(.042f,.12f,.12f):FLinearColor(.033f,.046f,.043f));
        const float FooterY=CommandTileY+1+CommandArtH;
        Rect(X+1,FooterY,CommandTileW-2,CommandFooterH-1,FLinearColor(.020f,.026f,.025f));
        Rect(X+1,FooterY,CommandTileW-2,1,EdgeColor);
        CommandIcon(Commands[I],FVector2D(CenterX,CommandTileY+1+CommandArtH*.5f),CommandArtH-3);
        Text(CommandLabels[I],CenterX,FooterY+1,10,Active?Cyan:Ivory,true);
    }
    if(Game->NoticeTime>0) {
        Rect(598,H-216,630,34,FLinearColor(.025f,.042f,.03f,.88f));Text(Game->Notice,610,H-206,10,Ivory);
    }
    if(Game->Stress)Text(TEXT("F9: ПРОВЕРКА 8000 СОЛДАТ  /  R: ВЕРНУТЬСЯ К ИГРЕ"),520,164,12,Gold);
    if(Game->Finished) {
        Rect(460,H*.37f,680,168,Panel);Rect(460,H*.37f,680,2,Gold);
        Text(Game->Lives>0?TEXT("ПРОХОД УДЕРЖАН"):TEXT("ОБОРОНА ПРОРВАНА"),500,H*.37f+30,29,Ivory);
        Text(FString::Printf(TEXT("Побеждено солдат: %d"),Game->Kills),500,H*.37f+81,16,Gold);
        if(Button(TEXT("НАЧАТЬ ЗАНОВО  [R]"),500,H*.37f+115,300,34))Game->Reset();
    }
    OverUI|=HoverBuild>=0;
    if(WasClick&&!OverUI&&!Game->Finished) {
        if(Game->BuildKind>=0)Game->ConfirmPlacement();
        else Game->Selected=Game->Pads.IsValidIndex(HoverPad)&&Game->Pads[HoverPad].Kind>=0?HoverPad:-1;
    }
    if(WasClick)Game->UpdatePlacement(FVector2D(MX,MY),HasMouse&&!OverUI);
    if(HasMouse&&Game->GetTowerCommand()!=ESiegeTowerCommand::None)TowerCommandCursor(HoverPad);
    if(Game->MenuOpen){WasClick=MenuClick;EscapeMenu(H);}
}
