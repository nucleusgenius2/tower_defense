#include "Modules/ModuleManager.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "PreLoadScreenBase.h"
#include "PreLoadScreenManager.h"
#include "ShaderCore.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace {
class FSiegeLoadingScreen final : public FPreLoadScreenBase {
public:
    void Init() override {
        Widget = SNew(SBorder)
            .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .BorderBackgroundColor(FLinearColor(.012f,.020f,.025f))
            .HAlign(HAlign_Center)
            .VAlign(VAlign_Center)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
                [
                    SNew(STextBlock)
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold",30))
                    .Text(NSLOCTEXT("VerdantSiege","StartupTitle","VERDANT SIEGE"))
                ]
                + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0,16,0,0)
                [
                    SNew(STextBlock)
                    .Font(FCoreStyle::GetDefaultFontStyle("Regular",16))
                    .Text(NSLOCTEXT("VerdantSiege","StartupStatus","Загрузка карты"))
                ]
            ];
    }

    TSharedPtr<SWidget> GetWidget() override { return Widget; }
    const TSharedPtr<const SWidget> GetWidget() const override { return Widget; }

private:
    TSharedPtr<SWidget> Widget;
};
}

class FVerdantSiegeModule : public FDefaultGameModuleImpl {
public:
    void StartupModule() override {
        AddShaderSourceDirectoryMapping(TEXT("/VerdantSiege"), FPaths::Combine(FPaths::ProjectDir(),TEXT("Shaders")));
        StartupPhase = IProjectManager::Get().OnLoadingPhaseComplete().AddLambda(
            [](ELoadingPhase::Type Phase, bool bSuccess) {
                if (Phase != ELoadingPhase::PreLoadingScreen || !bSuccess || !FApp::CanEverRender()) return;
                if (auto* Manager = FPreLoadScreenManager::Get()) {
                    auto Screen = MakeShared<FSiegeLoadingScreen>();
                    Screen->Init();
                    Manager->RegisterPreLoadScreen(Screen);
                }
            });
    }

    void ShutdownModule() override {
        IProjectManager::Get().OnLoadingPhaseComplete().Remove(StartupPhase);
    }
private:
    FDelegateHandle StartupPhase;
};
IMPLEMENT_PRIMARY_GAME_MODULE(FVerdantSiegeModule, VerdantSiege, "VerdantSiege");
