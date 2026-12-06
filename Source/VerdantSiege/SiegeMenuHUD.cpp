#include "SiegeWorld.h"
#include "SiegeHUDStyle.h"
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

void ASiegeHUD::EscapeMenu(float H) {
    Rect(0,0,1600,H,Shadow.CopyWithNewOpacity(.56f));
    const bool Slots=Game->MenuScreen==1||Game->MenuScreen==2;
    const float W=Slots?600.f:342.f,HH=Slots?448.f:Game->MenuScreen==3?208.f:348.f;
    const float X=(1600-W)*.5f,Y=(H-HH)*.5f;
    const FLinearColor Accent=Game->MenuScreen==3?Danger:Gold;
    Frame(X,Y,W,HH,Accent,.98f);
    const float Left=X+24,Width=W-48,Top=Y+72;
    const FString Title=Game->MenuScreen==1?TEXT("Сохранить игру"):Game->MenuScreen==2?TEXT("Загрузить игру"):
        Game->MenuScreen==3?TEXT("Выйти из игры?"):TEXT("Меню");
    Text(Title,Left,Y+23,24,Ivory,false,true);
    Rect(Left,Y+59,Width,1,EdgeColor);
    Rect(Left,Y+59,46,1,Accent);
    const bool CloseHover=Mouse.X>=X+W-53&&Mouse.X<=X+W-25&&Mouse.Y>=Y+24&&Mouse.Y<=Y+50;
    ControlSurface(X+W-53,Y+24,28,26,Accent,CloseHover,false);
    Text(TEXT("×"),X+W-39,Y+24,22,CloseHover?Gold:Muted,true);
    if(CloseHover&&WasClick){Game->ToggleMenu();return;}
    if(Game->MenuScreen==0) {
        if(MenuButton(Game->Paused?TEXT("Продолжить"):TEXT("Пауза"),Left,Top,Width,38,false,!Game->Finished,Game->Paused)) {
            Game->SetPaused(!Game->Paused);return;
        }
        if(MenuButton(TEXT("Сохранить игру"),Left,Top+46,Width,38)){Game->OpenSaveMenu(false);return;}
        if(MenuButton(TEXT("Загрузить игру"),Left,Top+92,Width,38)){Game->OpenSaveMenu(true);return;}
        if(MenuButton(TEXT("Выйти из игры"),Left,Top+138,Width,38,true)){Game->MenuScreen=3;return;}
        if(MenuButton(TEXT("Закрыть меню"),Left,Top+184,Width,38)){Game->ToggleMenu();return;}
        Text(TEXT("ESC — вернуться в игру"),X+W*.5f,Y+HH-35,11,Muted,true);
        return;
    }
    if(Game->MenuScreen==3) {
        Text(TEXT("Несохранённый прогресс будет потерян."),X+W*.5f,Top,12,Muted,true);
        if(MenuButton(TEXT("Выйти"),Left,Top+42,(Width-10)*.5f,38,true)) {
            UKismetSystemLibrary::QuitGame(this,PlayerOwner,EQuitPreference::Quit,false);return;
        }
        if(MenuButton(TEXT("Отмена"),X+W*.5f+5,Top+42,(Width-10)*.5f,38)){Game->MenuScreen=0;return;}
        return;
    }
    const bool Loading=Game->MenuScreen==2;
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
            Game->MenuMessage=Loading?TEXT("Текущий прогресс заменится выбранным сохранением."):TEXT("Сохранение в этом слоте будет перезаписано.");
        } else if(Loading)Game->LoadSlot(Game->MenuSlot);
        else Game->SaveSlot(Game->MenuSlot);
        return;
    }
    if(MenuButton(TEXT("Назад"),X+W*.5f+5,Y+HH-66,(Width-10)*.5f,38)) {
        Game->MenuScreen=0;Game->MenuConfirm=false;Game->MenuMessage.Empty();
    }
}
