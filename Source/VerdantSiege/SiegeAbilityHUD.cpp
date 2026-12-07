#include "SiegeWorld.h"
#include "Components/StaticMeshComponent.h"
#include "SiegeHUDStyle.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Texture2D.h"
#include "GameFramework/PlayerController.h"
#include "RenderUtils.h"
#include "SceneView.h"
#include "TextureResource.h"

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

void ASiegeHUD::AbilityPortrait(ESiegeAbility Ability,const FBox2D& Bounds,float Dim,bool Highlight,bool FitFrame) {
    constexpr float Pitch=68.f,Atlas=3.f*Pitch;
    const int32 Column=int32(Ability)%3,Row=int32(Ability)/3;
    const FVector2D UVOrigin=(FVector2D(Column,Row)*Pitch+FVector2D(2.f))/Atlas;

    // The bronze contour sits a little higher in each row of the 418 px master cells.
    // The atlas export removes one source pixel on each side before resizing.
    struct FFrameOutline { float Left,Top,RightInset,BottomInset,UpperCut,LowerCut; };
    static constexpr FFrameOutline Frames[]={
        {14,18,14,14,107,105}, {14,12,13,17,101,107}, {13,5,13,16,95,106}
    };
    const auto& [L,T,RI,BI,Upper,Lower]=Frames[Row];
    constexpr float Last=417.f,Cell=416.f;
    const float Right=Last-RI,Bottom=Last-BI;
    const FVector2D FaceMin=FitFrame?FVector2D(L,T):FVector2D(1.f);
    const FVector2D FaceSize=FitFrame?FVector2D(Right-L,Bottom-T):FVector2D(Cell);
    const FVector2D ScreenScale=Bounds.GetSize()*Scale/FaceSize;
    const FVector2D ScreenOrigin=Bounds.Min*Scale-FaceMin*ScreenScale;
    const double Pixels=FMath::Max(ScreenScale.X,ScreenScale.Y)*Cell;
    const int32 Density=Pixels<=64.?0:Pixels<=128.?1:2;
    const FVector2D Rim[]={
        {Upper-T,T},{Last-Upper+T,T},{Right,Upper-RI},{Right,Last-Lower+RI},
        {Last-Lower+BI,Bottom},{Lower-BI,Bottom},{L,Last-Lower+L},{L,Upper-L}
    };
    const FVector2D Mid(209.f);
    const double Feather=FMath::Min(1.,1.6/Pixels);
    FLinearColor Ink=FMath::Lerp(FLinearColor::White,GlassDark,Dim);
    if(Highlight)Ink=FMath::Lerp(Ink,Gold,.12f)*1.12f;
    Ink.A=1.f;
    const FLinearColor Clear=Ink.CopyWithNewOpacity(0.f);
    FCanvasTriangleItem Portrait(FCanvasUVTri{},Game->AbilityPortraits[Density]->GetResource());
    Portrait.BlendMode=SE_BLEND_Translucent;
    Portrait.TriangleList.Reset(3*UE_ARRAY_COUNT(Rim));
    const auto Add=[&](FVector2D A,FVector2D B,FVector2D C,FLinearColor CA,FLinearColor CB,FLinearColor CC) {
        AddTriangle(Portrait,ScreenOrigin+A*ScreenScale,ScreenOrigin+B*ScreenScale,ScreenOrigin+C*ScreenScale,CA,CB,CC);
        auto& Tri=Portrait.TriangleList.Last();
        const auto UV=[&](FVector2D Point){return UVOrigin+(Point-FVector2D(1.f))*(64.f/(Atlas*Cell));};
        Tri.V0_UV=UV(A);Tri.V1_UV=UV(B);Tri.V2_UV=UV(C);
    };
    for(int32 I=0;I<UE_ARRAY_COUNT(Rim);++I) {
        const FVector2D A=Rim[I],B=Rim[(I+1)%UE_ARRAY_COUNT(Rim)];
        const FVector2D InnerA=FMath::Lerp(A,Mid,Feather),InnerB=FMath::Lerp(B,Mid,Feather);
        Add(Mid,InnerA,InnerB,Ink,Ink,Ink);
        Add(InnerA,A,B,Ink,Clear,Clear);
        Add(InnerA,B,InnerB,Ink,Clear,Ink);
    }
    Canvas->DrawItem(Portrait);
}

