#include "SiegeWorld.h"
#include "SiegeHUDStyle.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "RenderUtils.h"
#include "SceneView.h"

using namespace SiegeHUDStyle;

namespace {
using E=ESiegeAbility;

FLinearColor AbilityColor(E Ability) {
    if(Ability==E::Bounty||Ability==E::SupplyDrop||Ability==E::NuclearStrike)return Gold;
    if(Ability==E::BlackSun)return FLinearColor(FColor(186,116,240));
    return Ability<E::Artillery?Teal:Danger;
}

void AddTriangle(FCanvasTriangleItem& Item,FVector2D A,FVector2D B,FVector2D C,
                 FLinearColor ColorA,FLinearColor ColorB,FLinearColor ColorC) {
    auto& Triangle=Item.TriangleList.AddDefaulted_GetRef();
    Triangle.V0_Pos=A;Triangle.V1_Pos=B;Triangle.V2_Pos=C;
    Triangle.V0_Color=ColorA;Triangle.V1_Color=ColorB;Triangle.V2_Color=ColorC;
}

void DrawBlackSun(UCanvas& Canvas,FVector2D Center,float Radius,FLinearColor Accent,float Opacity) {
    constexpr int32 Segments=48;
    constexpr float Radii[]={0.f,.77f,.89f,1.f,1.52f};
    const FLinearColor Colors[]={FLinearColor(.012f,.006f,.019f,Opacity),
        FLinearColor(.022f,.008f,.036f,Opacity),Accent.CopyWithNewOpacity(.91f*Opacity),
        Accent.CopyWithNewOpacity(.26f*Opacity),Accent.CopyWithNewOpacity(0.f)};
    FCanvasTriangleItem Item(FCanvasUVTri{},GWhiteTexture);
    Item.BlendMode=SE_BLEND_Translucent;
    Item.TriangleList.Reset(Segments*7);
    for(int32 I=0;I<Segments;++I) {
        const double Angle=2.*PI*I/Segments,NextAngle=2.*PI*(I+1)/Segments;
        const FVector2D A=FVector2D(FMath::Cos(Angle),FMath::Sin(Angle))*Radius;
        const FVector2D B=FVector2D(FMath::Cos(NextAngle),FMath::Sin(NextAngle))*Radius;
        AddTriangle(Item,Center,Center+A*Radii[1],Center+B*Radii[1],Colors[0],Colors[1],Colors[1]);
        for(int32 Band=2;Band<UE_ARRAY_COUNT(Radii);++Band) {
            const FVector2D InnerA=Center+A*Radii[Band-1],InnerB=Center+B*Radii[Band-1];
            const FVector2D OuterA=Center+A*Radii[Band],OuterB=Center+B*Radii[Band];
            AddTriangle(Item,InnerA,OuterA,OuterB,Colors[Band-1],Colors[Band],Colors[Band]);
            AddTriangle(Item,InnerA,OuterB,InnerB,Colors[Band-1],Colors[Band],Colors[Band-1]);
        }
    }
    Canvas.DrawItem(Item);
}
}

bool ASiegeHUD::HandleAbilityInput(const FEdgeDocks& Docks,bool PointerInWorld,FVector2D Screen) {
    if(Game->Finished||Game->MenuOpen)return false;
    if(FEdgeDocks::Contains(Docks.AbilityTile(Docks.PlusIndex),Mouse)) {
        const bool Open=!Game->AbilityMenuOpen;
        Game->CancelAbilityInput();
        Game->CancelPlacement();
        Game->SetTowerCommand(ESiegeTowerCommand::None);
        Game->Selected=INDEX_NONE;
        Game->AbilityMenuOpen=Open;
        return true;
    }
    if(Game->AbilityMenuOpen&&FEdgeDocks::Contains(Docks.SkillPanel,Mouse)) {
        for(int32 I=0;I<SiegeAbilityCount;++I) {
            if(FEdgeDocks::Contains(Docks.SkillTile(I),Mouse)){Game->LearnAbility(E(I));break;}
        }
        return true;
    }
    for(int32 I=0;I<Game->AbilityProgress.Learned.Num()&&I<=Docks.PlusIndex-.9f;++I) {
        if(FEdgeDocks::Contains(Docks.AbilityTile(I),Mouse)) {
            Game->SelectAbility(Game->AbilityProgress.Learned[I].Ability);
            return true;
        }
    }
    if(Game->AbilityMenuOpen) {
        Game->AbilityMenuOpen=false;
        return PointerInWorld;
    }
    if(Game->AimedAbility==E::None||!PointerInWorld)return false;
    FVector2D Center;
    if(Game->ScreenToWorld(Screen,Center))Game->CastAbility(Game->AimedAbility,Center);
    return true;
}

