#include "SiegeMissionLoading.h"
#include "MoviePlayer.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SiegeMissionLoading"

namespace SiegeMissionLoading {
namespace {
// MoviePlayer paints Slate on its loading thread during OpenLevel.
TAtomic<EStage> TravelStage(EStage::Travel);

TSharedRef<SWidget> MakeScreen(const FText& MissionTitle, TFunction<EStage()> GetStage) {
    const FText Names[]={
        LOCTEXT("Travel","Открытие карты"),
        LOCTEXT("Assets","Загрузка ресурсов"),
        LOCTEXT("Terrain","Создание рельефа и окружения"),
        LOCTEXT("World","Подготовка игрового мира"),
        LOCTEXT("Rendering","Подготовка графики"),
    };
    static_assert(UE_ARRAY_COUNT(Names)==int32(EStage::Count));
    TArray<FText, TInlineAllocator<int32(EStage::Count)>> Labels;
    for(int32 Index=0;Index<int32(EStage::Count);++Index) {
        Labels.Add(FText::Format(LOCTEXT("Stage","{0} из {1} · {2}"),
            Index+1,int32(EStage::Count),Names[Index]));
    }

    const auto* White=FCoreStyle::Get().GetBrush("WhiteBrush");
    const FLinearColor Background(FColor(23,23,22));
    const FLinearColor Panel(FColor(34,33,30));
    const FLinearColor Ivory(FColor(240,233,213));
    const FLinearColor Gold(FColor(244,204,112));
    const FLinearColor Muted(FColor(196,185,158));
    return SNew(SBorder)
        .Visibility(EVisibility::HitTestInvisible)
        .BorderImage(White).BorderBackgroundColor(Background)
        .HAlign(HAlign_Center).VAlign(VAlign_Center)
        [
            SNew(SBorder)
            .BorderImage(White).BorderBackgroundColor(Panel).Padding(FMargin(32,24))
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
                [
                    SNew(STextBlock).Text(MissionTitle).ColorAndOpacity(Ivory)
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold",26))
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0,20,0,12)
                [
                    SNew(SBox).MinDesiredWidth(340).HeightOverride(4)
                    [
                        SNew(SProgressBar)
                        .Style(&FCoreStyle::Get().GetWidgetStyle<FProgressBarStyle>("ProgressBar"))
                        .FillColorAndOpacity(Gold)
                        .Percent_Lambda([GetStage]() -> TOptional<float> {
                            return float(GetStage())/float(EStage::Count);
                        })
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,10,0)
                    [
                        SNew(SThrobber).NumPieces(3)
                    ]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                    [
                        SNew(STextBlock).ColorAndOpacity(Muted)
                        .Font(FCoreStyle::GetDefaultFontStyle("Regular",13))
                        .Text_Lambda([GetStage,Labels=MoveTemp(Labels)] {
                            return Labels[int32(GetStage())];
                        })
                    ]
                ]
            ]
        ];
}
}

void PrepareTravel(const FText& MissionTitle) {
    if(!IsMoviePlayerEnabled())return;
    auto* Player=GetMoviePlayer();
    if(!Player->IsInitialized())return;

    TravelStage.Store(EStage::Travel);
    FLoadingScreenAttributes Attributes;
    Attributes.bMoviesAreSkippable=false;
    Attributes.WidgetLoadingScreen=MakeScreen(MissionTitle,[]{return TravelStage.Load();});
    // The engine plays this widget on PreLoadMap and restores the viewport on PostLoadMap.
    Player->SetupLoadingScreen(Attributes);
}

void SetTravelStage(EStage Stage) {
    TravelStage.Store(Stage);
}

TSharedRef<SWidget> MakeWarmupScreen(const FText& MissionTitle) {
    return MakeScreen(MissionTitle,[]{return EStage::Rendering;});
}
}

#undef LOCTEXT_NAMESPACE
