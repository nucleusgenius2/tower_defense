#include "SiegeWorld.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "CanvasItem.h"
#include "Engine/Texture2D.h"
#include "RenderUtils.h"
#include "Styling/CoreStyle.h"
#include "Engine/Font.h"

namespace {
const FLinearColor Ivory(.90f,.88f,.76f,1),Muted(.45f,.53f,.48f,1),Gold(.78f,.59f,.27f,1),Cyan(.25f,.76f,.78f,1);
const FLinearColor Panel(.018f,.030f,.028f,.95f),EdgeColor(.19f,.25f,.21f,1);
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
        const FString Glyphs=TEXT("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 АБВГДЕЁЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯабвгдеёжзийклмнопрстуфхцчшщъыьэюя /+$-×∞—·:.,[]()");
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
    const bool OverResources=Mouse.X>=ResourceX&&Mouse.X<=ResourceX+ResourceW&&Mouse.Y>=ResourceY&&Mouse.Y<=ResourceY+ResourceH;
    const bool OverWeather=Mouse.X>=WeatherX&&Mouse.X<=WeatherX+2*WeatherW+WeatherGap
        &&Mouse.Y>=WeatherY&&Mouse.Y<=WeatherY+WeatherH;
    const bool OverBuild=Mouse.X>=BuildX&&Mouse.X<BuildX+BuildW&&Mouse.Y>=BuildY&&Mouse.Y<BuildY+BuildH;
    const bool OverWaves=!Game->Stress&&Mouse.X>=WavesX&&Mouse.X<=WavesX+WavesW&&Mouse.Y>=WavesY&&Mouse.Y<=WavesY+WavesH;
    bool OverUI=(Game->Selected>=0&&Mouse.X>=620&&Mouse.X<=1228&&Mouse.Y>=Bottom&&Mouse.Y<=Bottom+148)||OverResources||OverWeather||OverBuild||OverWaves
        ||(Mouse.X>=1252&&Mouse.X<=1574&&Mouse.Y>=H-145&&Mouse.Y<=H-18);
    Game->UpdatePlacement(FVector2D(MX,MY),HasMouse&&!OverUI);
    int32 HoverPad=Game->BuildKind>=0?Game->PlacementPad:Game->FindPadAtScreen(FVector2D(MX,MY),8);
    if(OverUI)HoverPad=-1;
    if(Game->Pads.IsValidIndex(Game->Selected)&&Game->Pads[Game->Selected].Kind>=0) {
        auto& P=Game->Pads[Game->Selected];float Range=ASiegeGameMode::TowerRange(P.Kind,P.Level);
        Ring(P.Position,Range,FLinearColor(.31f,.75f,.65f,.26f),1);
    }
    for(int32 I=0;I<Game->Pads.Num();++I) {
        const auto& P=Game->Pads[I];bool Selected=Game->Selected==I,Hover=HoverPad==I;
        if(Selected||Hover||(Game->BuildKind>=0&&P.Kind<0)) {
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
    for(const FSiegeNumber& Number:Game->Numbers) {
        FVector2D Screen;
        const bool bHitProjected=PlayerOwner->ProjectWorldLocationToScreen(Number.Position,Screen);
        const float Rise=Number.Age*32.f;
        if(bHitProjected&&Number.Age<FSiegeNumber::DamageDuration) {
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
        Text(FString::Printf(TEXT("+$%d"),Number.Reward),Screen.X/Scale,Screen.Y/Scale-Rise-38.f,17,FLinearColor(.39f,1.f,.48f,Opacity),true);
    }

    ResourceBar();
    const bool bRain=Game->IsRainyWeather();
    if(Button(TEXT("ДЕНЬ"),WeatherX,WeatherY,WeatherW,WeatherH,!bRain))Game->SetRainyWeather(false);
    if(Button(TEXT("ДОЖДЬ"),WeatherX+WeatherW+WeatherGap,WeatherY,WeatherW,WeatherH,bRain))Game->SetRainyWeather(true);

    auto Frame=[&](float X,float Y,float W,float HH) {
        FVector2D P[8]={{X+12,Y},{X+W-12,Y},{X+W,Y+12},{X+W,Y+HH-12},{X+W-12,Y+HH},{X+12,Y+HH},{X,Y+HH-12},{X,Y+12}};
        TArray<FCanvasUVTri> Tri;for(int32 J=0;J<8;++J){FCanvasUVTri T;T.V0_Pos=FVector2D(X+W*.5f,Y+HH*.5f)*Scale;T.V1_Pos=P[J]*Scale;T.V2_Pos=P[(J+1)%8]*Scale;T.V0_Color=T.V1_Color=T.V2_Color=FLinearColor(.020f,.027f,.029f,.98f);Tri.Add(T);}
        FCanvasTriangleItem Fill(Tri,GWhiteTexture);Fill.BlendMode=SE_BLEND_Translucent;Canvas->DrawItem(Fill);
        for(int32 J=0;J<8;++J){auto A=P[J]*Scale,B=P[(J+1)%8]*Scale;DrawLine(A.X,A.Y,B.X,B.Y,FLinearColor(.10f,.12f,.12f),6*Scale);DrawLine(A.X,A.Y,B.X,B.Y,J<4?FLinearColor(.42f,.40f,.30f):FLinearColor(.22f,.26f,.25f),2*Scale);}
        Rect(X+16,Y+6,W-32,1,FLinearColor(.60f,.54f,.34f));Rect(X+16,Y+HH-7,W-32,1,FLinearColor(.12f,.16f,.16f));
    };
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
            const int32 Price=100*P.Level;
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
    if(Game->MenuOpen){WasClick=MenuClick;EscapeMenu(H);}
}