void ASiegeHUD::AbilityPortrait(ESiegeAbility Ability,FVector2D Origin,float Size) {
    // The three atlases have the same cell geometry. Padding carries the edge texels.
    constexpr float Pitch=68.f,Atlas=3.f*Pitch;
    const float Pixels=Size*Scale;
    const int32 Density=Pixels<=64.f?0:Pixels<=128.f?1:2;
    const int32 Index=int32(Ability);
    DrawTexture(Game->AbilityPortraits[Density],Origin.X*Scale,Origin.Y*Scale,Pixels,Pixels,
        ((Index%3)*Pitch+2.f)/Atlas,((Index/3)*Pitch+2.f)/Atlas,64.f/Atlas,64.f/Atlas,FLinearColor::White,BLEND_Opaque);
}

void ASiegeHUD::AbilityDock(const FEdgeDocks& Docks) {
    const FBox2D& Panel=Docks.Abilities;
    const auto& Progress=Game->AbilityProgress;
    const bool Enabled=!Game->Finished&&!Game->MenuOpen;
    Frame(0,Panel.Min.Y,Panel.GetSize().X,Panel.GetSize().Y,Gold,.87f);
    Rect(5,Panel.Min.Y+3,Panel.GetSize().X-10,1,EdgeColor);

    const float Unit=Docks.BuildScale,ArtSize=(FEdgeDocks::TileSize-2)*Unit;
    const float FooterY=FEdgeDocks::TileSize*Unit,CaptionSize=11.f*Unit;

    E Tooltip=E::None;
    float TooltipY=0.f;
    for(int32 I=0;I<Progress.Learned.Num();++I) {
        const auto& Item=Progress.Learned[I];
        const auto& Spec=SiegeAbilitySpec(Item.Ability);
        const float Remaining=FMath::Max(0.f,Item.ReadyAt-Game->GameTime);
        const bool Hover=Enabled&&I<=Docks.PlusIndex-.9f&&FEdgeDocks::Contains(Docks.AbilityTile(I),Mouse);
        const bool Active=Game->AimedAbility==Item.Ability;
        const auto Bounds=Docks.AbilityTile(I);
        const auto Color=AbilityColor(Item.Ability);
        const float X=Bounds.Min.X,Y=Bounds.Min.Y,W=Bounds.GetSize().X,H=Bounds.GetSize().Y;
        Rect(X,Y,W,H,Active||Hover?Gold:Bronze);
        AbilityPortrait(Item.Ability,Bounds.Min+FVector2D(Unit),ArtSize);
        if(Remaining>0.f)Rect(X+Unit,Y+Unit,ArtSize,ArtSize,GlassDark.CopyWithNewOpacity(.43f));
        Rect(X+Unit,Y+FooterY,ArtSize,H-FooterY-Unit,Active?FMath::Lerp(GlassDark,Color,.22f):GlassDark);
        const FString Label=Remaining>0.f?FString::Printf(TEXT("%d с"),FMath::CeilToInt(Remaining)):Spec.ShortName;
        Text(Label,Bounds.GetCenter().X,Y+FooterY+2*Unit,CaptionSize,Remaining>0.f?Muted:Ivory,true);
        if(Remaining>0.f)Rect(X+Unit,Bounds.Max.Y-2*Unit,ArtSize*(1.f-Remaining/Spec.Cooldown),Unit,Color);
        if(Hover){Tooltip=Item.Ability;TooltipY=Y;}
    }

    const FBox2D Plus=Docks.AbilityTile(Docks.PlusIndex);
    const float X=Plus.Min.X,Y=Plus.Min.Y,W=Plus.GetSize().X,H=Plus.GetSize().Y;
    const bool Hover=Enabled&&FEdgeDocks::Contains(Plus,Mouse);
    bool CanLearn=false;
    for(int32 I=0;I<SiegeAbilityCount&&!CanLearn;++I)CanLearn=Game->CanLearnAbility(E(I));
    ControlSurface(X,Y,W,H,Gold,Hover,Game->AbilityMenuOpen,Enabled);
    AbilityPlus({Plus.GetCenter().X,Y+FooterY*.5f},44.f*Unit,CanLearn||Game->AbilityMenuOpen?Gold:Ivory);
    Rect(X+4*Unit,Y+FooterY,W-8*Unit,Unit,EdgeColor);
    Text(FString::Printf(TEXT("%d ОП"),Progress.AvailableXP(Game->Kills)),Plus.GetCenter().X,
        Y+FooterY+2*Unit,CaptionSize,CanLearn?Gold:Ivory,true,CanLearn);
    if(CanLearn)Rect(Plus.Max.X-8*Unit,Y+5*Unit,3*Unit,3*Unit,Gold);

    if(Game->AbilityMenuOpen)return;
    const float TooltipX=Docks.Abilities.Max.X+8.f;
    if(Tooltip!=E::None) {
        const auto& Spec=SiegeAbilitySpec(Tooltip);
        Frame(TooltipX,TooltipY-12,488,49,AbilityColor(Tooltip),.98f);
        Text(Spec.Name,TooltipX+11,TooltipY-7,14,Ivory,false,true);
        Text(Spec.Description,TooltipX+11,TooltipY+11,12,Muted);
    } else if(Hover) {
        Frame(TooltipX,Y-2,180,29,Gold,.98f);
        Text(TEXT("Изучить способности"),TooltipX+10,Y+3,13,Ivory);
    }
}

