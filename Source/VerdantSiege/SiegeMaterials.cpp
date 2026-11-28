#include "SiegeWorld.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture2D.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "ImageUtils.h"
#include "Misc/Paths.h"
#if WITH_EDITOR
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialExpressionPixelNormalWS.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionTwoSidedSign.h"
#include "UObject/SavePackage.h"
#include "Misc/PackageName.h"
#endif

namespace {
UTexture2D* LoadArt(const FString& Name,bool Repeat,bool SRGB=true,TextureFilter Filter=TF_MAX) {
    auto* T=FImageUtils::ImportFileAsTexture2D(FPaths::ProjectContentDir()/TEXT("Art")/Name);
    checkf(T && T->GetSizeX()<=2048 && T->GetSizeY()<=2048,TEXT("Invalid or oversized texture: %s"),*Name);
    T->SRGB=SRGB;
    T->NeverStream=true;
    T->LODGroup=TEXTUREGROUP_World;
    T->Filter=Filter==TF_MAX?(Repeat?TF_Default:TF_Nearest):Filter;
    T->AddressX=T->AddressY=Repeat?TA_Wrap:TA_Clamp;
    // Generate the complete mip pyramid once; no repeated per-frame image work.
    auto* D=T->GetPlatformData();
    if(D && D->PixelFormat==PF_B8G8R8A8 && D->Mips.Num()==1) {
        T->ReleaseResource(); int32 W=T->GetSizeX(),H=T->GetSizeY();
        TArray<FColor> Prev;Prev.SetNumUninitialized(W*H);
        FMemory::Memcpy(Prev.GetData(),D->Mips[0].BulkData.LockReadOnly(),W*H*4);D->Mips[0].BulkData.Unlock();
        while(W>1 || H>1) {
            int32 NW=FMath::Max(1,W/2),NH=FMath::Max(1,H/2);TArray<FColor> Next;Next.SetNumUninitialized(NW*NH);
            for(int32 Y=0;Y<NH;++Y)for(int32 X=0;X<NW;++X) {
                uint32 R=0,G=0,B=0,A=0;
                for(int32 DY=0;DY<2;++DY)for(int32 DX=0;DX<2;++DX) {
                    FColor C=Prev[FMath::Min(H-1,Y*2+DY)*W+FMath::Min(W-1,X*2+DX)];
                    uint32 Weight=Repeat?255:C.A;R+=uint32(C.R)*Weight;G+=uint32(C.G)*Weight;B+=uint32(C.B)*Weight;A+=C.A;
                }
                uint32 Weight=Repeat?1020:A;Next[Y*NW+X]=Weight?FColor(R/Weight,G/Weight,B/Weight,(A+2)/4):FColor(0,0,0,0);
            }
            auto* M=new FTexture2DMipMap();D->Mips.Add(M);M->SizeX=NW;M->SizeY=NH;M->SizeZ=1;
            M->BulkData.Lock(LOCK_READ_WRITE);FMemory::Memcpy(M->BulkData.Realloc(NW*NH*4),Next.GetData(),NW*NH*4);M->BulkData.Unlock();
            Prev=MoveTemp(Next);W=NW;H=NH;
        }
    }
    T->UpdateResource();return T;
}
#if WITH_EDITOR
template<class T>T* Expr(UMaterial* M) {auto* E=NewObject<T>(M);M->GetExpressionCollection().AddExpression(E);return E;}
UMaterial* MakeMaterial(const FString& Name,int32 Kind) {
    FString PackageName=TEXT("/Game/Materials/")+Name;
    if(auto* Existing=LoadObject<UMaterial>(nullptr,*(PackageName+TEXT(".")+Name)))return Existing;
    UPackage* Package=CreatePackage(*PackageName);
    auto* M=NewObject<UMaterial>(Package,*Name,RF_Public|RF_Standalone);
    M->SetShadingModel(Kind==4?MSM_TwoSidedFoliage:Kind==0||Kind==8||Kind==9||Kind==10?MSM_DefaultLit:MSM_Unlit); M->TwoSided=true;
    M->BlendMode=Kind==7||Kind==11?BLEND_Translucent:Kind==5?BLEND_Additive:Kind==2||Kind==0||Kind==4||Kind==8||Kind==9||Kind==10?BLEND_Opaque:BLEND_Masked;M->OpacityMaskClipValue=.25f;
    if(Kind==11)M->TwoSided=false;
    M->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes,true);
    auto* C=Expr<UMaterialExpressionCustom>(M);C->OutputType=CMOT_Float4;C->Inputs.Reset();
    auto Add=[&](FName Name,UMaterialExpression* E) {FCustomInput I;I.InputName=Name;I.Input.Expression=E;C->Inputs.Add(I);};
    auto Tex=[&](const TCHAR* N){auto* E=Expr<UMaterialExpressionTextureObjectParameter>(M);E->ParameterName=N;E->Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));Add(N,E);};
    auto* W=Expr<UMaterialExpressionWorldPosition>(M);
    auto* VN=Expr<UMaterialExpressionVertexNormalWS>(M);auto* N=Expr<UMaterialExpressionVertexInterpolator>(M);N->Input.Expression=VN;
    if(Kind==0) {
        Tex(TEXT("Grass"));Tex(TEXT("Rock"));Tex(TEXT("Dirt"));Tex(TEXT("Leafy"));Tex(TEXT("Dry"));Add(TEXT("W"),W);Add(TEXT("N"),N);
        auto* R=Expr<UMaterialExpressionScalarParameter>(M);R->ParameterName=TEXT("RockOnly");Add(TEXT("RockOnly"),R);
        auto* Cover=Expr<UMaterialExpressionVertexColor>(M);Add(TEXT("Cover"),Cover);
        auto* DuneField=Expr<UMaterialExpressionTextureObjectParameter>(M);
        DuneField->ParameterName=TEXT("DuneField");
        DuneField->Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
        auto AddSand=[&](UMaterialExpressionCustom* Target, bool WithDunes) {
            FCustomInput Input;
            Input.InputName=TEXT("Sand");
            Input.Input.Connect(4,Cover);
            Target->Inputs.Add(Input);
            if(WithDunes) {
                FCustomInput Field;
                Field.InputName=TEXT("Dunes");
                Field.Input.Expression=DuneField;
                Target->Inputs.Add(Field);
            }
        };
        AddSand(C,true);
        C->IncludeFilePaths.Add(TEXT("/VerdantSiege/Surface.ush"));
        C->Code=TEXT("VSSurface f; float3 wave=f.sandWaveField(Dunes,DunesSampler,W,N,Sand,RockOnly); return f.color(Grass,Leafy,Dry,Dirt,Rock,GrassSampler,W,N,RockOnly,Cover,Sand,wave.z);");
        auto* Micro=Expr<UMaterialExpressionCustom>(M);Micro->Inputs.Reset();Micro->OutputType=CMOT_Float3;
        auto MI=[&](FName Name,UMaterialExpression* E){FCustomInput I;I.InputName=Name;I.Input.Expression=E;Micro->Inputs.Add(I);};
        for(const TCHAR* NormalName:{TEXT("GrassNormal"),TEXT("RockNormal"),TEXT("DirtNormal"),TEXT("LeafyNormal"),TEXT("DryNormal")}){auto* TX=Expr<UMaterialExpressionTextureObjectParameter>(M);TX->ParameterName=NormalName;TX->Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));MI(NormalName,TX);}
        MI(TEXT("W"),W);MI(TEXT("N"),N);MI(TEXT("RockOnly"),R);MI(TEXT("Cover"),Cover);
        AddSand(Micro,true);
        Micro->IncludeFilePaths.Add(TEXT("/VerdantSiege/Surface.ush"));
        Micro->Code=TEXT("VSSurface f; float3 wave=f.sandWaveField(Dunes,DunesSampler,W,N,Sand,RockOnly); return f.normal(GrassNormal,LeafyNormal,DryNormal,DirtNormal,RockNormal,GrassNormalSampler,W,N,RockOnly,Cover,Sand,wave.xy);");
        M->GetEditorOnlyData()->Normal.Expression=Micro;
        M->bTangentSpaceNormal=false;
        auto* Finish=Expr<UMaterialExpressionCustom>(M);Finish->OutputType=CMOT_Float2;Finish->Inputs.Reset();
        auto FI=[&](FName Name,UMaterialExpression* E){FCustomInput I;I.InputName=Name;I.Input.Expression=E;Finish->Inputs.Add(I);};
        for(const TCHAR* MapName:{TEXT("GrassARM"),TEXT("RockARM"),TEXT("DirtARM"),TEXT("LeafyARM"),TEXT("DryARM")}){auto* TX=Expr<UMaterialExpressionTextureObjectParameter>(M);TX->ParameterName=MapName;TX->Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));FI(MapName,TX);}
        FI(TEXT("W"),W);FI(TEXT("N"),N);FI(TEXT("RockOnly"),R);FI(TEXT("Cover"),Cover);Finish->IncludeFilePaths.Add(TEXT("/VerdantSiege/Surface.ush"));
        AddSand(Finish,false);
        Finish->Code=TEXT("VSSurface f; return f.finish(GrassARM,LeafyARM,DryARM,DirtARM,RockARM,GrassARMSampler,W,N,RockOnly,Cover,Sand);");
        auto* Rough=Expr<UMaterialExpressionComponentMask>(M);Rough->Input.Expression=Finish;Rough->R=true;Rough->G=Rough->B=Rough->A=false;M->GetEditorOnlyData()->Roughness.Expression=Rough;
        auto* AO=Expr<UMaterialExpressionComponentMask>(M);AO->Input.Expression=Finish;AO->G=true;AO->R=AO->B=AO->A=false;M->GetEditorOnlyData()->AmbientOcclusion.Expression=AO;
    } else if(Kind==9) {
        Tex(TEXT("Atlas"));Tex(TEXT("LayersColor"));Add(TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(M));Add(TEXT("W"),W);Add(TEXT("N"),N);Add(TEXT("Cap"),Expr<UMaterialExpressionVertexColor>(M));
        C->IncludeFilePaths.Add(TEXT("/VerdantSiege/Grassland.ush"));
        C->Code=TEXT("VSField f;float3 src=Texture2DSample(Atlas,AtlasSampler,UV).rgb;float3 a=f.layer(LayersColor,LayersColorSampler,float2(W.x,W.z+W.y*.3)/430,2).rgb;float3 b=f.layer(LayersColor,LayersColorSampler,W.xy/520,1).rgb;float3 m=f.mosaic(W);float3 rock=lerp(a,b,m.x*.34);return float4(lerp(src,rock,max(Cap.r,.28+m.z*.61)),1);");
        auto* NM=Expr<UMaterialExpressionTextureObjectParameter>(M);NM->ParameterName=TEXT("NormalMap");NM->Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
        auto* Normal=Expr<UMaterialExpressionCustom>(M);Normal->OutputType=CMOT_Float3;Normal->Inputs.Reset();FCustomInput NT;NT.InputName=TEXT("Map");NT.Input.Expression=NM;Normal->Inputs.Add(NT);FCustomInput NU;NU.InputName=TEXT("UV");NU.Input.Expression=Expr<UMaterialExpressionTextureCoordinate>(M);Normal->Inputs.Add(NU);Normal->Code=TEXT("return normalize(Texture2DSample(Map,MapSampler,UV).rgb*2-1);");M->GetEditorOnlyData()->Normal.Expression=Normal;
        auto* ARM=Expr<UMaterialExpressionTextureObjectParameter>(M);ARM->ParameterName=TEXT("ARM");ARM->Texture=NM->Texture;
        for(int32 I=0;I<2;++I){auto* F=Expr<UMaterialExpressionCustom>(M);F->OutputType=CMOT_Float1;F->Inputs.Reset();FCustomInput A;A.InputName=TEXT("Map");A.Input.Expression=ARM;F->Inputs.Add(A);F->Inputs.Add(NU);F->Code=I?TEXT("return Texture2DSample(Map,MapSampler,UV).r;"):TEXT("return Texture2DSample(Map,MapSampler,UV).g;");if(I)M->GetEditorOnlyData()->AmbientOcclusion.Expression=F;else M->GetEditorOnlyData()->Roughness.Expression=F;}
    } else if(Kind==10) {
        auto* Vertex=Expr<UMaterialExpressionVertexColor>(M);
        Tex(TEXT("Leaves"));Add(TEXT("W"),W);Add(TEXT("Crown"),Vertex);
        auto* Data=Expr<UMaterialExpressionPerInstanceCustomData>(M);
        Data->DataIndex=0;
        auto* Variation=Expr<UMaterialExpressionVertexInterpolator>(M);
        Variation->Input.Expression=Data;
        Add(TEXT("Variation"),Variation);
        auto* Shrub=Expr<UMaterialExpressionScalarParameter>(M);
        Shrub->ParameterName=TEXT("Shrub");
        Add(TEXT("Shrub"),Shrub);
        C->IncludeFilePaths.Add(TEXT("/VerdantSiege/GroundCover.ush"));
        C->Code=TEXT("return ShadeMeadowBiome(Leaves, LeavesSampler, W, Crown, Variation, Shrub);");

        auto* Wind=Expr<UMaterialExpressionCustom>(M);
        Wind->OutputType=CMOT_Float3;
        auto WindInput=[&](FName Input,UMaterialExpression* Expression,int32 Output=0){
            FCustomInput Value;
            Value.InputName=Input;
            Value.Input.Expression=Expression;
            Value.Input.OutputIndex=Output;
            Wind->Inputs.Add(Value);
        };
        WindInput(TEXT("W"),W);
        WindInput(TEXT("H"),Vertex,1);
        WindInput(TEXT("T"),Expr<UMaterialExpressionTime>(M));
        Wind->IncludeFilePaths.Add(TEXT("/VerdantSiege/GroundCover.ush"));
        Wind->Code=TEXT("return GroundCoverWind(W, H, T);");
        M->GetEditorOnlyData()->WorldPositionOffset.Expression=Wind;
        M->MaxWorldPositionOffsetDisplacement=4.f;

        auto* ShadeNormal=Expr<UMaterialExpressionCustom>(M);
        ShadeNormal->OutputType=CMOT_Float3;
        FCustomInput NormalInput;
        NormalInput.InputName=TEXT("N");
        NormalInput.Input.Expression=N;
        ShadeNormal->Inputs.Add(NormalInput);
        ShadeNormal->Code=TEXT("return normalize(float3(N.xy * .73, max(.28, N.z)));");
        M->GetEditorOnlyData()->Normal.Expression=ShadeNormal;
        M->bTangentSpaceNormal=false;
    } else if(Kind==8) {
        Tex(TEXT("Concrete"));Add(TEXT("W"),W);Add(TEXT("N"),N);
        C->Code=TEXT("float3 c=Texture2DSample(Concrete,ConcreteSampler,W.xy/175).rgb;float grain=frac(sin(dot(floor(W.xy*1.4),float2(12.98,78.23)))*43758.54);return float4(c*float3(.78,.80,.78)*(.91+.18*grain),1);");
    } else if(Kind==4) {
        Add(TEXT("Color"),Expr<UMaterialExpressionVertexColor>(M));
        C->Code=TEXT("return float4(Color.rgb,1);");
        auto* Wind=Expr<UMaterialExpressionCustom>(M);Wind->Inputs.Reset();Wind->OutputType=CMOT_Float3;
        auto In=[&](FName Name,UMaterialExpression* E){FCustomInput I;I.InputName=Name;I.Input.Expression=E;Wind->Inputs.Add(I);};
        In(TEXT("W"),W);In(TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(M));In(TEXT("T"),Expr<UMaterialExpressionTime>(M));
        Wind->Code=TEXT("float a=sin(T*1.3+W.x*.009+W.y*.005)*3.8*UV.y*UV.y;return float3(a,a*.4,0);");
        M->GetEditorOnlyData()->WorldPositionOffset.Expression=Wind;
        auto* Both=Expr<UMaterialExpressionCustom>(M);Both->Inputs.Reset();Both->OutputType=CMOT_Float3;FCustomInput SideInput;SideInput.InputName=TEXT("S");SideInput.Input.Expression=Expr<UMaterialExpressionTwoSidedSign>(M);Both->Inputs.Add(SideInput);Both->Code=TEXT("return float3(0,0,S);");M->GetEditorOnlyData()->Normal.Expression=Both;
    } else if(Kind==6||Kind==7) {
        Tex(TEXT("Atlas"));Add(TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(M));auto* D=Expr<UMaterialExpressionPerInstanceCustomData>(M);D->DataIndex=0;auto* VI=Expr<UMaterialExpressionVertexInterpolator>(M);VI->Input.Expression=D;Add(TEXT("Cell"),VI);
        C->Code=Kind==6?TEXT("float4 c=Texture2DSample(Atlas,AtlasSampler,float2((UV.x+Cell)/3,UV.y));return float4(c.rgb*1.2,c.a);"):TEXT("float4 c=Texture2DSample(Atlas,AtlasSampler,float2((UV.x+Cell)/3,UV.y));return float4(0,0,0,c.a*.24);");
    } else if(Kind==5) {
        Tex(TEXT("Muzzle"));Tex(TEXT("Shell"));Add(TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(M));
        for(int32 I=0;I<2;++I){auto* Data=Expr<UMaterialExpressionPerInstanceCustomData>(M);Data->DataIndex=I;auto* VI=Expr<UMaterialExpressionVertexInterpolator>(M);VI->Input.Expression=Data;Add(I==0?TEXT("Kind"):TEXT("Age"),VI);}
        C->Code=TEXT("if(Kind<.5)return float4(8,5.2,1.5,1); if(Kind<1.5){float4 c=Texture2DSample(Shell,ShellSampler,float2((UV.x+min(4,floor(Age*5)))/5,UV.y));return float4(c.rgb,c.a);} if(Kind<2.5)return float4(1.6,2.4,8,1); if(Kind<3.5){float4 c=Texture2DSample(Muzzle,MuzzleSampler,float2((UV.x+min(3,floor(Age*4)))/4,UV.y));return float4(c.rgb*3,c.a);} float d=length(UV-.5);if(Kind<4.5)return float4(8,4,0,1-smoothstep(.48,.5,d));float2 delta=(UV-.5)*2;float r=max(.0001,1-abs(Age*2-1));float f=dot(delta,delta)/r;return float4(8,4,0,saturate(1-f)*(1-Age));");
    } else if(Kind==1 || Kind==3) {
        Tex(TEXT("Atlas"));Add(TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(M));Add(TEXT("T"),Expr<UMaterialExpressionTime>(M));
        auto* Phase=Expr<UMaterialExpressionPerInstanceCustomData>(M);Phase->DataIndex=0;
        auto* Interpolator=Expr<UMaterialExpressionVertexInterpolator>(M);Interpolator->Input.Expression=Phase;Add(TEXT("Phase"),Interpolator);
        C->Code=Kind==1?TEXT("float2 u=float2((UV.x+fmod(floor(T*9+Phase*6),6))/6,UV.y);float4 c=Texture2DSample(Atlas,AtlasSampler,u);return float4(c.rgb*1.05,c.a);"):
            TEXT("return Texture2DSample(Atlas,AtlasSampler,UV)*float4(.65,.65,.65,1);");
    } else if(Kind==11) {
        auto* Tint=Expr<UMaterialExpressionVectorParameter>(M);Tint->ParameterName=TEXT("Tint");Tint->DefaultValue=FLinearColor(.08f,1.f,.22f);Add(TEXT("Tint"),Tint);Add(TEXT("N"),N);
        C->Code=TEXT("float light=.6+.4*saturate(dot(N,normalize(float3(-.4,-.5,.9))));return float4(Tint.rgb*light,.46);");
    } else {
        auto* Tint=Expr<UMaterialExpressionVectorParameter>(M);Tint->ParameterName=TEXT("Tint");Tint->DefaultValue=FLinearColor(.5f,.5f,.5f);Add(TEXT("Tint"),Tint);Add(TEXT("N"),N);Add(TEXT("W"),W);
        C->Code=TEXT("float light=.42+.58*saturate(dot(N,normalize(float3(-.4,-.5,.9))));float grain=frac(sin(dot(floor(W.xy/4),float2(12.98,78.23)))*43758.54);return float4(Tint.rgb*light*(.94+.10*grain),1);");
    }
    auto* RGB=Expr<UMaterialExpressionComponentMask>(M);RGB->Input.Expression=C;RGB->R=RGB->G=RGB->B=true;RGB->A=false;
    if(Kind==0||Kind==4||Kind==8||Kind==9||Kind==10){M->GetEditorOnlyData()->BaseColor.Expression=RGB;if(Kind!=0&&Kind!=9){auto* Rough=Expr<UMaterialExpressionConstant>(M);Rough->R=.93f;M->GetEditorOnlyData()->Roughness.Expression=Rough;}if(Kind==4)M->GetEditorOnlyData()->SubsurfaceColor.Expression=RGB;}
    else M->GetEditorOnlyData()->EmissiveColor.Expression=RGB;
    if(Kind==5||Kind==7||Kind==11){auto* A=Expr<UMaterialExpressionComponentMask>(M);A->Input.Expression=C;A->R=A->G=A->B=false;A->A=true;M->GetEditorOnlyData()->Opacity.Expression=A;}
    else if(Kind!=2&&Kind!=0&&Kind!=4&&Kind!=8&&Kind!=9&&Kind!=10) {auto* A=Expr<UMaterialExpressionComponentMask>(M);A->Input.Expression=C;A->R=A->G=A->B=false;A->A=true;M->GetEditorOnlyData()->OpacityMask.Expression=A;}
    M->PostEditChange();
    FString File=FPackageName::LongPackageNameToFilename(PackageName,FPackageName::GetAssetPackageExtension());
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(File),true);
    FSavePackageArgs Save;Save.TopLevelFlags=RF_Public|RF_Standalone;Save.SaveFlags=SAVE_NoError;
    UPackage::SavePackage(Package,M,*File,Save);
    return M;
}
#endif
}

