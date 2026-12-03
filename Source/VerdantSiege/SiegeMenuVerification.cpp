#include "SiegeWorld.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "HAL/PlatformTime.h"
#include "GameFramework/PlayerController.h"
#include "UnrealClient.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"

void ASiegeGameMode::VerifyMenu(TFunctionRef<void(const TCHAR*,bool)> Check) {
    Reset();
    Check(TEXT("gameplay starts after textures, scene and icons reach the renderer"),
        ReadyToPlay&&IconsReady&&StartupRenderFence.IsFenceComplete());
    Check(TEXT("escape menu uses Techfront's original 64px nine-patch"),
        EscMenuFrame&&EscMenuFrame->GetSizeX()==64&&EscMenuFrame->GetSizeY()==64);
    BeginPlacement(1);ToggleMenu();
    const float Before=GameTime;const FVector Eye=Camera->GetComponentLocation();
    Tick(.25f);
    Check(TEXT("escape menu disarms placement and freezes match and camera"),
        MenuOpen&&BuildKind==-1&&!PlacementVisible&&GameTime==Before&&Camera->GetComponentLocation().Equals(Eye));
    ToggleMenu();Check(TEXT("closing escape menu resumes an unpaused match"),!MenuOpen&&!Paused);
    Paused=true;ToggleMenu();ToggleMenu();
    Check(TEXT("escape menu preserves an existing manual pause"),!MenuOpen&&Paused);

    // Never overwrite a player's slot when verification is launched manually.
    FString IsolatedRoot;
    if(!FParse::Value(FCommandLine::Get(),TEXT("SiegeSaveDir="),IsolatedRoot)){Reset();return;}
    const FString Path=SaveSlotPath(4);
    const bool Isolated=!Path.IsEmpty()&&!IFileManager::Get().FileExists(*Path);
    Check(TEXT("save-load test has an unused slot on F:"),Isolated);
    if(!Isolated){Reset();return;}
    Gold=5000;Build(0,0);Build(4,1);Build(13,2);Upgrade(0);
    SpawnHorde(12,true);Damage(0,10000,0);UpdateCrowd();
    Orcs[0].Health=23;Orcs[0].Slow=1.75f;Orcs[0].Velocity=FVector2f(15,-4);
    const FVector2f Position=Orcs[0].Position;const float Phase=Orcs[0].Phase;
    Effects.Add({FVector(100,0,100),FVector(200,0,0),.3f,.65f,1,128});
    Gold=4242;Lives=87;Wave=3;WaveRemaining=99;Speed=2;GameTime=31.5f;SpawnClock=.0125f;Paused=true;
    Pads[4].Cooldown=.42f;Pads[4].Head->SetWorldRotation(FRotator(0,72,0));ToggleMenu();
    Check(TEXT("save records an active wave with towers and projectiles"),SaveSlot(4));
    Reset();Gold=1;CameraFocus.X+=100;
    const bool Loaded=LoadSlot(4);
    Check(TEXT("load restores resources, wave, towers, enemies, camera and pause"),
        Loaded&&Gold==4242&&Lives==87&&Wave==3&&WaveRemaining==99&&Speed==2&&
        GameTime==31.5f&&SpawnClock==.0125f&&Paused&&!MenuOpen&&Kills==1&&TotalSpawned==12&&
        Pads[0].Kind==0&&Pads[0].Level==2&&Pads[4].Kind==1&&Pads[13].Kind==2&&
        Pads[4].Cooldown==.42f&&FMath::IsNearlyEqual(Pads[4].Head->GetComponentRotation().Yaw,72.,.001)&&
        Orcs.Num()==11&&Alive==11&&Crowd->GetInstanceCount()==11&&
        Corpses->GetInstanceCount()==1&&Effects.Num()==1&&Effects[0].Damage==128&&
        Orcs[0].Position.Equals(Position)&&Orcs[0].Phase==Phase&&Orcs[0].Health==23&&Orcs[0].Slow==1.75f&&
        Camera->GetComponentLocation().Equals(Eye,.01));
    Lives=0;Finished=true;
    TestMode=true;
    Check(TEXT("test mode resumes a save with an old defeat"),
        SaveSlot(4)&&LoadSlot(4)&&!Finished&&Lives==MaxLives&&Wave==3&&Orcs.Num()==11);
    TestMode=false;
    const TArray<uint8> Bad={0,1,2,3};
    const bool Wrote=FFileHelper::SaveArrayToFile(Bad,*Path);
    Check(TEXT("corrupt save is rejected without changing the current match"),
        Wrote&&!LoadSlot(4)&&Gold==4242&&Wave==3&&Orcs.Num()==11);
    Check(TEXT("invalid save slot indexes cannot create paths"),SaveSlotPath(-1).IsEmpty()&&SaveSlotPath(5).IsEmpty());
    IFileManager::Get().Delete(*Path);
    Reset();GameTime=Before;
}

