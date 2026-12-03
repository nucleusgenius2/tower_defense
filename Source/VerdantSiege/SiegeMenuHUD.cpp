#include "SiegeWorld.h"
#include "Engine/Texture2D.h"
#include "Kismet/KismetSystemLibrary.h"
#include "HAL/FileManager.h"

namespace {
FLinearColor Color(uint8 R,uint8 G,uint8 B,uint8 A=255){return FLinearColor(FColor(R,G,B,A));}
}

void ASiegeHUD::NinePatch(UTexture2D* Texture,float X,float Y,float W,float H,float Border) {
    if(!Texture)return;
    const float U[]={0,.25f,.75f,1},V[]={0,.25f,.75f,1};
    const float XS[]={X,X+Border,X+W-Border,X+W},YS[]={Y,Y+Border,Y+H-Border,Y+H};
    for(int32 Row=0;Row<3;++Row)for(int32 Col=0;Col<3;++Col)
        DrawTexture(Texture,XS[Col]*Scale,YS[Row]*Scale,(XS[Col+1]-XS[Col])*Scale,(YS[Row+1]-YS[Row])*Scale,
            U[Col],V[Row],U[Col+1]-U[Col],V[Row+1]-V[Row],FLinearColor::White,BLEND_Translucent);
}

bool ASiegeHUD::MenuButton(const FString& Label,float X,float Y,float W,float H,bool Danger,bool Enabled,bool Selected) {
    const bool Hover=Enabled&&Mouse.X>=X&&Mouse.X<=X+W&&Mouse.Y>=Y&&Mouse.Y<=Y+H;
    const FLinearColor Border=!Enabled?Color(69,78,85):Danger?(Hover?Color(196,122,122):Color(138,91,91)):
        Selected?Color(135,185,220):Hover?Color(158,177,191):Color(113,128,140);
    Rect(X,Y,W,H,Border);
    Rect(X+1,Y+1,W-2,H-2,Danger&&Hover?Color(86,51,51,230):Hover?Color(59,74,86,230):
        Selected?Color(58,77,91):Color(39,50,59,204));
    Text(Label,X+W*.5f,Y+H*.5f-8,14,!Enabled?Color(110,119,126):Danger?Color(240,221,221):Color(233,237,240),true);
    return Hover&&WasClick;
}

void ASiegeHUD::EscapeMenu(float H) {
    // Layout and colors follow Techfront's esc_menu.rml / esc_menu.rcss.
    const FLinearColor Foreground=Color(241,243,244),Muted=Color(174,184,191);
    Rect(0,0,1600,H,Color(0,0,0,82));
    const bool Slots=Game->MenuScreen==1||Game->MenuScreen==2;
    const float W=Slots?600.f:342.f,HH=Slots?448.f:Game->MenuScreen==3?208.f:348.f;
    const float X=(1600-W)*.5f,Y=(H-HH)*.5f;
    NinePatch(Game->EscMenuFrame,X,Y,W,HH,16);
    Rect(X+11,Y+11,W-22,HH-22,Color(117,130,141,136));
    Rect(X+12,Y+12,W-24,HH-24,Color(17,24,32,237));
    const float Left=X+24,Width=W-48,Top=Y+72;
    const FString Title=Game->MenuScreen==1?TEXT("Сохранить игру"):Game->MenuScreen==2?TEXT("Загрузить игру"):
        Game->MenuScreen==3?TEXT("Выйти из игры?"):TEXT("Меню");
    Text(Title,X+W*.5f,Y+29,18,Foreground,true);
    Rect(Left,Y+59,Width,1,Color(119,130,140,136));
    const bool CloseHover=Mouse.X>=X+W-53&&Mouse.X<=X+W-25&&Mouse.Y>=Y+24&&Mouse.Y<=Y+50;
    if(CloseHover)Rect(X+W-53,Y+24,28,26,Color(255,255,255,22));
    Text(TEXT("×"),X+W-39,Y+24,22,CloseHover?FLinearColor::White:Muted,true);
    if(CloseHover&&WasClick){Game->ToggleMenu();return;}
    if(Game->MenuScreen==0) {
        if(MenuButton(Game->Paused?TEXT("Продолжить"):TEXT("Пауза"),Left,Top,Width,38,false,!Game->Finished)) {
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
        Text(FString::Printf(TEXT("Слот %d"),I+1),Left+12,RowY+12,13,Foreground);
        if(Game->SaveSlotLabels.IsValidIndex(I))Text(Game->SaveSlotLabels[I],Left+112,RowY+12,12,Muted);
    }
    if(!Game->MenuMessage.IsEmpty())Text(Game->MenuMessage,Left,Top+260,12,Color(229,207,155));
    const bool CanLoad=Game->SaveSlotExists.IsValidIndex(Game->MenuSlot)&&Game->SaveSlotExists[Game->MenuSlot];
    const FString Action=Game->MenuConfirm?(Loading?TEXT("Подтвердить загрузку"):TEXT("Перезаписать")):
        Loading?TEXT("Загрузить"):TEXT("Сохранить");
    if(MenuButton(Action,Left,Y+HH-66,(Width-10)*.5f,38,Game->MenuConfirm,!Loading||CanLoad)) {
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
