#pragma once

#include "Math/Box2D.h"
#include "Math/Color.h"
#include "SiegeAbilities.h"

class UCanvas;

namespace SiegeHUDStyle {
inline constexpr float WeatherX=1390,WeatherY=28,WeatherW=90,WeatherH=34,WeatherGap=4;
inline constexpr float PreviewButtonWidth=2*WeatherW+WeatherGap;
inline constexpr float FireLaserButtonY=WeatherY+WeatherH+8.f,BlackSunLaserButtonY=FireLaserButtonY+WeatherH+6.f;
inline const FBox2D FireLaserButton({WeatherX,FireLaserButtonY},{WeatherX+PreviewButtonWidth,FireLaserButtonY+WeatherH});
inline const FBox2D BlackSunLaserButton({WeatherX,BlackSunLaserButtonY},{WeatherX+PreviewButtonWidth,BlackSunLaserButtonY+WeatherH});
inline constexpr float TankShotButtonY=BlackSunLaserButtonY+WeatherH+6.f;
inline const FBox2D TankShotButton({WeatherX,TankShotButtonY},{WeatherX+PreviewButtonWidth,TankShotButtonY+WeatherH});
inline const FLinearColor Ivory(FColor(240,233,213));
inline const FLinearColor Muted(FColor(191,183,160));
inline const FLinearColor Gold(FColor(244,204,112));
inline const FLinearColor Bronze(FColor(167,149,109));
inline const FLinearColor EdgeColor(FColor(134,121,94,176));
inline const FLinearColor Shadow(FColor(17,15,14,170));
inline const FLinearColor Danger(FColor(248,127,102));
inline const FLinearColor Ready(FColor(171,217,136));
inline const FLinearColor Teal(FColor(140,213,214));
inline const FLinearColor AbilityDefenseBlue(FColor(117,180,230));
inline const FLinearColor GlassLight(FColor(75,66,52));
inline const FLinearColor GlassDark(FColor(32,31,30));

inline float AbilityUpgradeGradient(double Seconds) {
    constexpr double CycleSeconds=5.4,TravelSeconds=3.2;
    const double Travel=FMath::Min(1.,FMath::Fmod(Seconds,CycleSeconds)/TravelSeconds);
    return float(.5-.5*FMath::Cos(2.*PI*Travel));
}

void DrawAbilityPlusSurface(UCanvas& Canvas,const FBox2D& Bounds,float Scale,bool CanLearn,double Seconds);
void DrawAbilitySkillSurface(UCanvas& Canvas,const FBox2D& Bounds,float Scale,bool Defense,bool Learned,bool Hover);

struct FEdgeDocks {
    static constexpr float TileSize=60.f,PriceHeight=19.f,TowerStride=61.f;
    static constexpr float CommandWidth=52.f,CommandHeight=50.f,CommandGap=4.f,CommandGlyphSize=30.f;
    static constexpr float CommandStride=CommandWidth+CommandGap,CommandDockWidth=2.f*CommandStride+CommandGap;
    static constexpr int32 DefaultAbilityColumns=2,MaxAbilityColumns=3;
    static constexpr float AbilityRow=CommandHeight+CommandGap;
    static constexpr float SkillWidth=92.f,SkillHeight=101.f,SkillGap=20.f,SkillInset=14.f;
    static constexpr float SkillStride=SkillWidth+SkillGap,SkillPanelHeight=374.f;
    static constexpr float SkillPanelWidth=2.f*SkillInset+int32(ESiegeAbility::Artillery)*SkillStride-SkillGap;