// Exercise the actual HUD hit regions and callbacks in an isolated launch.
void SiegeVerifyMenuUI(ASiegeGameMode& Game) {
    static int32 Stage=0;static double Last=0;static bool Passed=true;
    static TArray<TSharedPtr<FJsonValue>> Checks;
    const double Now=FPlatformTime::Seconds();
    if(Now-Last<.4)return;
    Last=Now;
    FString Dir,SaveDir;
    if(!FParse::Value(FCommandLine::Get(),TEXT("SiegeVerificationDir="),Dir)||
        !FParse::Value(FCommandLine::Get(),TEXT("SiegeSaveDir="),SaveDir)||
        !FPaths::ConvertRelativePathToFull(Dir).StartsWith(TEXT("F:/"),ESearchCase::IgnoreCase)) {
        FPlatformMisc::RequestExitWithStatus(false,1);return;
    }
    IFileManager::Get().MakeDirectory(*Dir,true);
    auto Check=[&](const TCHAR* Name,bool OK) {
        auto Entry=MakeShared<FJsonObject>();Entry->SetStringField(TEXT("name"),Name);Entry->SetBoolField(TEXT("passed"),OK);
        Checks.Add(MakeShared<FJsonValueObject>(Entry));Passed&=OK;
        UE_LOG(LogTemp,Display,TEXT("MENU UI CHECK %s: %s"),Name,OK?TEXT("PASS"):TEXT("FAIL"));
    };
    auto* PC=Game.GetWorld()->GetFirstPlayerController();int32 Width=0,Height=0;PC->GetViewportSize(Width,Height);
    const double Scale=Width/1600.,H=Height/Scale;
    auto Click=[&](double X,double Y){Game.PreviewPointer=FVector2D(X,Y)*Scale;Game.PreviewClick=true;};
    auto Shot=[&](const TCHAR* Name){FScreenshotRequest::RequestScreenshot(Dir/Name,true,false);};
    switch(Stage++) {
    case 0:
        if(IFileManager::Get().FileExists(*Game.SaveSlotPath(4))){Check(TEXT("isolated slot is empty"),false);Stage=99;return;}
        Game.Reset();Game.Gold=777;Game.ToggleMenu();break;
    case 1:Check(TEXT("Esc opens main menu"),Game.MenuOpen&&Game.MenuScreen==0);Shot(TEXT("EscMenu.png"));break;
    case 2:Click(800,H*.5-83);break;
    case 3:
        Check(TEXT("pause button pauses and stays in the menu"),Game.Paused&&Game.MenuOpen&&Game.MenuScreen==0);
        Shot(TEXT("PausedMenu.png"));break;
    case 4:Click(800,H*.5+101);break;
    case 5:Check(TEXT("closing menu preserves the selected pause"),!Game.MenuOpen&&Game.Paused);Game.ToggleMenu();break;
    case 6:Click(800,H*.5-83);break;
    case 7:Check(TEXT("same continue button clears manual pause"),!Game.Paused&&Game.MenuOpen);Click(800,H*.5-37);break;
    case 8:Check(TEXT("save button opens slots"),Game.MenuScreen==1);Shot(TEXT("SaveMenu.png"));Click(800,H*.5+72);break;
    case 9:Check(TEXT("slot row selects slot 5"),Game.MenuSlot==4);Click(660,H*.5+177);break;
    case 10:
        Check(TEXT("save button writes a readable snapshot"),Game.SaveSlotExists.IsValidIndex(4)&&Game.SaveSlotExists[4]&&Game.MenuMessage==TEXT("Игра сохранена."));
        Shot(TEXT("SavedSlots.png"));Game.Gold=11;Click(940,H*.5+177);break;
    case 11:Check(TEXT("back returns to main menu"),Game.MenuScreen==0);Click(800,H*.5+9);break;
    case 12:Check(TEXT("load button opens slots"),Game.MenuScreen==2);Click(800,H*.5+72);break;
    case 13:Click(660,H*.5+177);break;
    case 14:Check(TEXT("load asks before replacing the match"),Game.MenuConfirm&&Game.Gold==11);Click(660,H*.5+177);break;
    case 15:Check(TEXT("confirmed load restores saved resources and closes menu"),!Game.MenuOpen&&Game.Gold==777);Game.ToggleMenu();Click(800,H*.5+55);break;
    case 16:Check(TEXT("exit button opens confirmation"),Game.MenuScreen==3);Shot(TEXT("ExitMenu.png"));break;
    case 17:Click(876,H*.5+29);break;
    case 18:Check(TEXT("exit cancellation keeps the match"),Game.MenuOpen&&Game.MenuScreen==0);Click(800,H*.5+101);break;
    case 19:Check(TEXT("close button resumes gameplay"),!Game.MenuOpen);Game.ToggleMenu();Click(800,H*.5+55);break;
    case 20:Click(724,H*.5+29);break;
    case 21:Check(TEXT("confirmed exit must close the game"),false);Stage=99;break;
    default:break;
    }
    // The final exit confirmation uses the same game action as the player.
    // Save the report one frame before the HUD dispatches that last click.
    if(Stage==21||Stage>=99) {
        auto Report=MakeShared<FJsonObject>();Report->SetBoolField(TEXT("passed"),Passed);Report->SetArrayField(TEXT("checks"),Checks);
        FString Json;FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));
        FFileHelper::SaveStringToFile(Json,*(Dir/TEXT("MenuUI.json")));
        if(Stage>=99)FPlatformMisc::RequestExitWithStatus(false,1);
    }
}