void ASiegeHUD::AbilityMenu(const FEdgeDocks& Docks) {
    const FBox2D Panel=Docks.SkillPanel;
    const float X=Panel.Min.X,Y=Panel.Min.Y,W=Panel.GetSize().X;
    const auto& Progress=Game->AbilityProgress;
    Frame(X,Y,W,Panel.GetSize().Y,Gold,.97f);
    Text(TEXT("СПОСОБНОСТИ"),X+14,Y+11,19,Ivory,false,true);
    Text(FString::Printf(TEXT("ОПЫТ  %d"),Progress.AvailableXP(Game->Kills)),X+W-65,Y+14,14,Gold,true,true);
    Rect(X+13,Y+38,W-26,1,EdgeColor);
    Text(TEXT("ЗАЩИТА"),X+14,Y+47,14,Teal,false,true);
    Text(TEXT("АТАКА"),X+14,Y+177,14,Danger,false,true);

    E Hovered=E::None;
    for(int32 I=0;I<SiegeAbilityCount;++I) {
        const auto Ability=E(I);
        const auto& Spec=SiegeAbilitySpec(Ability);
        const auto Bounds=Docks.SkillTile(I);
        const float Left=Bounds.Min.X,Top=Bounds.Min.Y;
        const float Center=Bounds.GetCenter().X;
        const bool Hover=FEdgeDocks::Contains(Bounds,Mouse);
        const bool Learned=Progress.Find(Ability)!=nullptr;
        const bool Available=Game->CanLearnAbility(Ability);
        const bool Unlocked=Spec.Previous==E::None||Progress.Find(Spec.Previous);
        const FLinearColor Accent=AbilityColor(Ability);
        if(Spec.Previous!=E::None)Rect(Left-11,Top+33,11,2,Unlocked?Accent:EdgeColor);
        ControlSurface(Left,Top,FEdgeDocks::SkillWidth,FEdgeDocks::SkillHeight,Accent,Hover,Learned,Unlocked);
        const float ArtSize=(FEdgeDocks::TileSize-2)*Docks.BuildScale;
        const FVector2D Art(Center-ArtSize*.5f,Top+4);
        AbilityPortrait(Ability,Art,ArtSize);
        if(!Unlocked)Rect(Art.X,Art.Y,ArtSize,ArtSize,GlassDark.CopyWithNewOpacity(.38f));

        const FString Name=Spec.Name;
        int32 Wrap=Name.Len();
        if(Wrap>14) {
            Wrap=FMath::Min(Wrap-1,15);
            while(Wrap>0&&Name[Wrap]!=' ')--Wrap;
            if(Wrap==0)Wrap=Name.Len();
        }
        Text(Name.Left(Wrap),Center,Top+64,11,Unlocked?Ivory:Muted,true,Learned);
        if(Wrap<Name.Len())Text(Name.Mid(Wrap+1),Center,Top+75,11,Unlocked?Ivory:Muted,true,Learned);
        const FString Status=Learned?TEXT("✓"):Unlocked?FString::Printf(TEXT("%d ОП"),Spec.Cost):TEXT("—");
        Text(Status,Center,Top+87,11,Learned?Accent:Available?Gold:Muted,true,Learned);
        if(Hover)Hovered=Ability;
    }

    Rect(X+13,Y+306,W-26,1,EdgeColor);
    if(Hovered==E::None) {
        Text(TEXT("За каждого убитого врага начисляется 1 очко опыта."),X+14,Y+315,13,Ivory);
        Text(TEXT("Выберите первый доступный навык в любой ветке."),X+14,Y+337,13,Muted);
        return;
    }
    const auto& Spec=SiegeAbilitySpec(Hovered);
    const FString Description=Spec.Description;
    int32 Split=Description.Len();
    if(Split>68) {
        Split=68;
        while(Split>0&&Description[Split]!=' ')--Split;
    }
    Text(Description.Left(Split),X+14,Y+313,13,Ivory);
    if(Split<Description.Len())Text(Description.Mid(Split+1),X+14,Y+330,13,Ivory);
    FString Hint;
    if(Progress.Find(Hovered))Hint=TEXT("Навык изучен");
    else if(Spec.Previous!=E::None&&!Progress.Find(Spec.Previous))
        Hint=FString::Printf(TEXT("Сначала изучите «%s»"),SiegeAbilitySpec(Spec.Previous).Name);
    else if(Game->CanLearnAbility(Hovered))Hint=FString::Printf(TEXT("ЛКМ — изучить за %d ОП"),Spec.Cost);
    else Hint=FString::Printf(TEXT("Нужно ещё %d ОП"),FMath::Max(0,Spec.Cost-Progress.AvailableXP(Game->Kills)));
    Text(Hint,X+14,Y+351,13,Gold,false,true);
    if(Spec.Cooldown>0.f)
        Text(FString::Printf(TEXT("Перезарядка %.0f с"),Spec.Cooldown),X+W-80,Y+351,12,Muted,true);
}