    FEdgeDocks(float Height,int32 TowerCount,int32 LearnedCount=0,float Slide=1.f,bool ShowBossButton=false) {
        BuildScale=FMath::Min(1.f,Height/900.f);
        const float BuildHeight=(37.f+TileSize+PriceHeight)*BuildScale;
        Build=FBox2D({0,Height-BuildHeight},{(15.f+TowerStride*TowerCount)*BuildScale,Height});
        constexpr float CommandsHeight=60.f,AbilityPadding=8.f,BottomPadding=4.f,LowerGap=8.f;
        const float TopMargin=FMath::Min(112.f,Height*.24f);
        const float AvailableHeight=FMath::Max(1.f,float(Build.Min.Y)-TopMargin-LowerGap);
        const float BossSpace=ShowBossButton?40.f:0.f;
        const float FirstRowHeight=CommandsHeight+AbilityPadding+CommandHeight+BottomPadding+BossSpace;
        const auto StackHeight=[&](int32 Columns){return FirstRowHeight+(LearnedCount/Columns)*AbilityRow;};
        AbilityColumns=StackHeight(DefaultAbilityColumns)<=AvailableHeight?DefaultAbilityColumns:MaxAbilityColumns;
        WidgetScale=FMath::Min(1.f,AvailableHeight/StackHeight(AbilityColumns));
        PlusIndex=LearnedCount==0?0.f:LearnedCount-1+Slide;
        const float ExtraRows=AbilityPosition(PlusIndex).Y;
        const float LastStart=float(Build.Min.Y)-LowerGap-FirstRowHeight*WidgetScale-ExtraRows;
        const float CommandY=FMath::Clamp(Height*.44f-ExtraRows*.5f,TopMargin,FMath::Max(TopMargin,LastStart));
        Commands=FBox2D({0,CommandY},{CommandDockWidth*WidgetScale,CommandY+CommandsHeight*WidgetScale});
        AbilityY=Commands.Max.Y+AbilityPadding*WidgetScale;
        const float AbilityWidth=(AbilityColumns*CommandStride+CommandGap)*WidgetScale;
        Abilities=FBox2D({0,Commands.Max.Y},{AbilityWidth,AbilityTile(PlusIndex).Max.Y+BottomPadding*WidgetScale});
        Kronex=FBox2D({0,Abilities.Max.Y+6.f*WidgetScale},{164.f*WidgetScale,Abilities.Max.Y+40.f*WidgetScale});
        const float PanelX=AbilityWidth+10.f;
        const float PanelY=FMath::Max(6.f,FMath::Min(float(Commands.Min.Y+24.f),float(Build.Min.Y-SkillPanelHeight-10.f)));
        const FVector2D PanelOrigin(PanelX,PanelY);
        SkillPanel=FBox2D(PanelOrigin,PanelOrigin+FVector2D(SkillPanelWidth,SkillPanelHeight));
    }

    FBox2D TowerTile(int32 Index) const {
        const FVector2D Origin((8.f+Index*TowerStride)*BuildScale,Build.Min.Y+31.f*BuildScale);
        return FBox2D(Origin,Origin+FVector2D(TileSize,TileSize+PriceHeight)*BuildScale);
    }
    FBox2D CommandTile(int32 Index) const {
        const FVector2D Origin((CommandGap+Index*CommandStride)*WidgetScale,Commands.Min.Y+5.f*WidgetScale);
        return FBox2D(Origin,Origin+FVector2D(CommandWidth,CommandHeight)*WidgetScale);
    }
    FVector2D AbilityOffset(int32 Index) const {
        const int32 Col=Index%AbilityColumns,Row=Index/AbilityColumns;
        return FVector2D(CommandGap+Col*CommandStride,Row*AbilityRow)*WidgetScale;
    }
    FVector2D AbilityPosition(float Index) const {
        const int32 Previous=FMath::FloorToInt(Index);
        return FMath::Lerp(AbilityOffset(Previous),AbilityOffset(Previous+1),Index-Previous);
    }
    FBox2D AbilityTile(float Index) const {
        const FVector2D Origin=FVector2D(0,AbilityY)+AbilityPosition(Index);
        return FBox2D(Origin,Origin+FVector2D(CommandWidth,CommandHeight)*WidgetScale);
    }
    FBox2D SkillTile(int32 Index) const {
        const int32 DefenseCount=int32(ESiegeAbility::Artillery);
        const bool Attack=Index>=DefenseCount;
        const int32 Col=Attack?Index-DefenseCount:Index;
        const FVector2D Origin=SkillPanel.Min+FVector2D(SkillInset+Col*SkillStride,Attack?197:67);
        return FBox2D(Origin,Origin+FVector2D(SkillWidth,SkillHeight));
    }
    static bool Contains(const FBox2D& Bounds,const FVector2D& Point) {
        return Point.X>=Bounds.Min.X&&Point.X<Bounds.Max.X&&Point.Y>=Bounds.Min.Y&&Point.Y<Bounds.Max.Y;
    }
    bool Covers(const FVector2D& Point,bool bShowKronex,bool bShowAbilities=false) const {
        return Contains(Build,Point)||Contains(Commands,Point)||Contains(Abilities,Point)||
            (bShowKronex&&Contains(Kronex,Point))||(bShowAbilities&&Contains(SkillPanel,Point));
    }

    int32 AbilityColumns;
    float BuildScale,WidgetScale;
    float AbilityY,PlusIndex;
    FBox2D Build,Commands,Abilities,Kronex,SkillPanel;
};
}
