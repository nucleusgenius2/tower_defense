#include "SiegeWorld.h"
#include "SiegeHUDStyle.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Kismet/KismetSystemLibrary.h"
#include "HAL/FileManager.h"

using namespace SiegeHUDStyle;

bool ASiegeHUD::MenuButton(const FString& Label,float X,float Y,float W,float H,bool Destructive,bool Enabled,bool Selected) {
    const bool Hover=Enabled&&Mouse.X>=X&&Mouse.X<=X+W&&Mouse.Y>=Y&&Mouse.Y<=Y+H;
    const FLinearColor Accent=Destructive?Danger:Gold;
    ControlSurface(X,Y,W,H,Accent,Hover,Enabled&&Selected,Enabled);
    if(!Label.IsEmpty())
        Text(Label,X+W*.5f,Y+H*.5f-8,14,!Enabled?Muted*.68f:Selected||Destructive?Accent:Ivory,true,Selected);
    return Hover&&WasClick;
}

void ASiegeHUD::FrontEndMenu(float H) {
    using enum ASiegeGameMode::EMenuScreen;
    const FLinearColor Background(FColor(23,22,20));
    Rect(0,0,1600,H,Background);
    if(Game->MenuScreen==LoadMenu||Game->MenuScreen==ExitMenu) {
        EscapeMenu(H);
        return;
    }

    constexpr float Left=145.f,Right=795.f,MapWidth=660.f;
    const float Top=H*.5f-222.f;
    const bool Campaign=Game->MenuScreen==MissionMenu;
    const int32 PreviewMission=Campaign?Game->FrontEndMission:2;
    const bool Summer=PreviewMission==2,Winter=PreviewMission==5,Ancient=PreviewMission==4;
    const bool Desert=PreviewMission==3||PreviewMission==4,Pass=Summer||Winter;
    auto Line=[&](FVector2D A,FVector2D B,FLinearColor Color,float Thickness=1.f) {
        FCanvasLineItem Item(A*Scale,B*Scale);
        Item.SetColor(Color);
        Item.LineThickness=Thickness*Scale;
        Canvas->DrawItem(Item);
    };

    // The preview sketches the route and build locations without instantiating the mission.
    Frame(Right,Top,MapWidth,446.f,Bronze,.93f);
    Text(ASiegeGameMode::MissionTitle(PreviewMission),Right+34.f,Top+26.f,23,Ivory,false,true);
    const float MapLeft=Right+42.f,MapRight=Right+MapWidth-42.f,MapY=Top+220.f;
    const FLinearColor GridInk=Bronze.CopyWithNewOpacity(.16f);
    const FLinearColor ContourInk=Bronze.CopyWithNewOpacity(.40f);
    for(float X=MapLeft;X<=MapRight;X+=32.f)Line({X,Top+78.f},{X,Top+357.f},GridInk);
    for(float Y=Top+78.f;Y<=Top+357.f;Y+=32.f)Line({MapLeft,Y},{MapRight,Y},GridInk);
    for(float Side:{-1.f,1.f})for(int32 Layer=0;Layer<5;++Layer) {
        auto Contour=[&](float T) {
            const float X=FMath::Lerp(MapLeft,MapRight,T);
            const float Ridge=FMath::Sin(T*25.f+Side*1.1f)*14.f+FMath::Sin(T*48.f+Layer*.25f)*6.f;
            return FVector2D(X,MapY+Side*((Pass?67.f:52.f)+12.f*Layer+Ridge));
        };
        for(int32 I=0;I<40;++I)Line(Contour(I/40.f),Contour((I+1)/40.f),ContourInk);
    }
    if(Ancient)for(int32 Layer=0;Layer<4;++Layer) {
        auto Crown=[&](float T) {
            const float Angle=T*2.f*PI;
            const float Along=(MapRight-MapLeft)*(.075f+.022f*Layer);
            const float Across=17.f+Layer*8.f;
            const float Warp=1.f+.12f*FMath::Sin(3.f*Angle+.45f)+.07f*FMath::Sin(7.f*Angle);
            return FVector2D((MapLeft+MapRight)*.5f+FMath::Cos(Angle)*Along*Warp,
                MapY+FMath::Sin(Angle)*Across*Warp+FMath::Sin(Angle*2.f)*4.f);
        };
        for(int32 I=0;I<48;++I)Line(Crown(I/48.f),Crown((I+1)/48.f),ContourInk);
    }
    const float RouteX=MapLeft+22.f,RouteEnd=MapRight-22.f;
    auto Route=[&](float T,int32 Index=0) {
        const float Shift=Desert?(Ancient?ASiegeGameMode::AncientRoadCenter(T*6240.f,Index):ASiegeGameMode::DesertRoadCenter(T*6240.f,Index))*.034f:
            Pass?0.f:FMath::Sin(T*10.f)*9.f;
        return FVector2D(FMath::Lerp(RouteX,RouteEnd,T),MapY+Shift);
    };
    const FLinearColor RoadInk=Winter?FLinearColor(.53f,.72f,.81f):Gold;
    for(int32 Index=0;Index<(Desert?2:1);++Index)for(int32 I=0;I<36;++I) {
        const FVector2D A=Route(I/36.f,Index),B=Route((I+1)/36.f,Index);
        Line(A,B,RoadInk.CopyWithNewOpacity(.26f),Pass?15.f:8.f);
        if(I%2==0)Line(A,B,RoadInk.CopyWithNewOpacity(.83f),1.2f);
        if(Winter&&I%2==0) {
            Line(A+FVector2D(0,-4),B+FVector2D(0,-4),FLinearColor(.18f,.28f,.34f,.78f),1.5f);
            Line(A+FVector2D(0,4),B+FVector2D(0,4),FLinearColor(.18f,.28f,.34f,.78f),1.5f);
        }
    }
    if(Desert)for(int32 I=0;I<ASiegeGameMode::MissionPadCount;++I) {
        const FVector2f Site=Ancient?ASiegeGameMode::AncientPadSite(I):ASiegeGameMode::DesertPadSite(I);
        const float X=FMath::Lerp(RouteX,RouteEnd,Site.X/6240.f);
        Rect(X-4.f,MapY+Site.Y*.034f-4.f,8.f,8.f,Ivory);
    }
    else for(float Side:{-1.f,1.f})for(int32 I=0;I<9;++I) {
        const int32 WithinGroup=I%3;
        const float T=Pass?(.15f+(I/3)*.33f+(WithinGroup-1)*.039f):(.16f+.08f*I);
        const FVector2D P=Route(T);
        const float PadY=MapY+Side*((Pass?36.f:27.f)+(Pass&&WithinGroup==1?11.f:0.f));
        Rect(P.X-4.f,PadY-4.f,8.f,8.f,Ivory);
    }
    if(Winter)for(int32 I=0;I<7;++I)for(float Side:{-1.f,1.f}) {
        const FVector2D Base=Route(.10f+I*.13f)+FVector2D(0,Side*(91.f+(I%2)*8.f));
        const float Height=11.f+(I%3)*2.f;
        Line(Base+FVector2D(-5,Height),Base+FVector2D(0,-Height),FLinearColor(.42f,.61f,.68f,.9f),1.7f);
        Line(Base+FVector2D(0,-Height),Base+FVector2D(5,Height),FLinearColor(.42f,.61f,.68f,.9f),1.7f);
        Line(Base+FVector2D(-4,Height*.28f),Base+FVector2D(4,Height*.28f),FLinearColor(.42f,.61f,.68f,.9f),1.4f);
    }
    Rect(Right+35.f,Top+385.f,22.f,3.f,Gold);
    Text(Desert?TEXT("Два маршрута"):Winter?TEXT("Заснеженная дорога"):TEXT("Маршрут"),Right+66.f,Top+376.f,13,Muted);
    Rect(Right+188.f,Top+382.f,8.f,8.f,Ivory);
    Text(TEXT("Площадки"),Right+207.f,Top+376.f,13,Muted);
    if(Pass||Desert)Text(TEXT("62,4 м · 18 площадок"),Right+MapWidth-101.f,Top+376.f,13,Ivory,true);
    else Text(TEXT("48 м · 18 площадок"),Right+MapWidth-101.f,Top+376.f,13,Ivory,true);

    Text(TEXT("VERDANT SIEGE"),Left,Top+12.f,48,Ivory,false,true);
    Rect(Left,Top+83.f,504.f,1.f,EdgeColor);
    Rect(Left,Top+83.f,73.f,2.f,Gold);
    if(!Campaign) {
        if(MenuButton(TEXT("Кампания"),Left,Top+123.f,504.f,58.f,false,true,true)){Game->OpenMissionMenu();return;}
        if(MenuButton(TEXT("Загрузить игру"),Left,Top+197.f,504.f,58.f)){Game->OpenSaveMenu(true);return;}
        if(MenuButton(TEXT("Выход"),Left,Top+271.f,504.f,58.f)){Game->MenuScreen=ExitMenu;return;}
        return;
    }

    Text(TEXT("Выбор миссии"),Left,Top+103.f,20,Muted);
    for(int32 Number=1;Number<=ASiegeGameMode::MissionCount;++Number) {
        const float Y=Top+126.f+(Number-1)*44.f;
        const bool Selected=Game->FrontEndMission==Number;
        if(MenuButton(TEXT(""),Left,Y,504.f,40.f,false,true,Selected)) {
            Game->FrontEndMission=Number;
            return;
        }
        Text(FString::Printf(TEXT("Миссия %d"),Number),Left+19,Y+3.f,12,Selected?Gold:Muted);
        Text(ASiegeGameMode::MissionTitle(Number),Left+19,Y+19.f,19,Ivory,false,true);
    }
    if(MenuButton(TEXT("Назад"),Left,Top+368.f,166.f,51.f)){Game->ToggleMenu();return;}
    if(MenuButton(TEXT("Начать миссию"),Left+180.f,Top+368.f,324.f,51.f,false,true,true))
        Game->SelectMission(Game->FrontEndMission);
}