void ASiegeHUD::DrawAbilityArea(FVector2D Center,float Radius,FLinearColor Color,float Fill) {
    const auto* LocalPlayer=PlayerOwner->GetLocalPlayer();
    FSceneViewProjectionData Projection;
    if(!LocalPlayer||!LocalPlayer->ViewportClient||
       !LocalPlayer->GetProjectionData(LocalPlayer->ViewportClient->Viewport,Projection))return;
    const FMatrix Matrix=Projection.ComputeViewProjectionMatrix();
    const FIntRect View=Projection.GetConstrainedViewRect();
    const auto Project=[&](FVector2D Ground,FVector2D& Out) {
        return FSceneView::ProjectWorldToScreen(Game->WorldAt(Ground.X,Ground.Y,24),View,Matrix,Out);
    };
    constexpr int32 Segments=64;
    FVector2D Origin,Edge[Segments],Rim[Segments];
    if(!Project(Center,Origin))return;
    for(int32 I=0;I<Segments;++I) {
        const double Angle=2.*PI*I/Segments;
        const FVector2D Offset=FVector2D(FMath::Cos(Angle),FMath::Sin(Angle))*Radius;
        if(!Project(Center+Offset,Edge[I])||!Project(Center+Offset*.974,Rim[I]))return;
    }
    FCanvasTriangleItem Item(FCanvasUVTri{},GWhiteTexture);
    Item.BlendMode=SE_BLEND_Translucent;
    Item.TriangleList.Reset(Segments*3);
    const FLinearColor Tint=Color.CopyWithNewOpacity(Fill*Color.A),Clear=Color.CopyWithNewOpacity(0.f);
    for(int32 I=0;I<Segments;++I) {
        const int32 Next=(I+1)%Segments;
        AddTriangle(Item,Origin,Rim[I],Rim[Next],Tint,Tint,Tint);
        AddTriangle(Item,Rim[I],Edge[I],Edge[Next],Color,Clear,Clear);
        AddTriangle(Item,Rim[I],Edge[Next],Rim[Next],Color,Clear,Color);
    }
    Canvas->DrawItem(Item);
}

