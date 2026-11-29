#include "SiegeWorld.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "GameFramework/PlayerController.h"
#include "CanvasItem.h"
#include "Engine/Texture2D.h"
#include "RenderUtils.h"

namespace {
const FLinearColor Ivory(.90f,.88f,.76f,1),Muted(.45f,.53f,.48f,1),Gold(.78f,.59f,.27f,1),Cyan(.25f,.76f,.78f,1);
const FLinearColor Panel(.018f,.030f,.028f,.95f),EdgeColor(.19f,.25f,.21f,1);
constexpr float ResourceX=18,ResourceY=16,ResourceW=300,ResourceH=132;
}
void ASiegeHUD::Text(const FString& V,float X,float Y,float Size,FLinearColor C) {
    FCanvasTextItem Item(FVector2D(X*Scale,Y*Scale),FText::FromString(V),GEngine->GetMediumFont(),C);
    Item.Scale=FVector2D(Size/12*Scale);Item.EnableShadow(FLinearColor(0,0,0,.6f));Canvas->DrawItem(Item);
}
void ASiegeHUD::Rect(float X,float Y,float W,float H,FLinearColor C){DrawRect(C,X*Scale,Y*Scale,W*Scale,H*Scale);}
void ASiegeHUD::ResourceBar() {
    const float X=ResourceX,Y=ResourceY,W=ResourceW,H=ResourceH;
    // Techfront resource_bar.rcss: a 280x110 frame with 16px nine-patch borders.
    // Keep the corners intact when adapting its two rows for base HP and gold.
    if(Game->ResourceFrame) {
        const float XS[]={X,X+16,X+W-16,X+W},YS[]={Y,Y+16,Y+H-16,Y+H};
        const float U[]={0,16.f/280,264.f/280,1},V[]={0,16.f/110,94.f/110,1};
        for(int32 Row=0;Row<3;++Row)for(int32 Col=0;Col<3;++Col)
            DrawTexture(Game->ResourceFrame,XS[Col]*Scale,YS[Row]*Scale,(XS[Col+1]-XS[Col])*Scale,(YS[Row+1]-YS[Row])*Scale,
                U[Col],V[Row],U[Col+1]-U[Col],V[Row+1]-V[Row],FLinearColor::White,BLEND_Translucent);
    } else Rect(X,Y,W,H,Panel);

    const float Health=Game->Stress?1.f:FMath::Clamp(Game->Lives/float(ASiegeGameMode::MaxLives),0.f,1.f);
    const FLinearColor HP=Health<=.3f?FLinearColor(1,.28f,.28f):Health<=.6f?FLinearColor(.96f,.87f,.34f):FLinearColor(.40f,.89f,.40f);
    const FLinearColor ResourceGold(1,.75f,.34f),Label(.60f,.69f,.74f);
    Text(TEXT("HP БАЗЫ"),X+17,Y+15,11,Label);
    const FString HPText=Game->Stress?TEXT("∞"):FString::Printf(TEXT("%d / %d"),Game->Lives,ASiegeGameMode::MaxLives);
    Text(HPText,X+188,Y+12,16,HP);
    Rect(X+17,Y+39,W-34,9,FLinearColor(.025f,.045f,.055f));
    Rect(X+18,Y+40,(W-36)*Health,7,HP);
    if(Health>0)Rect(X+18,Y+40,(W-36)*Health,1,FLinearColor(.8f,1,.85f,.55f));
    Rect(X+16,Y+61,W-32,1,FLinearColor(.32f,.39f,.43f));
    Rect(X+16,Y+62,W-32,1,FLinearColor(.045f,.075f,.09f));
    Text(TEXT("РЕСУРСЫ"),X+17,Y+73,10,Label);
    Text(FString::FromInt(Game->Gold),X+17,Y+91,21,ResourceGold);
    Text(FString::Printf(TEXT("+%d / убийство"),ASiegeGameMode::KillReward),X+144,Y+97,11,ResourceGold);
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
    if(Game->DesignPhoto)return;
    Scale=Canvas->ClipX/1600.f;float H=Canvas->ClipY/Scale;
    float MX=-100,MY=-100;bool HasMouse=PlayerOwner->GetMousePosition(MX,MY);Mouse=FVector2D(MX/Scale,MY/Scale);WasClick=PlayerOwner->WasInputKeyJustPressed(EKeys::LeftMouseButton);
    if(Game->PreviewPointer.X>=0){MX=Game->PreviewPointer.X;MY=Game->PreviewPointer.Y;HasMouse=true;Mouse=Game->PreviewPointer/Scale;WasClick=false;}
    float Bottom=H-172,PanelX=24,PanelW=448;
    const bool OverResources=Mouse.X>=ResourceX&&Mouse.X<=ResourceX+ResourceW&&Mouse.Y>=ResourceY&&Mouse.Y<=ResourceY+ResourceH;
    bool OverUI=OverResources||(Mouse.Y>=Bottom&&Mouse.X>=PanelX&&Mouse.X<=PanelX+PanelW)
        ||(Mouse.X>=1252&&Mouse.X<=1574&&Mouse.Y>=H-170&&Mouse.Y<=H-18);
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
        const TCHAR* Hint=Game->PlacementValid?TEXT("ЛКМ — построить"):Game->PlacementPad<0?TEXT("Нужна свободная платформа"):Game->Pads[Game->PlacementPad].Kind>=0?TEXT("Платформа занята"):TEXT("Недостаточно золота");
        float X=FMath::Clamp(float(Mouse.X+22),8.f,1310.f),Y=FMath::Clamp(float(Mouse.Y+26),8.f,H-70);
        Rect(X-8,Y-5,280,28,FLinearColor(.02f,.03f,.025f,.9f));Text(Hint,X,Y,11,Color);
    }
    for(const auto& N:Game->Numbers){FVector2D S;PlayerOwner->ProjectWorldLocationToScreen(N.Position,S);Text(FString::FromInt(N.Damage),S.X/Scale,S.Y/Scale,10,FLinearColor(1,.88f,.56f,FMath::Min(1.f,N.Life*3)));}

    ResourceBar();

    // Techfront's construction tab: 82dp portrait tiles, 5dp gaps, hover cards.
    // Only construction content is exposed. The new frame uses weathered iron.
    auto Frame=[&](float X,float Y,float W,float HH) {
        FVector2D P[8]={{X+12,Y},{X+W-12,Y},{X+W,Y+12},{X+W,Y+HH-12},{X+W-12,Y+HH},{X+12,Y+HH},{X,Y+HH-12},{X,Y+12}};
        TArray<FCanvasUVTri> Tri;for(int32 J=0;J<8;++J){FCanvasUVTri T;T.V0_Pos=FVector2D(X+W*.5f,Y+HH*.5f)*Scale;T.V1_Pos=P[J]*Scale;T.V2_Pos=P[(J+1)%8]*Scale;T.V0_Color=T.V1_Color=T.V2_Color=FLinearColor(.020f,.027f,.029f,.98f);Tri.Add(T);}
        FCanvasTriangleItem Fill(Tri,GWhiteTexture);Fill.BlendMode=SE_BLEND_Translucent;Canvas->DrawItem(Fill);
        for(int32 J=0;J<8;++J){auto A=P[J]*Scale,B=P[(J+1)%8]*Scale;DrawLine(A.X,A.Y,B.X,B.Y,FLinearColor(.10f,.12f,.12f),6*Scale);DrawLine(A.X,A.Y,B.X,B.Y,J<4?FLinearColor(.42f,.40f,.30f):FLinearColor(.22f,.26f,.25f),2*Scale);}
        Rect(X+16,Y+6,W-32,1,FLinearColor(.60f,.54f,.34f));Rect(X+16,Y+HH-7,W-32,1,FLinearColor(.12f,.16f,.16f));
    };
    Frame(PanelX,Bottom,PanelW,148);
    Rect(PanelX+17,Bottom+17,3,15,Gold);Text(TEXT("СТРОИТЕЛЬСТВО"),PanelX+28,Bottom+17,13,Ivory);
    Text(TEXT("ОБОРОНА"),PanelX+327,Bottom+19,10,Muted);
    Rect(PanelX+17,Bottom+40,PanelW-34,1,EdgeColor);
    const TCHAR* Names[]={TEXT("ПУЛЕМЁТНАЯ БАШНЯ"),TEXT("МИНОМЁТНАЯ БАШНЯ"),TEXT("БАШНЯ ТЕСЛА")};
    const TCHAR* Descs[]={TEXT("Быстро поражает одиночные цели."),TEXT("Навесной огонь по плотным группам."),TEXT("Электрическая цепь по группе врагов.")};
    const int32 Costs[]={120,220,180};int32 HoverBuild=-1;
    for(int32 I=0;I<3;++I) {
        float X=PanelX+26+I*87,Y=Bottom+50;
        bool Hover=Mouse.X>=X&&Mouse.X<X+82&&Mouse.Y>=Y&&Mouse.Y<Y+82;
        if(Hover)HoverBuild=I;
        FLinearColor Border=Hover?Ivory:Game->BuildKind==I?Cyan:FLinearColor(.46f,.46f,.46f);
        Rect(X,Y,82,82,Border);Rect(X+1,Y+1,80,80,FLinearColor(.035f,.043f,.045f));
        if(Game->UIAssets.IsValidIndex(I))DrawTexture(Game->UIAssets[I],(X+1)*Scale,(Y+1)*Scale,80*Scale,80*Scale,0,0,1,1,FLinearColor::White,BLEND_Translucent);
        if(Game->BuildKind==I)Rect(X+1,Y+1,80,80,FLinearColor(.235f,.60f,.85f,.17f));
        Rect(X+2,Y+64,78,16,FLinearColor(.025f,.028f,.026f,.88f));Text(FString::FromInt(Costs[I]),X+8,Y+66,10,Gold);Text(FString::FromInt(I+1),X+64,Y+4,10,Muted);
        if(Hover&&WasClick)Game->BeginPlacement(I);
    }
    Rect(PanelX+300,Bottom+51,1,79,EdgeColor);
    Text(Game->BuildKind>=0?TEXT("РАЗМЕЩЕНИЕ"):TEXT("ВЫБЕРИТЕ"),PanelX+316,Bottom+56,10,Gold);
    Text(Game->BuildKind>=0?TEXT("НАВЕДИТЕ НА"):TEXT("БАШНЮ В МЕНЮ"),PanelX+316,Bottom+77,9,Muted);Text(Game->BuildKind>=0?TEXT("ПЛАТФОРМУ"):TEXT("ДЛЯ РАЗМЕЩЕНИЯ"),PanelX+316,Bottom+94,9,Muted);
    Text(TEXT("ПКМ / ESC — отмена"),PanelX+315,Bottom+117,8,Ivory);
    bool CanWave=Game->Alive==0&&Game->WaveRemaining==0&&!Game->Finished&&!Game->Stress;
    Text(FString::Printf(TEXT("ВОЛНА  %02d / 10"),Game->Wave),1264,H-168,12,Ivory);
    if(Button(Game->Paused?TEXT("ПРОДОЛЖИТЬ"):TEXT("ПАУЗА  [P]"),1252,H-145,156,34,Game->Paused))Game->Paused=!Game->Paused;
    if(Button(FString::Printf(TEXT("×%.0f  [F]"),Game->Speed),1418,H-145,156,34))Game->SetSpeed();
    if(Button(CanWave?TEXT("НАЧАТЬ ВОЛНУ  [ПРОБЕЛ]"):Game->Stress?TEXT("ОРДА  8000"):TEXT("ВОЛНА В ПУТИ"),1252,H-93,322,44,CanWave))Game->StartWave();
    Text(FString::Printf(TEXT("ПЕХОТА  %d    ПОБЕЖДЕНО  %d"),Game->Alive,Game->Kills),1264,H-37,11,Muted);
    Text(TEXT("КРАЙ ЭКРАНА / СКМ — СДВИГ    КОЛЕСО — МАСШТАБ    Q/E — ПОВОРОТ    PGUP/PGDN — НАКЛОН"),495,H-25,9,Muted);
    if(Game->BuildKind>=0)Text(TEXT("ЛКМ — ПОСТРОИТЬ    ПКМ / ESC — ОТМЕНА    1 / 2 / 3 — БАШНЯ"),495,H-47,10,Ivory);
    if(Game->PreviewTooltip>=0)HoverBuild=Game->PreviewTooltip;
    if(HoverBuild>=0) {
        int32 I=HoverBuild;float X=PanelX+12,Y=Bottom-202;Frame(X,Y,398,190);
        Text(Names[I],X+20,Y+17,15,Ivory);Rect(X+18,Y+44,362,1,EdgeColor);
        Text(TEXT("Наземные цели"),X+20,Y+57,11,Muted);Text(Descs[I],X+20,Y+78,11,Ivory);
        Rect(X+231,Y+103,1,60,EdgeColor);Text(TEXT("ЦЕНА"),X+247,Y+107,10,Muted);
        Text(FString::Printf(TEXT("%d золота"),Costs[I]),X+247,Y+127,16,Gold);
        if(I==0){Text(TEXT("Урон: 30"),X+20,Y+108,11,Ivory);Text(TEXT("Скорострельность: 5,3/с"),X+20,Y+128,11,Ivory);}
        if(I==1){Text(TEXT("Урон по площади: 64"),X+20,Y+108,11,Ivory);Text(TEXT("Радиус взрыва: 220"),X+20,Y+128,11,Ivory);}
        if(I==2){Text(TEXT("Урон: 17 по цепи"),X+20,Y+108,11,Ivory);Text(TEXT("Замедление: 2,2 с"),X+20,Y+128,11,Ivory);}
        Text(FString::Printf(TEXT("Дальность: %.0f"),ASiegeGameMode::TowerRange(I)),X+20,Y+148,11,Ivory);
    }
    if(Game->NoticeTime>0) {
        Rect(494,H-94,734,34,FLinearColor(.025f,.042f,.03f,.88f));Text(Game->Notice,508,H-84,10,Ivory);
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
}
