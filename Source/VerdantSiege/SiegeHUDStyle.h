#pragma once

#include "Math/Box2D.h"
#include "Math/Color.h"
#include "SiegeAbilities.h"

namespace SiegeHUDStyle {
inline const FLinearColor Ivory(FColor(240,233,213));
inline const FLinearColor Muted(FColor(191,183,160));
inline const FLinearColor Gold(FColor(244,204,112));
inline const FLinearColor Bronze(FColor(167,149,109));
inline const FLinearColor EdgeColor(FColor(134,121,94,176));
inline const FLinearColor Shadow(FColor(17,15,14,170));
inline const FLinearColor Danger(FColor(248,127,102));
inline const FLinearColor Ready(FColor(171,217,136));
inline const FLinearColor Teal(FColor(140,213,214));
inline const FLinearColor GlassLight(FColor(75,66,52));
inline const FLinearColor GlassDark(FColor(32,31,30));

struct FEdgeDocks {
    static constexpr float TileSize=60.f,PriceHeight=19.f,TowerStride=61.f;
    static constexpr float CommandWidth=52.f,CommandHeight=50.f;
    static constexpr int32 AbilityColumns=3;
    static constexpr float AbilityGap=4.f,AbilityStep=3.5f;
    static constexpr float AbilityRow=TileSize+PriceHeight+AbilityGap+(AbilityColumns-1)*AbilityStep;
    static constexpr float SkillWidth=92.f,SkillHeight=101.f,SkillPanelWidth=534.f,SkillPanelHeight=374.f;

    FEdgeDocks(float Height,int32 TowerCount,int32 LearnedCount=0,float Slide=1.f) {
        BuildScale=FMath::Min(1.f,Height/900.f);
        const float BuildHeight=(37.f+TileSize+PriceHeight)*BuildScale;
        Build=FBox2D({0,Height-BuildHeight},{(15.f+TowerStride*TowerCount)*BuildScale,Height});
        const float LastCardBottom=AbilityOffset(SiegeAbilityCount).Y+(TileSize+PriceHeight)*BuildScale;
        const float CommandY=FMath::Max(112.f,FMath::Min(Height*.44f,float(Build.Min.Y)-LastCardBottom-120.f));
        Commands=FBox2D({0,CommandY},{116,CommandY+60});
        AbilityY=Commands.Max.Y+8.f;
        PlusIndex=LearnedCount==0?0.f:LearnedCount-1+Slide;
        const float AbilityWidth=(FMath::Min(LearnedCount+1,AbilityColumns)*(TileSize+AbilityGap)+4.f)*BuildScale;
        Abilities=FBox2D({0,Commands.Max.Y},{FMath::Max(116.f,AbilityWidth),AbilityTile(PlusIndex).Max.Y+4.f});
        Kronex=FBox2D({0,Abilities.Max.Y+6},{164,Abilities.Max.Y+40});
        const float PanelX=FMath::Max(116.f,(AbilityColumns*(TileSize+AbilityGap)+4.f)*BuildScale)+10.f;
        const float PanelY=FMath::Max(6.f,FMath::Min(float(Commands.Min.Y+24.f),float(Build.Min.Y-SkillPanelHeight-10.f)));
        const FVector2D PanelOrigin(PanelX,PanelY);
        SkillPanel=FBox2D(PanelOrigin,PanelOrigin+FVector2D(SkillPanelWidth,SkillPanelHeight));
    }

    FBox2D TowerTile(int32 Index) const {
        const FVector2D Origin((8.f+Index*TowerStride)*BuildScale,Build.Min.Y+31.f*BuildScale);
        return FBox2D(Origin,Origin+FVector2D(TileSize,TileSize+PriceHeight)*BuildScale);
    }
    FBox2D CommandTile(int32 Index) const {
        const FVector2D Origin(4.f+Index*(CommandWidth+4.f),Commands.Min.Y+5.f);
        return FBox2D(Origin,Origin+FVector2D(CommandWidth,CommandHeight));
    }
    FVector2D AbilityOffset(int32 Index) const {
        const int32 Col=Index%AbilityColumns,Row=Index/AbilityColumns;
        return FVector2D(4.f+Col*(TileSize+AbilityGap),Row*AbilityRow+Col*AbilityStep)*BuildScale;
    }
    FBox2D AbilityTile(float Index) const {
        const int32 Previous=FMath::FloorToInt(Index);
        const FVector2D Origin=FVector2D(0,AbilityY)+FMath::Lerp(AbilityOffset(Previous),AbilityOffset(Previous+1),Index-Previous);
        return FBox2D(Origin,Origin+FVector2D(TileSize,TileSize+PriceHeight)*BuildScale);
    }
    FBox2D SkillTile(int32 Index) const {
        const int32 DefenseCount=int32(ESiegeAbility::Artillery);
        const bool Attack=Index>=DefenseCount;
        const int32 Col=Attack?Index-DefenseCount:Index;
        const FVector2D Origin=SkillPanel.Min+FVector2D(14+Col*103,Attack?197:67);
        return FBox2D(Origin,Origin+FVector2D(SkillWidth,SkillHeight));
    }
    static bool Contains(const FBox2D& Bounds,const FVector2D& Point) {
        return Point.X>=Bounds.Min.X&&Point.X<Bounds.Max.X&&Point.Y>=Bounds.Min.Y&&Point.Y<Bounds.Max.Y;
    }
    bool Covers(const FVector2D& Point,bool bShowKronex,bool bShowAbilities=false) const {
        return Contains(Build,Point)||Contains(Commands,Point)||Contains(Abilities,Point)||
            (bShowKronex&&Contains(Kronex,Point))||(bShowAbilities&&Contains(SkillPanel,Point));
    }

    float BuildScale;
    float AbilityY,PlusIndex;
    FBox2D Build,Commands,Abilities,Kronex,SkillPanel;
};
}