void ASiegeHUD::AbilityWorldEffects(bool PointerInWorld,FVector2D Screen) {
    const auto& Progress=Game->AbilityProgress;
    const float Remaining=Progress.TimeStopUntil-Game->GameTime;
    if(Remaining>0.f) {
        Frame(705,108,190,27,Teal,.93f);
        Text(FString::Printf(TEXT("ВРЕМЯ ОСТАНОВЛЕНО  %d с"),FMath::CeilToInt(Remaining)),800,114,13,Teal,true,true);
    }
    for(const auto& Area:Progress.Areas) {
        const auto& Spec=SiegeAbilitySpec(Area.Ability);
        const float Age=Game->GameTime-Area.StartedAt;
        const float Fade=FMath::Clamp((Spec.Duration-Age)*1.6f,0.f,1.f);
        const FLinearColor Accent=AbilityColor(Area.Ability);
        DrawAbilityArea(Area.Center,Spec.Radius,Accent.CopyWithNewOpacity(Fade*.64f),.095f);
        if(Area.Ability==E::Shield||Area.Ability==E::AreaRepair) {
            const float Pulse=FMath::Frac(Age*(Area.Ability==E::Shield?.85f:1.15f));
            DrawAbilityArea(Area.Center,Spec.Radius*FMath::Lerp(.15f,1.f,Pulse),Accent.CopyWithNewOpacity(.48f*(1.f-Pulse)*Fade),.05f);
        } else if(Area.Ability==E::BlackSun||Area.Ability==E::NuclearStrike) {
            const bool Black=Area.Ability==E::BlackSun;
            const float SinceImpact=Age-Area.ImpactsDone*Spec.ImpactInterval;
            const float Pulse=FMath::Clamp(SinceImpact/(Black?.6f:1.15f),0.f,1.f);
            if(Area.ImpactsDone>0)
                DrawAbilityArea(Area.Center,Spec.Radius*FMath::Lerp(.17f,1.f,Pulse),Accent.CopyWithNewOpacity((1.f-Pulse)*Fade),.30f);
            const FVector Ground=Game->WorldAt(Area.Center.X,Area.Center.Y,24);
            FVector2D Top,Bottom;
            if(!PlayerOwner->ProjectWorldLocationToScreen(Ground,Bottom)||
               !PlayerOwner->ProjectWorldLocationToScreen(Ground+FVector(0,0,Black?900.:1800.),Top))continue;
            const float Opacity=Black?Fade*(1.f-Pulse)*.82f:Area.ImpactsDone==0?Fade*.8f:0.f;
            if(Opacity>0.f) {
                const FVector2D Source=Black?Top:FMath::Lerp(Top,Bottom,FMath::Clamp(Age/Spec.ImpactInterval,0.f,1.f));
                const FVector2D Target=Black?Bottom:FMath::Lerp(Top,Bottom,FMath::Clamp(Age/Spec.ImpactInterval+.13f,0.f,1.f));
                const FVector2D Side=(Target-Source).GetRotated(90).GetSafeNormal()*Scale*(Black?19.f:5.f);
                FCanvasTriangleItem Beam(FCanvasUVTri{},GWhiteTexture);
                Beam.BlendMode=SE_BLEND_Translucent;
                Beam.TriangleList.Reset(2);
                const auto Glow=Accent.CopyWithNewOpacity(Opacity),Edge=Accent.CopyWithNewOpacity(0.f);
                const auto Contact=FMath::Lerp(Accent,Ivory,.53f).CopyWithNewOpacity(Opacity);
                AddTriangle(Beam,Source-Side,Source,Target,Edge,Glow,Contact);
                AddTriangle(Beam,Source,Source+Side,Target,Glow,Edge,Contact);
                Canvas->DrawItem(Beam);
            }
            if(Black)DrawBlackSun(*Canvas,Top,Scale*(21.f+12.f*(1.f-Pulse)),Accent,Fade);
        }
    }
    if(!PointerInWorld||Game->AimedAbility==E::None)return;
    FVector2D Ground;
    if(Game->ScreenToWorld(Screen,Ground)) {
        const auto& Spec=SiegeAbilitySpec(Game->AimedAbility);
        const FLinearColor Accent=AbilityColor(Game->AimedAbility);
        DrawAbilityArea(Ground,Spec.Radius,Accent,.12f);
        const FVector2D Cursor=Screen/Scale;
        const float Y=FMath::Clamp(float(Cursor.Y+19),9.f,Canvas->ClipY/Scale-36.f);
        const float X=FMath::Clamp(float(Cursor.X-96),6.f,1402.f);
        Frame(X,Y,192,25,Accent,.93f);
        Text(Spec.Name,X+96,Y+5,13,Accent,true,true);
    }
}