void ASiegeGameMode::CreateMaterials() {
    auto Get=[&](const TCHAR* Name,int32 Kind){
#if WITH_EDITOR
        return MakeMaterial(Name,Kind);
#else
        return LoadObject<UMaterial>(nullptr,*(FString(TEXT("/Game/Materials/"))+Name+TEXT(".")+Name));
#endif
    };
    auto* Ground=Get(TEXT("M_SurfaceTerrain_R13"),0);auto* Sprite=Get(TEXT("M_GreenOrcs_R2"),1);auto* Solid=Get(TEXT("M_StoneMetal"),2);auto* Dead=Get(TEXT("M_Corpse"),3);
    GroundMaterial=UMaterialInstanceDynamic::Create(Ground,this);Resources.Add(GroundMaterial);
    for(auto Set:{TPair<FString,FString>(TEXT("Grass"),TEXT("Grass")),TPair<FString,FString>(TEXT("Rock"),TEXT("Stone")),TPair<FString,FString>(TEXT("Dirt"),TEXT("Dirt")),TPair<FString,FString>(TEXT("Leafy"),TEXT("Leafy")),TPair<FString,FString>(TEXT("Dry"),TEXT("DryGrass"))}) {
        for(const TCHAR* Channel:{TEXT("Color"),TEXT("Normal"),TEXT("ARM")}) {
            const bool Color=FCString::Strcmp(Channel,TEXT("Color"))==0;
            auto* T=LoadArt(TEXT("PBR/")+Set.Value+Channel+TEXT(".jpg"),true,Color,TF_Default);Resources.Add(T);
            GroundMaterial->SetTextureParameterValue(FName(*(Set.Key+(Color?TEXT(""):Channel))),T);
        }
    }
    auto MakeTint=[&](FLinearColor Color){auto* M=UMaterialInstanceDynamic::Create(Solid,this);M->SetVectorParameterValue(TEXT("Tint"),Color);Resources.Add(M);return M;};
    auto* DuneField=LoadArt(TEXT("PBR/SandWaveField.png"),true,false,TF_Default);
    Resources.Add(DuneField);
    GroundMaterial->SetTextureParameterValue(TEXT("DuneField"),DuneField);
    RockMaterial=UMaterialInstanceDynamic::Create(Ground,this);RockMaterial->CopyInterpParameters(GroundMaterial);RockMaterial->SetScalarParameterValue(TEXT("RockOnly"),1);Resources.Add(RockMaterial);
    SandPebbleMaterial=UMaterialInstanceDynamic::Create(Ground,this);
    SandPebbleMaterial->CopyInterpParameters(GroundMaterial);
    SandPebbleMaterial->SetScalarParameterValue(TEXT("RockOnly"),2);
    StoneMaterial=MakeTint(FLinearColor(.29f,.32f,.27f));
    MetalMaterial=MakeTint(FLinearColor(.075f,.11f,.13f));BrassMaterial=MakeTint(FLinearColor(.57f,.35f,.105f));BlueMaterial=MakeTint(FLinearColor(.055f,.40f,.54f));
    ConcreteMaterial=UMaterialInstanceDynamic::Create(Get(TEXT("M_ConcretePlatform_R1"),8),this);Resources.Add(ConcreteMaterial);
    PlacementMaterial=UMaterialInstanceDynamic::Create(Get(TEXT("M_TowerPlacement_R1"),11),this);Resources.Add(PlacementMaterial);
    auto* Concrete=LoadArt(TEXT("Terrain/Concrete.png"),true);Resources.Add(Concrete);ConcreteMaterial->SetTextureParameterValue(TEXT("Concrete"),Concrete);
    auto* InfantryAtlas=LoadArt(TEXT("Units/InfantryRun.png"),false,true,TF_Bilinear);
    auto* InfantryMaterial=UMaterialInstanceDynamic::Create(Sprite,this);
    InfantryMaterial->SetTextureParameterValue(TEXT("Atlas"),InfantryAtlas);
    Crowd->SetMaterial(0,InfantryMaterial);
    Resources.Add(InfantryAtlas);
    Resources.Add(InfantryMaterial);
    auto* CorpseM=UMaterialInstanceDynamic::Create(Dead,this);Resources.Add(CorpseM);auto* CorpseT=LoadArt(TEXT("Units/InfantryDown.png"),false,true,TF_Bilinear);Resources.Add(CorpseT);CorpseM->SetTextureParameterValue(TEXT("Atlas"),CorpseT);
    Corpses->SetMaterial(0,CorpseM);
    auto* FX=UMaterialInstanceDynamic::Create(Get(TEXT("M_SourceEffects_R2"),5),this);Resources.Add(FX);
    for(auto Pair:{TPair<FName,FString>(TEXT("Muzzle"),TEXT("Effects/MuzzleFlash.png")),TPair<FName,FString>(TEXT("Shell"),TEXT("Effects/MortarShell.png"))}){auto* T=LoadArt(Pair.Value,false);Resources.Add(T);FX->SetTextureParameterValue(Pair.Key,T);}
    WeaponFX->SetMaterial(0,FX);
    for(const TCHAR* File:{TEXT("UI/GunIcon.png"),TEXT("UI/MortarIcon.png"),TEXT("UI/TeslaIcon.png")}){auto* T=LoadArt(File,false);Resources.Add(T);UIAssets.Add(T);}
    auto* Cover=Get(TEXT("M_MeadowBiomes_R1"),10);
    CoverGrassMaterial=UMaterialInstanceDynamic::Create(Cover,this);
    CoverShrubMaterial=UMaterialInstanceDynamic::Create(Cover,this);
    auto* LeafPattern=LoadArt(TEXT("PBR/LayersColor.png"),true);Resources.Add(LeafPattern);
    CoverGrassMaterial->SetTextureParameterValue(TEXT("Leaves"),LeafPattern);
    CoverShrubMaterial->SetTextureParameterValue(TEXT("Leaves"),LeafPattern);
    CoverShrubMaterial->SetScalarParameterValue(TEXT("Shrub"),1.f);
}