void ASiegeHUD::EscapeMenu(float H) {
    using enum ASiegeGameMode::EMenuScreen;
    Rect(0,0,1600,H,Shadow.CopyWithNewOpacity(.56f));
    const bool Slots=Game->MenuScreen==SaveMenu||Game->MenuScreen==LoadMenu;
    const bool Startup=Game->ChooseMissionAtStartup;
    const bool Leaving=Game->MenuScreen==LeaveMissionMenu;
    const bool Confirm=Leaving||Game->MenuScreen==ExitMenu;
    const float W=Slots?600.f:342.f;
    const float HH=Slots?448.f:Confirm?208.f:394.f;
    const float X=(1600-W)*.5f,Y=(H-(Game->MenuScreen==PauseMenu?348.f:HH))*.5f;
    const FLinearColor Accent=Confirm?Danger:Gold;
    Frame(X,Y,W,HH,Accent,.98f);
    const float Left=X+24,Width=W-48,Top=Y+72;
    const FString Title=Game->MenuScreen==SaveMenu?TEXT("Сохранить игру"):Game->MenuScreen==LoadMenu?TEXT("Загрузить игру"):
        Leaving?TEXT("В главное меню?"):Confirm?TEXT("Выйти из игры?"):TEXT("Меню");
    Text(Title,Left,Y+23,24,Ivory,false,true);
    Rect(Left,Y+59,Width,1,EdgeColor);
    Rect(Left,Y+59,46,1,Accent);
    const bool CloseHover=Mouse.X>=X+W-53&&Mouse.X<=X+W-25&&Mouse.Y>=Y+24&&Mouse.Y<=Y+50;
    ControlSurface(X+W-53,Y+24,28,26,Accent,CloseHover,false);
    Text(TEXT("×"),X+W-39,Y+24,22,CloseHover?Gold:Muted,true);
    if(CloseHover&&WasClick){Game->ToggleMenu();return;}
    if(Game->MenuScreen==PauseMenu) {
        if(MenuButton(Game->Paused?TEXT("Продолжить"):TEXT("Пауза"),Left,Top,Width,38,false,!Game->Finished,Game->Paused)) {
            Game->SetPaused(!Game->Paused);return;
        }
        if(MenuButton(TEXT("Сохранить игру"),Left,Top+46,Width,38)){Game->OpenSaveMenu(false);return;}
        if(MenuButton(TEXT("Загрузить игру"),Left,Top+92,Width,38)){Game->OpenSaveMenu(true);return;}
        if(MenuButton(TEXT("Выйти из игры"),Left,Top+138,Width,38,true)){Game->MenuScreen=ExitMenu;return;}
        if(MenuButton(TEXT("Закрыть меню"),Left,Top+184,Width,38)){Game->ToggleMenu();return;}
        if(MenuButton(TEXT("В главное меню"),Left,Top+230,Width,38)){Game->MenuScreen=LeaveMissionMenu;return;}
        Text(TEXT("ESC — вернуться в игру"),X+W*.5f,Y+HH-35,11,Muted,true);
        return;
    }
    if(Confirm) {
        if(!Startup)Text(TEXT("Несохранённый прогресс будет потерян."),X+W*.5f,Top,12,Muted,true);
        if(MenuButton(Leaving?TEXT("В меню"):TEXT("Выйти"),Left,Top+42,(Width-10)*.5f,38,true)) {
            if(Leaving)Game->LeaveToFrontEnd();
            else UKismetSystemLibrary::QuitGame(this,PlayerOwner,EQuitPreference::Quit,false);
            return;
        }
        if(MenuButton(TEXT("Отмена"),X+W*.5f+5,Top+42,(Width-10)*.5f,38)){
            if(Startup)Game->ToggleMenu();else Game->MenuScreen=PauseMenu;
            return;
        }
        return;
    }
    const bool Loading=Game->MenuScreen==LoadMenu;
    Text(TEXT("Сохранения"),Left,Top,13,Muted);
    for(int32 I=0;I<5;++I) {
        const float RowY=Top+28+I*44;
        if(MenuButton(TEXT(""),Left,RowY,Width,40,false,true,Game->MenuSlot==I)) {
            Game->MenuSlot=I;Game->MenuConfirm=false;Game->MenuMessage.Empty();
        }
        Rect(Left+93,RowY+8,1,24,EdgeColor);
        Text(FString::Printf(TEXT("Слот %d"),I+1),Left+14,RowY+11,14,Game->MenuSlot==I?Gold:Ivory);
        if(Game->SaveSlotLabels.IsValidIndex(I))Text(Game->SaveSlotLabels[I],Left+110,RowY+12,12,Muted);
    }
    if(!Game->MenuMessage.IsEmpty())Text(Game->MenuMessage,Left,Top+260,12,Gold);
    const bool CanLoad=Game->SaveSlotExists.IsValidIndex(Game->MenuSlot)&&Game->SaveSlotExists[Game->MenuSlot];
    const FString Action=Game->MenuConfirm?(Loading?TEXT("Подтвердить загрузку"):TEXT("Перезаписать")):
        Loading?TEXT("Загрузить"):TEXT("Сохранить");
    if(MenuButton(Action,Left,Y+HH-66,(Width-10)*.5f,38,Game->MenuConfirm,!Loading||CanLoad,true)) {
        const bool Existing=IFileManager::Get().FileExists(*Game->SaveSlotPath(Game->MenuSlot));
        if(!Game->MenuConfirm&&(Loading||Existing)) {
            Game->MenuConfirm=true;
            Game->MenuMessage=Loading?(Startup?TEXT("Загрузить выбранное сохранение?"):
                TEXT("Текущий прогресс заменится выбранным сохранением.")):TEXT("Сохранение в этом слоте будет перезаписано.");
        } else if(Loading)Game->LoadSlot(Game->MenuSlot);
        else Game->SaveSlot(Game->MenuSlot);
        return;
    }
    if(MenuButton(TEXT("Назад"),X+W*.5f+5,Y+HH-66,(Width-10)*.5f,38)) {
        if(Startup)Game->ToggleMenu();
        else {Game->MenuScreen=PauseMenu;Game->MenuConfirm=false;Game->MenuMessage.Empty();}
    }
}