void ASiegeHUD::AbilityDock(const FEdgeDocks& Docks) {
    const FBox2D& Panel=Docks.Abilities;
    const auto& Progress=Game->AbilityProgress;
    const bool Enabled=!Game->Finished&&!Game->MenuOpen;
    Frame(0,Panel.Min.Y,Panel.GetSize().X,Panel.GetSize().Y,EdgeColor,.87f);
    const float Unit=Docks.WidgetScale;
    Rect(5*Unit,Panel.Min.Y+3*Unit,Panel.GetSize().X-10*Unit,Unit,EdgeColor);

    E Tooltip=E::None;
    float TooltipY=0.f,TooltipCooldown=0.f;
    for(int32 I=0;I<Progress.Learned.Num();++I) {
        const auto& Item=Progress.Learned[I];
        const float Remaining=FMath::Max(0.f,Item.ReadyAt-Game->GameTime);
        const bool Hover=Enabled&&I<=Docks.PlusIndex-.9f&&FEdgeDocks::Contains(Docks.AbilityTile(I),Mouse);
        const bool Active=Game->AimedAbility==Item.Ability;
        const auto Bounds=Docks.AbilityTile(I);
        AbilityPortrait(Item.Ability,Bounds,Remaining>0.f?.43f:0.f,Active||Hover,true);
        if(Hover){Tooltip=Item.Ability;TooltipY=Bounds.Min.Y;TooltipCooldown=Remaining;}
    }

    const FBox2D Plus=Docks.AbilityTile(Docks.PlusIndex);
    const float Y=Plus.Min.Y;
    const bool Hover=Enabled&&FEdgeDocks::Contains(Plus,Mouse);
    bool CanLearn=false;
    for(int32 I=0;I<SiegeAbilityCount&&!CanLearn;++I)CanLearn=Game->CanLearnAbility(E(I));
    DrawAbilityPlusSurface(*Canvas,Plus,Scale,CanLearn,GetWorld()->GetRealTimeSeconds());
    AbilityPlus(Plus.GetCenter(),FEdgeDocks::CommandGlyphSize*Unit,CanLearn?Gold:Ivory);

    if(Game->AbilityMenuOpen)return;
    const float TooltipX=Docks.Abilities.Max.X+8.f;
    if(Tooltip!=E::None) {
        const auto& Spec=SiegeAbilitySpec(Tooltip);
        Frame(TooltipX,TooltipY-12,488,49,AbilityColor(Tooltip),.98f);
        const FString Title=TooltipCooldown>0.f?FString::Printf(TEXT("%s · %d с"),Spec.Name,FMath::CeilToInt(TooltipCooldown)):Spec.Name;
        Text(Title,TooltipX+11,TooltipY-7,14,Ivory,false,true);
        Text(Spec.Description,TooltipX+11,TooltipY+11,12,Muted);
    } else if(Hover) {
        Frame(TooltipX,Y-2,180,29,CanLearn?Gold:EdgeColor,.98f);
        Text(TEXT("Изучить способности"),TooltipX+10,Y+3,13,Ivory);
    }
}

void ASiegeHUD::AbilityMenu(const FEdgeDocks& Docks) {
    const FBox2D Panel=Docks.SkillPanel;
    const float X=Panel.Min.X,Y=Panel.Min.Y,W=Panel.GetSize().X;
    const auto& Progress=Game->AbilityProgress;
    const bool FreeLearning=Game->UsesTestRules();
    Frame(X,Y,W,Panel.GetSize().Y,Gold,.97f);
    Text(TEXT("СПОСОБНОСТИ"),X+14,Y+11,19,Ivory,false,true);
    if(FreeLearning)Text(TEXT("ТЕСТОВЫЙ РЕЖИМ"),X+W-90,Y+14,14,Gold,true,true);
    else Text(FString::Printf(TEXT("ОПЫТ  %d"),Progress.AvailableXP(Game->Kills)),X+W-65,Y+14,14,Gold,true,true);
    Rect(X+13,Y+38,W-26,1,EdgeColor);
    Text(TEXT("ЗАЩИТА"),X+14,Y+47,14,AbilityDefenseBlue,false,true);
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
        const bool Unlocked=FreeLearning||Spec.Previous==E::None||Progress.Find(Spec.Previous);
        const bool Defense=Ability<E::Artillery;
        const FLinearColor Accent=Defense?AbilityDefenseBlue:Danger;
        if(Spec.Previous!=E::None) {
            const float Start=Docks.SkillTile(int32(Spec.Previous)).Max.X+2.f;
            const float Tip=Left-2.f,Head=Tip-6.f,ArrowY=Top+33.f;
            const FLinearColor Ink=Unlocked?Accent:Bronze.CopyWithNewOpacity(.83f);
            Rect(Start,ArrowY-.8f,Head-Start+1.f,1.6f,Ink);
            FCanvasTriangleItem Arrow(FVector2D(Head,ArrowY-4.f)*Scale,FVector2D(Tip,ArrowY)*Scale,
                FVector2D(Head,ArrowY+4.f)*Scale,GWhiteTexture);
            Arrow.BlendMode=SE_BLEND_Translucent;
            Arrow.SetColor(Ink);
            Canvas->DrawItem(Arrow);
        }
        DrawAbilitySkillSurface(*Canvas,Bounds,Scale,Defense,Learned,Hover);
        const float ArtSize=(FEdgeDocks::TileSize-2)*Docks.BuildScale;
        const FVector2D Art(Center-ArtSize*.5f,Top+4);
        AbilityPortrait(Ability,FBox2D(Art,Art+FVector2D(ArtSize)),Unlocked?0.f:.38f);

        const FString Name=Spec.Name;
        int32 Wrap=Name.Len();
        if(Wrap>14) {
            Wrap=FMath::Min(Wrap-1,15);
            while(Wrap>0&&Name[Wrap]!=' ')--Wrap;
            if(Wrap==0)Wrap=Name.Len();
        }
        Text(Name.Left(Wrap),Center,Top+64,11,Unlocked?Ivory:Muted,true,Learned);
        if(Wrap<Name.Len())Text(Name.Mid(Wrap+1),Center,Top+75,11,Unlocked?Ivory:Muted,true,Learned);
        const FString Status=Learned?TEXT("✓"):FreeLearning?TEXT("Бесплатно"):
            Unlocked?FString::Printf(TEXT("%d ОП"),Spec.Cost):TEXT("—");
        Text(Status,Center,Top+87,11,Learned?Accent:Available?Gold:Muted,true,Learned);
        if(Hover)Hovered=Ability;
    }

    Rect(X+13,Y+306,W-26,1,EdgeColor);
    if(Hovered==E::None) {
        if(FreeLearning)Text(TEXT("Любую способность можно изучить сразу."),X+14,Y+315,13,Ivory);
        else {
            Text(TEXT("За каждого убитого врага начисляется 1 очко опыта."),X+14,Y+315,13,Ivory);
            Text(TEXT("Выберите первый доступный навык в любой ветке."),X+14,Y+337,13,Muted);
        }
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
    else if(FreeLearning)Hint=TEXT("ЛКМ — изучить бесплатно");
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
        if(Area.FlightSequence||(Area.Ability==E::Shield&&Game->ShieldDome->GetStaticMesh()))continue;
        const auto& Spec=SiegeAbilitySpec(Area.Ability);
        const float Age=Game->GameTime-Area.StartedAt;
        const float Fade=FMath::Clamp((SiegeStrike::Duration(Area)-Age)*1.6f,0.f,1.f);
        const FLinearColor Accent=AbilityColor(Area.Ability);
        DrawAbilityArea(Area.Center,Spec.Radius,Accent.CopyWithNewOpacity(Fade*.64f),.095f);
        if(Area.Ability==E::Shield||Area.Ability==E::AreaRepair) {
            const float Pulse=FMath::Frac(Age*(Area.Ability==E::Shield?.85f:1.15f));
            DrawAbilityArea(Area.Center,Spec.Radius*FMath::Lerp(.15f,1.f,Pulse),Accent.CopyWithNewOpacity(.48f*(1.f-Pulse)*Fade),.05f);
        } else if(Area.Ability==E::BlackSun||Area.Ability==E::NuclearStrike) {
            const bool Black=Area.Ability==E::BlackSun;
            const float SinceImpact=Age-Area.ImpactsDone*(Black?.65f:Spec.ImpactInterval);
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
    FVector2D Ground=FVector2D::ZeroVector;
    const bool Aiming=PointerInWorld&&Game->AimedAbility!=E::None&&Game->ScreenToWorld(Screen,Ground);
    Game->DrawStrikeReticle(Aiming?Game->AimedAbility:E::None,Ground);
    if(Aiming) {
        const auto& Spec=SiegeAbilitySpec(Game->AimedAbility);
        const FLinearColor Accent=AbilityColor(Game->AimedAbility);
        if(!SiegeStrike::HasSequence(Game->AimedAbility))DrawAbilityArea(Ground,Spec.Radius,Accent,.12f);
        const FVector2D Cursor=Screen/Scale;
        const float Y=FMath::Clamp(float(Cursor.Y+19),9.f,Canvas->ClipY/Scale-36.f);
        const float X=FMath::Clamp(float(Cursor.X-96),6.f,1402.f);
        Frame(X,Y,192,25,Accent,.93f);
        Text(Spec.Name,X+96,Y+5,13,Accent,true,true);
    }
}
