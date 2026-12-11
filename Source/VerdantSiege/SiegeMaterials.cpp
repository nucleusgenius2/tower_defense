#include "SiegeWorld.h"
#include "SiegeSnowVillage.h"
#include "SiegeVehicleRender.h"
#include "ProceduralMeshComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#if WITH_EDITOR
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionDepthFade.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialExpressionCameraPositionWS.h"
#include "Materials/MaterialExpressionPixelDepth.h"
#include "Materials/MaterialExpressionSceneDepth.h"
#include "Materials/MaterialExpressionCameraVectorWS.h"
#include "Materials/MaterialExpressionPixelNormalWS.h"
#include "Materials/MaterialExpressionPreSkinnedNormal.h"
#include "Materials/MaterialExpressionPreSkinnedPosition.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Materials/MaterialExpressionTemporalResponsivenessOutput.h"
#include "Materials/MaterialExpressionSingleLayerWaterMaterialOutput.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionPerInstanceFadeAmount.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionTwoSidedSign.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialFunctionInterface.h"
#include "UObject/SavePackage.h"
#include "Misc/PackageName.h"
#endif

namespace {
constexpr int32 CorpseMaterialKind = 3;
constexpr int32 SnowVillageMaterialKind = 90;
constexpr int32 SnowVillageTimberMaterialKind = 91;
constexpr int32 HunterLensGlowMaterialKind = 28;
constexpr int32 HunterDetailMaterialKind = 29;
constexpr int32 HunterWreckMaterialKind = 30;
constexpr int32 VehicleMotionArmorMaterialKind = 47;
constexpr int32 KronexArmorMaterialKind = 37;
constexpr int32 MeadowGrassMaterialKind = 38;
constexpr int32 MeadowShrubMaterialKind = 10;
constexpr int32 WoodlandLeafMaterialKind = 39;
constexpr int32 TowerMaterialKind = 31;
constexpr int32 BlueTowerMaterialKind = 32;
constexpr int32 FlamethrowerMaterialKind = 34;
constexpr int32 MuzzleMaterialKind = 35;
constexpr int32 HellcoreWaveMaterialKind = 36;
constexpr int32 StrikeReticleMaterialKind = 40;
constexpr int32 StrikeEnergyMaterialKind = 41;
constexpr int32 StrikeCloudMaterialKind = 42;
constexpr int32 SunVolumeMaterialKind = 43;
constexpr int32 SunBeamSmokeMaterialKind = 44;
constexpr int32 BomberWakeMaterialKind = 45;
constexpr int32 VirexShieldMaterialKind = 46;
constexpr int32 BomberFlameMaterialKind = 48;
constexpr int32 SunRayMaterialKind = 49;
constexpr int32 GroundCraterMaterialKind = 50;
constexpr int32 SummerPassMaterialKind = 51;
constexpr int32 RockyDesertMaterialKind = 52;
constexpr int32 RockyDesertMountainMaterialKind = 53;
constexpr int32 RockyDesertDemoFinishMaterialKind = 54;

struct FLowGrassCanopyMaps { UTexture2D* Leaves; UTexture2D* Relief; };

// Short curved blades are baked into a seamless virtual grass canopy. The
// original terrain and the separate real-grass meshes are independent of it.
FLowGrassCanopyMaps BuildLowGrassCanopyMaps() {
    constexpr int32 Size=2048;
    constexpr float WorldSize=192.f,PixelsPerCm=Size/WorldSize,MaxHeight=8.f;
    TArray<float> Heights;Heights.Init(.25f,Size*Size);
    TArray<FColor> Colors;Colors.Init(FLinearColor(.083f,.108f,.031f).ToFColor(false),Size*Size);
    TArray<FColor> Relief;Relief.Init(FColor(128,128,0,255),Size*Size);
    FRandomStream Random(938217);
    auto Byte=[](float V){return uint8(FMath::RoundToInt(FMath::Clamp(V,0.f,1.f)*255));};
    auto Index=[](int32 X,int32 Y){return (Y&(Size-1))*Size+(X&(Size-1));};
    auto Blade=[&](FVector2f Root,float Angle,float Length,float Width,float Height,float Tone,bool Blossom=false) {
        const FVector2f Along(FMath::Cos(Angle),FMath::Sin(Angle)),Across(-Along.Y,Along.X);
        const float Bend=Blossom?0:Random.FRandRange(-.13f,.13f)*Length;
        const FVector2f Center=Root+Along*(Length*.5f);
        const float Half=Length*.5f;
        const FVector2f Extent=(FVector2f(FMath::Abs(Along.X),FMath::Abs(Along.Y))*Half
            +FVector2f(FMath::Abs(Across.X),FMath::Abs(Across.Y))*(Width+FMath::Abs(Bend)))*PixelsPerCm;
        const FVector2f PixelCenter=Center*PixelsPerCm;
        const int32 MinX=FMath::FloorToInt(PixelCenter.X-Extent.X),MaxX=FMath::CeilToInt(PixelCenter.X+Extent.X);
        const int32 MinY=FMath::FloorToInt(PixelCenter.Y-Extent.Y),MaxY=FMath::CeilToInt(PixelCenter.Y+Extent.Y);
        for(int32 Y=MinY;Y<=MaxY;++Y) for(int32 X=MinX;X<=MaxX;++X) {
            const FVector2f Delta=(FVector2f(X+.5f,Y+.5f)-PixelCenter)/PixelsPerCm;
            const float T=(FVector2f::DotProduct(Delta,Along)+Half)/Length;
            if(T<=0||T>=1) continue;
            const float Profile=FMath::Sin(T*PI);
            const float AcrossLeaf=FVector2f::DotProduct(Delta,Across)-Bend*T*T;
            const float ProfileWidth=Blossom?Profile:((1-T)*(.85f+.15f*Profile));
            const float V=FMath::Abs(AcrossLeaf)/(Width*ProfileWidth+.012f);
            if(V>=1) continue;
            const float LeafHeight=Blossom?Height+.1f*Profile:
                Height*FMath::Sin(T*PI*.68f)+.12f*(1-V);
            const int32 At=Index(X,Y);
            if(LeafHeight<Heights[At]) continue;
            Heights[At]=LeafHeight;
            const float EdgeShade=.80f+.20f*(1-V*V);
            const float Rib=FMath::Exp(-V*12)*.06f;
            const FLinearColor Tint=Blossom?FLinearColor(.45f,.446f,.32f):
                FMath::Lerp(FLinearColor(.080f,.116f,.030f),FLinearColor(.300f,.322f,.104f),FMath::SmoothStep(.05f,.94f,T));
            Colors[At]=(Tint*(Tone*(EdgeShade+Rib))).ToFColor(false);
            // A folded, bending blade has a directional normal, not the round
            // normal of a shrub crown or the vertical wall of a height jump.
            const float AlongSlope=Blossom?0:Height*PI*.68f*FMath::Cos(T*PI*.68f)/Length;
            const float AcrossSlope=Blossom?0:(AcrossLeaf>0?-.24f:.24f);
            const FVector2f Slope=Along*AlongSlope+Across*AcrossSlope;
            const FVector Normal=FVector(-Slope.X,-Slope.Y,1).GetSafeNormal();
            Relief[At].R=Byte(Normal.X*.5f+.5f);Relief[At].G=Byte(Normal.Y*.5f+.5f);
        }
    };
    // Fine interwoven grass closes the spaces between small fans of blades.
    for(int32 I=0;I<7500;++I) {
        Blade(FVector2f(Random.FRand()*WorldSize,Random.FRand()*WorldSize),Random.FRand()*2*PI,
            Random.FRandRange(2.5f,6.5f),Random.FRandRange(.16f,.28f),Random.FRandRange(1.1f,3.1f),
            Random.FRandRange(.94f,1.06f));
    }
    for(int32 Row=0;Row<13;++Row) for(int32 Col=0;Col<13;++Col) {
        const FVector2f Center((Col+Random.FRandRange(.10f,.90f))*WorldSize/13,
            (Row+Random.FRandRange(.10f,.90f))*WorldSize/13);
        const float Crown=Random.FRandRange(3.7f,6.8f),Tone=Random.FRandRange(.98f,1.02f);
        const float Lean=Random.FRand()*2*PI;
        for(int32 I=0;I<56;++I) {
            const float Angle=Lean+Random.FRandRange(-1.5f,1.5f);
            const FVector2f Root=Center+FVector2f(Random.FRandRange(-3.8f,3.8f),Random.FRandRange(-3.8f,3.8f));
            Blade(Root,Angle,Random.FRandRange(7.f,16.f),Random.FRandRange(.48f,.90f),
                Crown*Random.FRandRange(.65f,1.f),Tone*Random.FRandRange(.94f,1.06f));
        }
    }
    // Sparse small cream heads, like the fine pale flecks in the reference.
    // They belong to the shader canopy and never create extra plant instances.
    for(int32 I=0;I<26;++I) {
        const FVector2f Center(Random.FRand()*WorldSize,Random.FRand()*WorldSize);
        const float Z=MaxHeight+2;
        const float Phase=Random.FRand()*2*PI;
        for(int32 Petal=0;Petal<3;++Petal) {
            const float Angle=Phase+Petal*2*PI/3;
            const FVector2f Direction(FMath::Cos(Angle),FMath::Sin(Angle));
            Blade(Center+Direction*.4f,Angle,Random.FRandRange(1.5f,2.5f),.42f,Z,
                Random.FRandRange(.94f,1.06f),true);
        }
    }
    // Remove the local crown height from the fine leaf relief. Large domes
    // would read as a patchwork of dark blobs from the gameplay camera.
    auto BlurHeights=[&](int32 Radius) {
        const int32 Kernel=Radius*2+1;
        TArray<float> Horizontal,Filtered;
        Horizontal.SetNumUninitialized(Size*Size);Filtered.SetNumUninitialized(Size*Size);
        for(int32 Y=0;Y<Size;++Y) {
            float Sum=0;for(int32 X=-Radius;X<=Radius;++X) Sum+=Heights[Index(X,Y)];
            for(int32 X=0;X<Size;++X) {
                Horizontal[Index(X,Y)]=Sum/Kernel;
                Sum+=Heights[Index(X+Radius+1,Y)]-Heights[Index(X-Radius,Y)];
            }
        }
        for(int32 X=0;X<Size;++X) {
            float Sum=0;for(int32 Y=-Radius;Y<=Radius;++Y) Sum+=Horizontal[Index(X,Y)];
            for(int32 Y=0;Y<Size;++Y) {
                Filtered[Index(X,Y)]=Sum/Kernel;
                Sum+=Horizontal[Index(X,Y+Radius+1)]-Horizontal[Index(X,Y-Radius)];
            }
        }
        return Filtered;
    };
    const TArray<float> Envelope=BlurHeights(72),FineLeaves=BlurHeights(5);
    for(int32 Y=0;Y<Size;++Y) for(int32 X=0;X<Size;++X) {
        const int32 At=Index(X,Y);
        const float H=Heights[At];
        // Keep individual leaf folds, without broad crown normals that read as
        // alternating dark and light blobs from the gameplay camera.
        auto FineHeight=[&](int32 XSample,int32 YSample) {
            const int32 Sample=Index(XSample,YSample);return FineLeaves[Sample]-Envelope[Sample];
        };
        const float DX=(FineHeight(X+4,Y)-FineHeight(X-4,Y))*PixelsPerCm/8;
        const float DY=(FineHeight(X,Y+4)-FineHeight(X,Y-4))*PixelsPerCm/8;
        const FVector Normal=FVector(Relief[At].R/127.5f-1-DX*.065f,Relief[At].G/127.5f-1-DY*.065f,1).GetSafeNormal();
        float Obscured=0;
        for(int32 Step=1;Step<=4;++Step) {
            const float Neighbor=Heights[Index(X-Step*8,Y-Step*11)];
            Obscured+=FMath::Clamp((Neighbor-H-Step*.8f)*.075f,0.f,1.f);
        }
        const float AO=1-Obscured*.24f;
        const float MicroHeight=.5f+FMath::Clamp((FineLeaves[At]-Envelope[At])/MaxHeight,-.22f,.22f)*.6f;
        Relief[At]=FColor(Byte(Normal.X*.5f+.5f),Byte(Normal.Y*.5f+.5f),Byte(MicroHeight),Byte(AO));
    }
    auto Texture=[&](TArray<FColor> Pixels) {
        auto* T=UTexture2D::CreateTransient(Size,Size,PF_B8G8R8A8);
        T->SRGB=false;T->NeverStream=true;T->Filter=TF_Default;T->AddressX=T->AddressY=TA_Wrap;
        auto* Data=T->GetPlatformData();
        FMemory::Memcpy(Data->Mips[0].BulkData.Lock(LOCK_READ_WRITE),Pixels.GetData(),Pixels.Num()*sizeof(FColor));
        Data->Mips[0].BulkData.Unlock();
        for(int32 Width=Size;Width>1;Width/=2) {
            const int32 NextWidth=Width/2;
            TArray<FColor> Next;Next.SetNumUninitialized(NextWidth*NextWidth);
            for(int32 Y=0;Y<NextWidth;++Y) for(int32 X=0;X<NextWidth;++X) {
                int32 R=0,G=0,B=0,A=0;
                for(int32 DY=0;DY<2;++DY) for(int32 DX=0;DX<2;++DX) {
                    const FColor C=Pixels[(Y*2+DY)*Width+X*2+DX];R+=C.R;G+=C.G;B+=C.B;A+=C.A;
                }
                Next[Y*NextWidth+X]=FColor(R/4,G/4,B/4,A/4);
            }
            auto* Mip=new FTexture2DMipMap();Data->Mips.Add(Mip);
            Mip->SizeX=Mip->SizeY=NextWidth;Mip->SizeZ=1;
            Mip->BulkData.Lock(LOCK_READ_WRITE);
            FMemory::Memcpy(Mip->BulkData.Realloc(Next.Num()*sizeof(FColor)),Next.GetData(),Next.Num()*sizeof(FColor));
            Mip->BulkData.Unlock();Pixels=MoveTemp(Next);
        }
        T->UpdateResource();return T;
    };
    UE_LOG(LogTemp,Display,TEXT("Low grass shader: seamless 2048px curved blade albedo and normal/height/occlusion maps; real grass stands retained."));
    return {Texture(MoveTemp(Colors)),Texture(MoveTemp(Relief))};
}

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

UTexture2D* LoadShieldDDS(const TCHAR* Name) {
    TArray<uint8> Bytes;
    const FString File=FPaths::ProjectContentDir()/TEXT("Art/TechFront")/Name;
    if(!FFileHelper::LoadFileToArray(Bytes,*File)||Bytes.Num()<128||
        FMemory::Memcmp(Bytes.GetData(),"DDS ",4)!=0||FMemory::Memcmp(Bytes.GetData()+84,"DXT5",4)!=0)return nullptr;
    const auto ReadWord=[&](int32 Offset) {
        uint32 Value=0;
        FMemory::Memcpy(&Value,Bytes.GetData()+Offset,4);
        return Value;
    };
    const uint32 Width=ReadWord(16),Height=ReadWord(12),MipCount=ReadWord(28);
    if(ReadWord(4)!=124||Width==0||Height==0||Width>2048||Height>2048||
        MipCount!=FMath::FloorLog2(FMath::Max(Width,Height))+1)return nullptr;

    const auto MipBytes=[](uint32 W,uint32 H) { return ((W+3)/4)*((H+3)/4)*16; };
    uint32 End=128;
    for(uint32 Level=0;Level<MipCount;++Level)
        End+=MipBytes(FMath::Max(1u,Width>>Level),FMath::Max(1u,Height>>Level));
    if(End!=uint32(Bytes.Num()))return nullptr;

    auto* Texture=UTexture2D::CreateTransient(Width,Height,PF_DXT5,NAME_None,
        TConstArrayView64<uint8>(Bytes.GetData()+128,MipBytes(Width,Height)));
    if(!Texture)return nullptr;
    auto* Data=Texture->GetPlatformData();
    uint32 Offset=128+MipBytes(Width,Height);
    for(uint32 Level=1;Level<MipCount;++Level) {
        const uint32 W=FMath::Max(1u,Width>>Level),H=FMath::Max(1u,Height>>Level),Size=MipBytes(W,H);
        auto* Mip=new FTexture2DMipMap(W,H,1);
        Mip->BulkData.Lock(LOCK_READ_WRITE);
        FMemory::Memcpy(Mip->BulkData.Realloc(Size),Bytes.GetData()+Offset,Size);
        Mip->BulkData.Unlock();
        Data->Mips.Add(Mip);
        Offset+=Size;
    }
    Texture->SRGB=false;
    Texture->NeverStream=true;
    Texture->Filter=TF_Trilinear;
    Texture->AddressX=Texture->AddressY=TA_Wrap;
    Texture->UpdateResource();
    return Texture;
}
#if WITH_EDITOR
template<class T>T* Expr(UMaterial* M) {auto* E=NewObject<T>(M);M->GetExpressionCollection().AddExpression(E);return E;}

UMaterialExpressionCustom* WeatherExpression(UMaterial* Material, ECustomMaterialOutputType Type, const TCHAR* Code,
    const TArray<TPair<FName, UMaterialExpression*>>& Inputs)
{
    auto* Expression = Expr<UMaterialExpressionCustom>(Material);
    Expression->OutputType = Type;
    Expression->Code = Code;
    Expression->IncludeFilePaths.Add(TEXT("/VerdantSiege/Weather.ush"));
    for (const auto& Pair : Inputs)
    {
        FCustomInput& Input = Expression->Inputs.AddDefaulted_GetRef();
        Input.InputName = Pair.Key;
        Input.Input.Expression = Pair.Value;
    }
    return Expression;
}

void AddSurfaceWetness(UMaterial* Material, bool bTerrain)
{
    auto* Wetness = Expr<UMaterialExpressionScalarParameter>(Material);
    Wetness->ParameterName = TEXT("Wetness");
    auto* Data = Material->GetEditorOnlyData();
    auto Apply = [&](FExpressionInput& Target, ECustomMaterialOutputType Type, const TCHAR* Code,
        const TArray<TPair<FName, UMaterialExpression*>>& Inputs)
    {
        auto* Expression = WeatherExpression(Material, Type, Code, Inputs);
        FCustomInput& Previous = Expression->Inputs.AddDefaulted_GetRef();
        Previous.InputName = TEXT("Dry");
        Previous.Input = Target;
        Target.Connect(0, Expression);
    };
    Apply(Data->BaseColor, CMOT_Float3,
        bTerrain ? TEXT("return Dry * (1.0 - .29 * Wetness);") : TEXT("return Dry * (1.0 - .24 * Wetness);"),
        {{TEXT("Wetness"), Wetness}});
    Apply(Data->Roughness, CMOT_Float1, TEXT("return Dry * (1.0 - .48 * Wetness);"), {{TEXT("Wetness"), Wetness}});
}

void BuildRainMaterial(UMaterial* Material)
{
    auto* UV = Expr<UMaterialExpressionTextureCoordinate>(Material);
    auto* Drop = Expr<UMaterialExpressionTextureCoordinate>(Material);
    Drop->CoordinateIndex = 1;
    auto* Time = Expr<UMaterialExpressionTime>(Material);
    auto* Amount = Expr<UMaterialExpressionScalarParameter>(Material);
    Amount->ParameterName = TEXT("RainAmount");
    auto* Snowfall = Expr<UMaterialExpressionScalarParameter>(Material);
    Snowfall->ParameterName = TEXT("Snowfall");
    auto* Data = Material->GetEditorOnlyData();
    Data->WorldPositionOffset.Connect(0, WeatherExpression(Material, CMOT_Float3,
        TEXT("return VSRainOffset(Position, Camera, UV, Drop, Time, Snowfall);"),
        {{TEXT("Position"), Expr<UMaterialExpressionWorldPosition>(Material)},
         {TEXT("Camera"), Expr<UMaterialExpressionCameraPositionWS>(Material)},
         {TEXT("UV"), UV}, {TEXT("Drop"), Drop}, {TEXT("Time"), Time}, {TEXT("Snowfall"), Snowfall}}));
    auto* Appearance = WeatherExpression(Material, CMOT_Float4, TEXT("return VSRainAppearance(UV, Drop, Time, Amount, Snowfall);"),
        {{TEXT("UV"), UV}, {TEXT("Drop"), Drop}, {TEXT("Time"), Time}, {TEXT("Amount"), Amount}, {TEXT("Snowfall"), Snowfall}});
    auto* Color = Expr<UMaterialExpressionComponentMask>(Material);
    Color->Input.Connect(0, Appearance);
    Color->R = Color->G = Color->B = true;
    Data->EmissiveColor.Connect(0, Color);
    auto* Opacity = Expr<UMaterialExpressionComponentMask>(Material);
    Opacity->Input.Connect(0, Appearance);
    Opacity->R = Opacity->G = Opacity->B = false;
    Opacity->A = true;
    Data->Opacity.Connect(0, Opacity);
}

void BuildPuddleMaterial(UMaterial* Material)
{
    Material->SetShadingModel(MSM_SingleLayerWater);
    Material->BlendMode = BLEND_Opaque;
    Material->RefractionMethod = RM_IndexOfRefraction;
    Material->bTangentSpaceNormal = false;

    auto* Data = Material->GetEditorOnlyData();
    Data->Opacity.UseConstant = true;
    Data->Opacity.Constant = .065f;
    Data->Roughness.UseConstant = true;
    Data->Roughness.Constant = .13f;
    Data->Specular.UseConstant = true;
    Data->Specular.Constant = .28f;
    Data->Refraction.UseConstant = true;
    Data->Refraction.Constant = 1.33f;

    auto* Scattering = Expr<UMaterialExpressionConstant3Vector>(Material);
    Scattering->Constant = FLinearColor(.008f, .009f, .010f);
    auto* Absorption = Expr<UMaterialExpressionConstant3Vector>(Material);
    Absorption->Constant = FLinearColor(.014f, .012f, .011f);
    auto* Volume = Expr<UMaterialExpressionSingleLayerWaterMaterialOutput>(Material);
    Volume->ScatteringCoefficients.Connect(0, Scattering);
    Volume->AbsorptionCoefficients.Connect(0, Absorption);

    auto* Fill = Expr<UMaterialExpressionScalarParameter>(Material);
    Fill->ParameterName = TEXT("Fill");
    auto* Depth = Expr<UMaterialExpressionTextureCoordinate>(Material);
    Data->WorldPositionOffset.Connect(0, WeatherExpression(Material, CMOT_Float3,
        TEXT("return float3(0, 0, (Fill - 1.0) * Depth.x);"), {{TEXT("Fill"), Fill}, {TEXT("Depth"), Depth}}));

    auto* Rain = Expr<UMaterialExpressionScalarParameter>(Material);
    Rain->ParameterName = TEXT("RainAmount");
    auto* SurfaceNormal = WeatherExpression(Material, CMOT_Float3,
        TEXT("return VSPuddleNormal(Position, Time, Rain);"),
        {{TEXT("Position"), Expr<UMaterialExpressionWorldPosition>(Material)},
         {TEXT("Time"), Expr<UMaterialExpressionTime>(Material)}, {TEXT("Rain"), Rain}});
    Data->Normal.Connect(0, SurfaceNormal);
    Data->EmissiveColor.Connect(0, WeatherExpression(Material, CMOT_Float3,
        TEXT("return VSPuddleSkyReflection(Normal, Eye);"),
        {{TEXT("Normal"), SurfaceNormal}, {TEXT("Eye"), Expr<UMaterialExpressionCameraVectorWS>(Material)}}));
}

enum EVehicleTrailMaterialKind { CopterTrailMaterialKind = 23, TankDustMaterialKind, TankTracksMaterialKind };

void BuildVehicleTrailMaterial(UMaterial* Material, int32 Kind) {
    const bool GroundTracks = Kind == TankTracksMaterialKind;
    Material->SetShadingModel(GroundTracks ? MSM_Unlit : MSM_DefaultLit);
    Material->BlendMode = BLEND_Translucent;
    Material->TwoSided = true;
    Material->TranslucencyLightingMode = TLM_VolumetricNonDirectional;

    auto* Texture = Expr<UMaterialExpressionTextureObjectParameter>(Material);
    Texture->ParameterName = TEXT("Pattern");
    Texture->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
    auto* Settings = Expr<UMaterialExpressionTextureCoordinate>(Material);
    Settings->CoordinateIndex = 1;

    auto* Appearance = Expr<UMaterialExpressionCustom>(Material);
    Appearance->OutputType = CMOT_Float4;
    Appearance->IncludeFilePaths.Add(TEXT("/VerdantSiege/VehicleTrails.ush"));
    const TCHAR* Functions[] = {TEXT("VSCopterTrail"), TEXT("VSTankDust"), TEXT("VSTankTracks")};
    Appearance->Code = FString::Printf(TEXT("return %s(Pattern, PatternSampler, UV, Settings, Position);"), Functions[Kind - CopterTrailMaterialKind]);
    for (auto Input : {TPair<FName, UMaterialExpression*>(TEXT("Pattern"), Texture),
                       {TEXT("UV"), Expr<UMaterialExpressionTextureCoordinate>(Material)},
                       {TEXT("Settings"), Settings}, {TEXT("Position"), Expr<UMaterialExpressionWorldPosition>(Material)}}) {
        FCustomInput& Custom = Appearance->Inputs.AddDefaulted_GetRef();
        Custom.InputName = Input.Key;
        Custom.Input.Connect(0, Input.Value);
    }

    auto* RGB = Expr<UMaterialExpressionComponentMask>(Material);
    RGB->Input.Connect(0, Appearance);
    RGB->R = RGB->G = RGB->B = true;
    RGB->A = false;
    auto* Alpha = Expr<UMaterialExpressionComponentMask>(Material);
    Alpha->Input.Connect(0, Appearance);
    Alpha->R = Alpha->G = Alpha->B = false;
    Alpha->A = true;
    auto* Data = Material->GetEditorOnlyData();
    if (GroundTracks) {
        Data->EmissiveColor.Connect(0, RGB);
        Data->Opacity.Connect(0, Alpha);
    } else {
        auto* SoftIntersection = Expr<UMaterialExpressionDepthFade>(Material);
        SoftIntersection->InOpacity.Connect(0, Alpha);
        SoftIntersection->FadeDistanceDefault = Kind == TankDustMaterialKind ? 35.f : 23.f;
        Data->Opacity.Connect(0, SoftIntersection);
        Data->BaseColor.Connect(0, RGB);
        auto* Ambient = Expr<UMaterialExpressionMultiply>(Material);
        Ambient->A.Connect(0, RGB);
        Ambient->ConstB = .21f;
        Data->EmissiveColor.Connect(0, Ambient);
    }
}

UMaterialExpressionTextureObjectParameter* UnitDamageParameter(UMaterial* Material)
{
    auto* Map = Expr<UMaterialExpressionTextureObjectParameter>(Material);
    Map->ParameterName = TEXT("DamageMap");
    Map->Texture = LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
    return Map;
}

void AddInstanceTemporalResponsiveness(UMaterial* Material, int32 DataIndex)
{
    auto* Motion=Expr<UMaterialExpressionPerInstanceCustomData>(Material);
    Motion->DataIndex=DataIndex;
    auto* Interpolator=Expr<UMaterialExpressionVertexInterpolator>(Material);
    Interpolator->Input.Connect(0,Motion);
    auto* Responsiveness=Expr<UMaterialExpressionTemporalResponsivenessOutput>(Material);
    Responsiveness->Input.Connect(0,Interpolator);
}

void ConfigureHunterSurface(UMaterial* Material, UMaterialExpressionCustom* Surface)
{
    const auto AddInput = [&](const TCHAR* Name, UMaterialExpression* Expression) {
        auto& Input = Surface->Inputs.AddDefaulted_GetRef();
        Input.InputName = Name;
        Input.Input.Connect(0, Expression);
    };
    const auto Interpolate = [&](UMaterialExpression* Value) {
        auto* Interpolator = Expr<UMaterialExpressionVertexInterpolator>(Material);
        Interpolator->Input.Connect(0, Value);
        return Interpolator;
    };
    AddInput(TEXT("LocalPosition"), Interpolate(Expr<UMaterialExpressionPreSkinnedPosition>(Material)));
    AddInput(TEXT("LocalNormal"), Interpolate(Expr<UMaterialExpressionPreSkinnedNormal>(Material)));
    auto* InstanceScroll = Expr<UMaterialExpressionPerInstanceCustomData>(Material);
    AddInput(TEXT("TrackScroll"), Interpolate(InstanceScroll));
    auto* HunterDetails = Expr<UMaterialExpressionScalarParameter>(Material);
    HunterDetails->ParameterName = TEXT("HunterDetails");
    HunterDetails->DefaultValue = 1.f;
    AddInput(TEXT("HunterDetails"), HunterDetails);
    AddInput(TEXT("ScreenDepth"), Expr<UMaterialExpressionPixelDepth>(Material));
    auto* InstanceSoot = Expr<UMaterialExpressionPerInstanceCustomData>(Material);
    InstanceSoot->DataIndex = 1;
    AddInput(TEXT("Soot"), Interpolate(InstanceSoot));
    for (const TCHAR* Name : {TEXT("BurnPoint1"), TEXT("BurnPoint2"), TEXT("BurnPoint3")}) {
        auto* Point = Expr<UMaterialExpressionVectorParameter>(Material);
        Point->ParameterName = Name;
        AddInput(Name, Point);
    }
    AddInput(TEXT("DamageMap"), UnitDamageParameter(Material));
    Surface->Code = TEXT(
        "bool belt = HunterDetails > 0 && UV.y <= .075;\n"
        "float2 uv = UV + float2(belt ? TrackScroll : 0, 0);\n"
        // Differentiate the source UVs so the belt scroll boundary does not select a coarse atlas mip.
        "float2 dx = ddx(UV), dy = ddy(UV);\n"
        "float distant = HunterDetails * smoothstep(4500, 6900, ScreenDepth);\n"
        "float colorGradient = exp2(lerp(-.55, 0, distant));\n"
        "float normalGradient = exp2(lerp(-.30, .65, distant));\n"
        "float4 albedo = Texture2DSampleGrad(Color, ColorSampler, uv, dx * colorGradient, dy * colorGradient);\n"
        "float2 legacy = Texture2DSampleGrad(Surface, SurfaceSampler, uv, dx, dy).rg;\n"
        "TangentNormal = normalize(Texture2DSampleGrad(NormalMap, NormalMapSampler, uv, dx * normalGradient, dy * normalGradient).xyz * 2 - 1);\n"
        // The red emission channel and the moving track pattern share the source atlas.
        "float armorAboveWheels = smoothstep(8, 10, LocalPosition.z);\n"
        "legacy.r *= HunterDetails > 0 ? (belt ? 0 : armorAboveWheels) : 1;\n"
        "LampEmission = albedo.rgb * legacy.r * 9;\n"
        "if (HunterDetails > 0 && !belt) LampEmission += armorAboveWheels * VSHunterGreenLampSpill(LocalPosition, LocalNormal, legacy.r);\n"
        "float3 armor = VSHunterArmor(albedo, legacy, TangentNormal, Team.rgb, Wetness, HunterDetails, Metalness, Roughness);\n"
        "float runningGear = belt ? 1 : (1 - armorAboveWheels);\n"
        "Roughness = lerp(Roughness, max(Roughness, .78), distant * runningGear);\n"
        "float2 damageUV = float2(LocalPosition.x + .23 * LocalPosition.y, LocalPosition.z + .88 * LocalPosition.y) / 46 + float2(.17,.31);\n"
        "float2 damageDX = ddx(damageUV), damageDY = ddy(damageUV);\n"
        "[branch] if (Soot > 0) {\n"
        "    float3 damage = Texture2DSampleGrad(DamageMap, DamageMapSampler, damageUV, damageDX, damageDY).rgb;\n"
        "    armor = VSApplyVehicleDamage(armor, albedo.rgb, LocalPosition, damage, BurnPoint1.rgb, BurnPoint2.rgb, BurnPoint3.rgb, Soot, Wetness, Metalness, Roughness, LampEmission);\n"
        "}\n"
        "return armor;");
}

void BuildVehicleArmorMaterial(UMaterial* Material, bool bKronex)
{
    Material->SetShadingModel(MSM_DefaultLit);
    Material->BlendMode = BLEND_Opaque;
    Material->TwoSided = true;
    Material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);

    auto* Surface = Expr<UMaterialExpressionCustom>(Material);
    Surface->OutputType = CMOT_Float3;
    Surface->IncludeFilePaths.Add(bKronex?TEXT("/VerdantSiege/KronexArmor.ush"):TEXT("/VerdantSiege/HunterArmor.ush"));
    auto AddInput = [&](const TCHAR* Name, UMaterialExpression* Expression)
    {
        auto& Input = Surface->Inputs.AddDefaulted_GetRef();
        Input.InputName = Name;
        Input.Input.Connect(0, Expression);
    };
    auto* White = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
    for (const TCHAR* Name : {TEXT("Color"), TEXT("Surface"), TEXT("NormalMap")})
    {
        auto* Texture = Expr<UMaterialExpressionTextureObjectParameter>(Material);
        Texture->ParameterName = Name;
        Texture->Texture = White;
        AddInput(Name, Texture);
    }
    AddInput(TEXT("UV"), Expr<UMaterialExpressionTextureCoordinate>(Material));
    if(!bKronex) {
        auto* Team = Expr<UMaterialExpressionVectorParameter>(Material);
        Team->ParameterName = TEXT("Team");
        Team->DefaultValue = FLinearColor(.055f, .13f, .40f);
        AddInput(TEXT("Team"), Team);
    }
    auto* Wetness = Expr<UMaterialExpressionScalarParameter>(Material);
    Wetness->ParameterName = TEXT("Wetness");
    AddInput(TEXT("Wetness"), Wetness);

    Surface->AdditionalOutputs = {
        {TEXT("Metalness"), CMOT_Float1}, {TEXT("Roughness"), CMOT_Float1},
        {TEXT("TangentNormal"), CMOT_Float3}, {TEXT("LampEmission"), CMOT_Float3}
    };
    Surface->RebuildOutputs();
    if(bKronex) {
        auto* Finish=Expr<UMaterialExpressionScalarParameter>(Material);
        Finish->ParameterName=TEXT("Finish");
        AddInput(TEXT("Finish"),Finish);
        const auto Interpolate=[&](UMaterialExpression* Value) {
            auto* Interpolator=Expr<UMaterialExpressionVertexInterpolator>(Material);
            Interpolator->Input.Connect(0,Value);
            return Interpolator;
        };
        AddInput(TEXT("LocalPosition"),Interpolate(Expr<UMaterialExpressionPreSkinnedPosition>(Material)));
        int32 DataIndex=0;
        for(const TCHAR* Name:{TEXT("ScorchZone0"),TEXT("ScorchZone1")}) {
            UMaterialExpressionAppendVector* Pairs[2];
            for(auto*& Pair:Pairs) {
                Pair=Expr<UMaterialExpressionAppendVector>(Material);
                for(auto* Channel:{&Pair->A,&Pair->B}) {
                    auto* Scalar=Expr<UMaterialExpressionPerInstanceCustomData>(Material);
                    Scalar->DataIndex=DataIndex++;
                    Channel->Connect(0,Scalar);
                }
            }
            auto* Zone=Expr<UMaterialExpressionAppendVector>(Material);
            Zone->A.Connect(0,Pairs[0]);
            Zone->B.Connect(0,Pairs[1]);
            AddInput(Name,Interpolate(Zone));
        }
        AddInput(TEXT("DamageMap"),UnitDamageParameter(Material));
        auto* WreckMap=Expr<UMaterialExpressionTextureObjectParameter>(Material);
        WreckMap->ParameterName=TEXT("WreckMap");
        WreckMap->Texture=White;
        AddInput(TEXT("WreckMap"),WreckMap);
        Surface->Code=TEXT(
            "float4 albedo = Texture2DSample(Color, ColorSampler, UV);\n"
            "float2 legacy = Texture2DSample(Surface, SurfaceSampler, UV).rg;\n"
            "TangentNormal = normalize(Texture2DSample(NormalMap, NormalMapSampler, UV).xyz * 2 - 1);\n"
            "float3 armor = VSKronexArmor(albedo, legacy, TangentNormal, Finish, Wetness, Metalness, Roughness, LampEmission);\n"
            "float2 wreckUV = float2(LocalPosition.x + .45 * LocalPosition.y, LocalPosition.z + .67 * LocalPosition.y) / 42 + float2(.31,.54);\n"
            "float2 wreckDX = ddx(wreckUV), wreckDY = ddy(wreckUV);\n"
            "[branch] if (ScorchZone0.w < 0) {\n"
            "    float3 wreck = Texture2DSampleGrad(WreckMap, WreckMapSampler, wreckUV, wreckDX, wreckDY).rgb;\n"
            "    return VSKronexWreck(wreck, albedo.rgb, Wetness, Metalness, Roughness, LampEmission);\n"
            "}\n"
            "float soot = max(VSKronexScorchFalloff(LocalPosition, ScorchZone0), VSKronexScorchFalloff(LocalPosition, ScorchZone1));\n"
            "float3 wear = Texture2DSample(DamageMap, DamageMapSampler, UV * 1.35 + .12).rgb;\n"
            "return VSKronexScorch(armor, wear, soot, Wetness, Metalness, Roughness, LampEmission);");
    } else {
        ConfigureHunterSurface(Material, Surface);
    }

    auto* Data = Material->GetEditorOnlyData();
    Data->BaseColor.Connect(0, Surface);
    Data->Metallic.Connect(1, Surface);
    Data->Roughness.Connect(2, Surface);
    Data->Normal.Connect(3, Surface);
    Data->EmissiveColor.Connect(4, Surface);
}

UMaterialExpressionMaterialFunctionCall* BuildTemporalDither(UMaterial* Material, UMaterialExpression* Opacity) {
    auto* Dither=Expr<UMaterialExpressionMaterialFunctionCall>(Material);
    auto* Function=LoadObject<UMaterialFunctionInterface>(nullptr,TEXT("/Engine/Functions/Engine_MaterialFunctions02/Utility/DitherTemporalAA.DitherTemporalAA"));
    check(Function);
    Dither->SetMaterialFunction(Function);
    Dither->FunctionInputs[0].Input.Connect(0,Opacity);
    return Dither;
}

UMaterialExpressionMaterialFunctionCall* BuildInstanceFade(UMaterial* Material) {
    auto* Opacity=Expr<UMaterialExpressionPerInstanceCustomData>(Material);
    Opacity->ConstDefaultValue=1.f;
    auto* InterpolatedOpacity=Expr<UMaterialExpressionVertexInterpolator>(Material);
    InterpolatedOpacity->Input.Connect(0,Opacity);
    return BuildTemporalDither(Material,InterpolatedOpacity);
}

void BuildWoodlandMaterial(UMaterial* Material) {
    Material->SetShadingModel(MSM_TwoSidedFoliage);
    Material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
    Material->BlendMode = BLEND_Masked;
    Material->TwoSided = true;
    Material->DitheredLODTransition = true;
    Material->OpacityMaskClipValue = .3333f;
    Material->MaxWorldPositionOffsetDisplacement = 12.f;
    Material->bTangentSpaceNormal = false;

    auto* UV = Expr<UMaterialExpressionTextureCoordinate>(Material);
    auto* World = Expr<UMaterialExpressionWorldPosition>(Material);
    World->WorldPositionShaderOffset = WPT_ExcludeAllShaderOffsets;
    auto* Crown = Expr<UMaterialExpressionVertexColor>(Material);
    auto* Instance = Expr<UMaterialExpressionPerInstanceCustomData>(Material);
    Instance->ConstDefaultValue = 1.4f;
    auto* Seed = Expr<UMaterialExpressionVertexInterpolator>(Material);
    Seed->Input.Connect(0, Instance);
    auto* VertexNormal = Expr<UMaterialExpressionVertexInterpolator>(Material);
    VertexNormal->Input.Connect(0, Expr<UMaterialExpressionVertexNormalWS>(Material));
    auto* Species = Expr<UMaterialExpressionScalarParameter>(Material);
    Species->ParameterName = TEXT("Tree");
    Species->DefaultValue = 4.f;

    const auto Add = [](UMaterialExpressionCustom* Node, const TCHAR* Name,
                        UMaterialExpression* Expression, int32 Output = 0) {
        auto& Input = Node->Inputs.AddDefaulted_GetRef();
        Input.InputName = Name;
        Input.Input.Connect(Output, Expression);
    };
    auto* Surface = Expr<UMaterialExpressionCustom>(Material);
    Surface->OutputType = CMOT_Float3;
    Surface->IncludeFilePaths.Add(TEXT("/VerdantSiege/WoodlandLeaf.ush"));
    Add(Surface, TEXT("UV"), UV);
    Add(Surface, TEXT("W"), World);
    Add(Surface, TEXT("Crown"), Crown);
    Add(Surface, TEXT("Seed"), Seed);
    Add(Surface, TEXT("Species"), Species);
    Add(Surface, TEXT("N"), VertexNormal);
    auto* SnowCoverage = Expr<UMaterialExpressionScalarParameter>(Material);
    SnowCoverage->ParameterName = TEXT("SnowCoverage");
    Add(Surface, TEXT("SnowCoverage"), SnowCoverage);
    Surface->AdditionalOutputs = {
        {TEXT("Transmission"), CMOT_Float3}, {TEXT("Roughness"), CMOT_Float1}, {TEXT("Occlusion"), CMOT_Float1}
    };
    Surface->RebuildOutputs();
    Surface->Code = TEXT("return WoodlandSurface(UV,W,Crown,Seed,Species,N,SnowCoverage,Transmission,Roughness,Occlusion);");

    auto* Wind = Expr<UMaterialExpressionCustom>(Material);
    Wind->OutputType = CMOT_Float3;
    Wind->IncludeFilePaths.Add(TEXT("/VerdantSiege/GroundCover.ush"));
    auto* WindScale = Expr<UMaterialExpressionScalarParameter>(Material);
    WindScale->ParameterName = TEXT("WindScale");
    WindScale->DefaultValue = 2.3f;
    Add(Wind, TEXT("W"), World);
    Add(Wind, TEXT("H"), Crown, 1);
    Add(Wind, TEXT("T"), Expr<UMaterialExpressionTime>(Material));
    Add(Wind, TEXT("Scale"), WindScale);
    Wind->Code = TEXT("return GroundCoverWind(W,H,T)*Scale;");

    auto* Normal = Expr<UMaterialExpressionCustom>(Material);
    Normal->OutputType = CMOT_Float3;
    Add(Normal, TEXT("N"), VertexNormal);
    Add(Normal, TEXT("Crown"), Crown);
    Normal->Code = TEXT("float3 leaf=normalize(float3(N.xy*.82,max(.30,N.z)));return normalize(lerp(N,leaf,step(.5,Crown.b)));");

    auto* Data = Material->GetEditorOnlyData();
    Data->BaseColor.Connect(0, Surface);
    Data->SubsurfaceColor.Connect(1, Surface);
    Data->Roughness.Connect(2, Surface);
    Data->AmbientOcclusion.Connect(3, Surface);
    Data->Normal.Connect(0, Normal);
    Data->WorldPositionOffset.Connect(0, Wind);
    Data->OpacityMask.Connect(0, BuildTemporalDither(Material, Expr<UMaterialExpressionPerInstanceFadeAmount>(Material)));
}

void AddCorpseFade(UMaterial* Material,UMaterialExpression* AtlasAlpha) {
    auto* Mask=Expr<UMaterialExpressionMultiply>(Material);
    Mask->A.Connect(0,AtlasAlpha);
    Mask->B.Connect(0,BuildInstanceFade(Material));
    Material->GetEditorOnlyData()->OpacityMask.Connect(0,Mask);
}

void ConfigureInfantryDamage(UMaterial* Material, int32 DamageIndex) {
    auto& Emissive=Material->GetEditorOnlyData()->EmissiveColor;
    auto* Overlay=Expr<UMaterialExpressionCustom>(Material);
    Overlay->OutputType=CMOT_Float3;
    auto* Damage=Expr<UMaterialExpressionPerInstanceCustomData>(Material);
    Damage->DataIndex=DamageIndex;
    auto* State=Expr<UMaterialExpressionVertexInterpolator>(Material);
    State->Input.Connect(0,Damage);
    const auto AddInput=[&](const TCHAR* Name, UMaterialExpression* Expression) {
        auto& Input=Overlay->Inputs.AddDefaulted_GetRef();
        Input.InputName=Name;
        Input.Input.Connect(0,Expression);
    };
    AddInput(TEXT("Color"),Emissive.Expression);
    AddInput(TEXT("Scorch"),State);
    AddInput(TEXT("DamageMap"),UnitDamageParameter(Material));
    AddInput(TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(Material));
    Overlay->Code=TEXT("float2 uv = UV * float2(.85, 1.1) + float2(.42, .15);\n")
        TEXT("float2 dx = ddx(uv), dy = ddy(uv);\n")
        TEXT("[branch] if (Scorch > 0) {\n")
        TEXT("    float3 wear = Texture2DSampleGrad(DamageMap, DamageMapSampler, uv, dx, dy).rgb;\n")
        TEXT("    float textureDetail = lerp(.30, .75, smoothstep(.02, .35, dot(Color, float3(.2126,.7152,.0722))));\n")
        TEXT("    return lerp(Color, wear * textureDetail, Scorch * .84);\n")
        TEXT("}\nreturn Color;");
    Emissive.Connect(0,Overlay);
}

UMaterial* MakeMaterial(const FString& Name,int32 Kind) {
    FString PackageName=TEXT("/Game/Materials/")+Name;
    auto* Existing=LoadObject<UMaterial>(nullptr,*(PackageName+TEXT(".")+Name));
    const bool bInfantry=Kind==1||Kind==CorpseMaterialKind;
    const bool bSnowAware=Kind==MeadowShrubMaterialKind||Kind==MeadowGrassMaterialKind||
        Kind==WoodlandLeafMaterialKind||Kind==SummerPassMaterialKind||Kind==21;
    const bool bWinterTerrain=Kind==SummerPassMaterialKind&&Name==TEXT("M_SnowPass");
    const bool bOutpostTerrain=Kind==SummerPassMaterialKind&&Name==TEXT("M_OutpostPass");
    bool bHasSnowParameter=false;
    bool bHasWindLayer=false;
    if(Existing)for(UMaterialExpression* Expression:Existing->GetExpressions()) {
        if(const auto* Scalar=Cast<UMaterialExpressionScalarParameter>(Expression)) {
            const FName Expected=Kind==21?FName(TEXT("Snowfall")):FName(TEXT("SnowCoverage"));
            bHasSnowParameter|=Scalar->ParameterName==Expected;
        }
        if(bWinterTerrain)if(const auto* Texture=Cast<UMaterialExpressionTextureObjectParameter>(Expression)) {
            bHasWindLayer|=Texture->ParameterName==TEXT("WindColor");
        }
    }
    const bool bRebuildSnowPass=Existing&&bWinterTerrain&&!bHasWindLayer;
    if(Existing&&!bRebuildSnowPass&&(!bSnowAware||bHasSnowParameter)&&
        (Kind!=MeadowShrubMaterialKind||Existing->DitheredLODTransition))return Existing;
    UPackage* Package=Existing?Existing->GetOutermost():CreatePackage(*PackageName);
    auto* M=Existing?Existing:NewObject<UMaterial>(Package,*Name,RF_Public|RF_Standalone);
    if(bRebuildSnowPass)M->GetExpressionCollection().Empty();
    auto SaveMaterial=[&](){
        M->PostEditChange();
        FString File=FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(PackageName,FPackageName::GetAssetPackageExtension()));
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(File),true);
        FSavePackageArgs Save;Save.TopLevelFlags=RF_Public|RF_Standalone;Save.SaveFlags=SAVE_NoError;
        checkf(UPackage::SavePackage(Package,M,*File,Save),TEXT("Could not save required material: %s"),*File);
        return M;
    };
    if(Kind==SnowVillageMaterialKind||Kind==SnowVillageTimberMaterialKind) {
        M->SetShadingModel(MSM_DefaultLit);
        M->bTangentSpaceNormal=false;
        auto* Surface=Expr<UMaterialExpressionCustom>(M);
        Surface->OutputType=CMOT_Float3;
        Surface->IncludeFilePaths.Add(TEXT("/VerdantSiege/SnowVillage.ush"));
        Surface->AdditionalOutputs={{TEXT("SurfaceNormal"),CMOT_Float3},{TEXT("SurfaceRoughness"),CMOT_Float1},
            {TEXT("SurfaceMetalness"),CMOT_Float1},{TEXT("SurfaceAO"),CMOT_Float1}};
        Surface->RebuildOutputs();
        const auto Bind=[&](const TCHAR* Name,UMaterialExpression* Expression,int32 Output=0) {
            auto& Input=Surface->Inputs.AddDefaulted_GetRef();
            Input.InputName=Name;
            Input.Input.Connect(Output,Expression);
        };
        auto* DefaultTexture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
        for(const TCHAR* Channel:{TEXT("Color"),TEXT("NormalMap"),TEXT("ARM"),TEXT("Snow")}) {
            auto* Texture=Expr<UMaterialExpressionTextureObjectParameter>(M);
            Texture->ParameterName=Channel;
            Texture->Texture=DefaultTexture;
            Bind(Channel,Texture);
        }
        Bind(TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(M));
        Bind(TEXT("Position"),Expr<UMaterialExpressionWorldPosition>(M));
        auto* Normal=Expr<UMaterialExpressionVertexInterpolator>(M);
        Normal->Input.Connect(0,Expr<UMaterialExpressionVertexNormalWS>(M));
        Bind(TEXT("VertexNormal"),Normal);
        Bind(TEXT("Height"),Expr<UMaterialExpressionVertexColor>(M),4);
        for(const TCHAR* Parameter:{TEXT("SnowLine"),TEXT("SnowAmount")}) {
            auto* Scalar=Expr<UMaterialExpressionScalarParameter>(M);
            Scalar->ParameterName=Parameter;
            Bind(Parameter,Scalar);
        }
        Surface->Code=TEXT("return VSVillageSurface(UV,Position,VertexNormal,Height,Color,ColorSampler,"
            "NormalMap,NormalMapSampler,ARM,ARMSampler,Snow,SnowSampler,SnowLine,SnowAmount,");
        if(Kind==SnowVillageTimberMaterialKind) {
            auto* LocalPosition=Expr<UMaterialExpressionVertexInterpolator>(M);
            LocalPosition->Input.Connect(0,Expr<UMaterialExpressionPreSkinnedPosition>(M));
            Bind(TEXT("LocalPosition"),LocalPosition);
            Surface->Code+=TEXT("LocalPosition,1.0,");
        }
        Surface->Code+=TEXT("SurfaceNormal,SurfaceRoughness,SurfaceMetalness,SurfaceAO);");
        auto* Data=M->GetEditorOnlyData();
        Data->BaseColor.Connect(0,Surface);
        Data->Normal.Connect(1,Surface);
        Data->Roughness.Connect(2,Surface);
        Data->Metallic.Connect(3,Surface);
        Data->AmbientOcclusion.Connect(4,Surface);
        return SaveMaterial();
    }
    if(Kind==MeadowShrubMaterialKind) {
        M->DitheredLODTransition=true;
    }
    if(Kind==RockyDesertMaterialKind||Kind==RockyDesertDemoFinishMaterialKind) {
        M->SetShadingModel(MSM_DefaultLit);
        M->bTangentSpaceNormal=false;
        auto* Surface=Expr<UMaterialExpressionCustom>(M);
        Surface->OutputType=CMOT_Float3;
        Surface->IncludeFilePaths.Add(TEXT("/VerdantSiege/RockyDesert.ush"));
        Surface->AdditionalOutputs={{TEXT("WorldNormal"),CMOT_Float3},{TEXT("Roughness"),CMOT_Float1}};
        Surface->RebuildOutputs();
        const auto Bind=[&](const TCHAR* Name,UMaterialExpression* Expression,int32 Output=0) {
            auto& Input=Surface->Inputs.AddDefaulted_GetRef();
            Input.InputName=Name;
            Input.Input.Connect(Output,Expression);
        };
        auto* DefaultTexture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
        for(const TCHAR* Channel:{TEXT("Sand"),TEXT("Ripple"),TEXT("Cliff"),TEXT("SandNormal"),TEXT("RippleNormal"),
            TEXT("CliffNormal"),TEXT("Deposit"),TEXT("DepositNormal"),TEXT("DepositRoughness")}) {
            auto* Texture=Expr<UMaterialExpressionTextureObjectParameter>(M);
            Texture->ParameterName=Channel;
            Texture->Texture=DefaultTexture;
            Bind(Channel,Texture);
        }
        auto* Normal=Expr<UMaterialExpressionVertexInterpolator>(M);
        Normal->Input.Connect(0,Expr<UMaterialExpressionVertexNormalWS>(M));
        auto* Mask=Expr<UMaterialExpressionVertexColor>(M);
        Bind(TEXT("World"),Expr<UMaterialExpressionWorldPosition>(M));
        Bind(TEXT("Normal"),Normal);
        Bind(TEXT("Road"),Mask,1);
        Bind(TEXT("Ruts"),Mask,2);
        Surface->Code=TEXT("return VSRockyDesert(Sand,SandSampler,Ripple,RippleSampler,Cliff,CliffSampler,"
            "SandNormal,SandNormalSampler,RippleNormal,RippleNormalSampler,CliffNormal,CliffNormalSampler,"
            "Deposit,DepositSampler,DepositNormal,DepositRoughness,"
            "World,Normal,Road,Ruts,");
        if(Kind==RockyDesertDemoFinishMaterialKind)Surface->Code+=TEXT("1.0,");
        Surface->Code+=TEXT("WorldNormal,Roughness);");
        auto* Data=M->GetEditorOnlyData();
        Data->BaseColor.Connect(0,Surface);
        Data->Normal.Connect(1,Surface);
        Data->Roughness.Connect(2,Surface);
        AddSurfaceWetness(M,true);
        return SaveMaterial();
    }
    if(Kind==RockyDesertMountainMaterialKind) {
        M->SetShadingModel(MSM_DefaultLit);
        M->bTangentSpaceNormal=false;
        M->bUsedWithInstancedStaticMeshes=true;
        auto* Surface=Expr<UMaterialExpressionCustom>(M);
        Surface->OutputType=CMOT_Float3;
        Surface->IncludeFilePaths.Add(TEXT("/VerdantSiege/RockyDesertMountain.ush"));
        Surface->AdditionalOutputs={{TEXT("WorldNormal"),CMOT_Float3},{TEXT("Roughness"),CMOT_Float1},{TEXT("AO"),CMOT_Float1}};
        Surface->RebuildOutputs();
        const auto Bind=[&](const TCHAR* Name,UMaterialExpression* Expression) {
            auto& Input=Surface->Inputs.AddDefaulted_GetRef();
            Input.InputName=Name;
            Input.Input.Connect(0,Expression);
        };
        auto* DefaultTexture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
        for(const TCHAR* Channel:{TEXT("Stone"),TEXT("StoneNormal"),TEXT("StoneARM"),TEXT("Sand"),TEXT("SandRoughness")}) {
            auto* Texture=Expr<UMaterialExpressionTextureObjectParameter>(M);
            Texture->ParameterName=Channel;
            Texture->Texture=DefaultTexture;
            Bind(Channel,Texture);
        }
        auto* Normal=Expr<UMaterialExpressionVertexInterpolator>(M);
        Normal->Input.Connect(0,Expr<UMaterialExpressionVertexNormalWS>(M));
        Bind(TEXT("World"),Expr<UMaterialExpressionWorldPosition>(M));
        Bind(TEXT("Normal"),Normal);
        Surface->Code=TEXT("return VSRockyDesertMountain(Stone,StoneSampler,StoneNormal,StoneNormalSampler,"
            "StoneARM,StoneARMSampler,Sand,SandSampler,SandRoughness,World,Normal,WorldNormal,Roughness,AO);");
        auto* Data=M->GetEditorOnlyData();
        Data->BaseColor.Connect(0,Surface);
        Data->Normal.Connect(1,Surface);
        Data->Roughness.Connect(2,Surface);
        Data->AmbientOcclusion.Connect(3,Surface);
        AddSurfaceWetness(M,true);
        return SaveMaterial();
    }
    if(Kind==SummerPassMaterialKind) {
        M->SetShadingModel(MSM_DefaultLit);
        M->bTangentSpaceNormal=false;
        auto* Surface=Expr<UMaterialExpressionCustom>(M);
        Surface->OutputType=CMOT_Float3;
        Surface->IncludeFilePaths.Add(TEXT("/VerdantSiege/SummerPass.ush"));
        Surface->AdditionalOutputs={{TEXT("WorldNormal"),CMOT_Float3},{TEXT("RoadRoughness"),CMOT_Float1},{TEXT("RoadAO"),CMOT_Float1}};
        Surface->RebuildOutputs();
        const auto BindTexture=[&](const TCHAR* Channel) {
            auto* Texture=Expr<UMaterialExpressionTextureObjectParameter>(M);
            Texture->ParameterName=Channel;
            Texture->Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
            auto& Input=Surface->Inputs.AddDefaulted_GetRef();
            Input.InputName=Channel;
            Input.Input.Connect(0,Texture);
        };
        for(const TCHAR* Channel:{TEXT("Grass"),TEXT("Leafy"),TEXT("Dirt"),TEXT("Rock"),TEXT("GrassNormal"),TEXT("DirtNormal"),
            TEXT("Paving"),TEXT("PavingNormal"),TEXT("PavingARM"),TEXT("Worn"),TEXT("WornNormal"),TEXT("WornARM"),
            TEXT("SnowColor"),TEXT("SnowNormal"),TEXT("SnowARM")}) {
            BindTexture(Channel);
        }
        if(bWinterTerrain) {
            for(const TCHAR* Channel:{TEXT("PackedColor"),TEXT("PackedNormal"),TEXT("PackedARM"),
                    TEXT("WindColor"),TEXT("WindNormal"),TEXT("WindARM")}) BindTexture(Channel);
        }
        auto* Normal=Expr<UMaterialExpressionVertexInterpolator>(M);
        Normal->Input.Connect(0,Expr<UMaterialExpressionVertexNormalWS>(M));
        auto& WorldInput=Surface->Inputs.AddDefaulted_GetRef();
        WorldInput.InputName=TEXT("World");
        WorldInput.Input.Connect(0,Expr<UMaterialExpressionWorldPosition>(M));
        auto& NormalInput=Surface->Inputs.AddDefaulted_GetRef();
        NormalInput.InputName=TEXT("Normal");
        NormalInput.Input.Connect(0,Normal);
        auto* HalfWidth=Expr<UMaterialExpressionScalarParameter>(M);
        HalfWidth->ParameterName=TEXT("HalfWidth");
        HalfWidth->DefaultValue=ASiegeGameMode::SummerAsphaltHalfWidth;
        auto& WidthInput=Surface->Inputs.AddDefaulted_GetRef();
        WidthInput.InputName=TEXT("HalfWidth");
        WidthInput.Input.Connect(0,HalfWidth);
        auto& CorridorInput=Surface->Inputs.AddDefaulted_GetRef();
        CorridorInput.InputName=TEXT("Corridor");
        auto* Vertex=Expr<UMaterialExpressionVertexColor>(M);
        CorridorInput.Input.Connect(1,Vertex);
        if(bOutpostTerrain) {
            auto& CourtyardInput=Surface->Inputs.AddDefaulted_GetRef();
            CourtyardInput.InputName=TEXT("Courtyard");
            CourtyardInput.Input.Connect(2,Vertex);
        }
        if(bWinterTerrain) {
            auto& StreetCross=Surface->Inputs.AddDefaulted_GetRef();
            StreetCross.InputName=TEXT("StreetCross");
            StreetCross.Input.Connect(2,Vertex);
            auto& StreetSpan=Surface->Inputs.AddDefaulted_GetRef();
            StreetSpan.InputName=TEXT("StreetSpan");
            StreetSpan.Input.Connect(3,Vertex);
            auto* StreetWidth=Expr<UMaterialExpressionScalarParameter>(M);
            StreetWidth->ParameterName=TEXT("StreetHalfWidth");
            StreetWidth->DefaultValue=SnowVillage::BranchHalfWidth;
            auto& StreetWidthInput=Surface->Inputs.AddDefaulted_GetRef();
            StreetWidthInput.InputName=TEXT("StreetHalfWidth");
            StreetWidthInput.Input.Connect(0,StreetWidth);
        }
        auto* SnowCoverage=Expr<UMaterialExpressionScalarParameter>(M);
        SnowCoverage->ParameterName=TEXT("SnowCoverage");
        auto& SnowInput=Surface->Inputs.AddDefaulted_GetRef();
        SnowInput.InputName=TEXT("SnowCoverage");
        SnowInput.Input.Connect(0,SnowCoverage);
        Surface->Code=FString::Printf(TEXT("return %s(Grass,GrassSampler,Leafy,LeafySampler,Dirt,DirtSampler,Rock,RockSampler,GrassNormal,GrassNormalSampler,DirtNormal,DirtNormalSampler,"
            "Paving,PavingSampler,PavingNormal,PavingNormalSampler,PavingARM,PavingARMSampler,Worn,WornSampler,WornNormal,WornNormalSampler,WornARM,WornARMSampler,"
            "SnowColor,SnowColorSampler,%sWorld,Normal,Corridor,HalfWidth,SnowCoverage,%sWorldNormal,RoadRoughness,RoadAO);"),
            bWinterTerrain?TEXT("VSPass"):bOutpostTerrain?TEXT("VSOutpostPass"):TEXT("VSSummerPass"),
            bWinterTerrain?TEXT("SnowNormal,SnowARM,PackedColor,PackedNormal,PackedARM,WindColor,WindNormal,WindARM,"):
                           TEXT("SnowNormal,SnowNormalSampler,SnowARM,SnowARMSampler,"),
            bWinterTerrain?TEXT("float3(StreetCross,StreetSpan,StreetHalfWidth),"):bOutpostTerrain?TEXT("Courtyard,"):TEXT(""));
        auto* Data=M->GetEditorOnlyData();
        Data->BaseColor.Connect(0,Surface);
        Data->Normal.Connect(1,Surface);
        Data->Roughness.Connect(2,Surface);
        Data->AmbientOcclusion.Connect(3,Surface);
        AddSurfaceWetness(M,true);
        return SaveMaterial();
    }
    if(Kind==GroundCraterMaterialKind) {
        M->MaterialDomain=MD_DeferredDecal;
        M->BlendMode=BLEND_Translucent;
        auto* Crater=Expr<UMaterialExpressionCustom>(M);
        Crater->OutputType=CMOT_Float3;
        Crater->IncludeFilePaths.Add(TEXT("/VerdantSiege/GroundCrater.ush"));
        Crater->Code=TEXT("return VSGroundCrater(UV, Soil.rgb, Fade, CraterNormal, Coverage, Matte);");
        auto* Soil=Expr<UMaterialExpressionVectorParameter>(M);
        Soil->ParameterName=TEXT("Soil");
        Soil->DefaultValue=FLinearColor(.20f,.123f,.073f);
        auto* Fade=Expr<UMaterialExpressionScalarParameter>(M);
        Fade->ParameterName=TEXT("Fade");
        Fade->DefaultValue=1.f;
        for(const auto& [InputName,Input]:{TPair<FName,UMaterialExpression*>(TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(M)),
                {TEXT("Soil"),Soil},{TEXT("Fade"),Fade}}) {
            auto& Slot=Crater->Inputs.AddDefaulted_GetRef();
            Slot.InputName=InputName;
            Slot.Input.Connect(0,Input);
        }
        Crater->AdditionalOutputs={
            {TEXT("CraterNormal"),CMOT_Float3},{TEXT("Coverage"),CMOT_Float1},{TEXT("Matte"),CMOT_Float1}
        };
        Crater->RebuildOutputs();
        auto* Data=M->GetEditorOnlyData();
        Data->BaseColor.Connect(0,Crater);
        Data->Normal.Connect(1,Crater);
        Data->Opacity.Connect(2,Crater);
        Data->Roughness.Connect(3,Crater);
        return SaveMaterial();
    }
    if(Kind==VirexShieldMaterialKind) {
        M->SetShadingModel(MSM_Unlit);
        M->BlendMode=BLEND_Additive;
        auto* Effect=Expr<UMaterialExpressionCustom>(M);
        Effect->OutputType=CMOT_Float4;
        Effect->IncludeFilePaths.Add(TEXT("/VerdantSiege/VirexProtectiveField.ush"));
        const auto Input=[&](const TCHAR* Label,UMaterialExpression* Expression) {
            auto& Value=Effect->Inputs.AddDefaulted_GetRef();
            Value.InputName=Label;
            Value.Input.Connect(0,Expression);
        };
        const auto Scalar=[&](const TCHAR* Label,float DefaultValue) {
            auto* Parameter=Expr<UMaterialExpressionScalarParameter>(M);
            Parameter->ParameterName=Label;
            Parameter->DefaultValue=DefaultValue;
            Input(Label,Parameter);
        };
        for(const TCHAR* Label:{TEXT("ColorAtlas"),TEXT("SurfaceAtlas"),TEXT("CellTile")}) {
            auto* Atlas=Expr<UMaterialExpressionTextureObjectParameter>(M);
            Atlas->ParameterName=Label;
            Atlas->Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
            Atlas->SamplerType=SAMPLERTYPE_LinearColor;
            Input(Label,Atlas);
        }
        Input(TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(M));
        Input(TEXT("SurfaceNormal"),Expr<UMaterialExpressionPixelNormalWS>(M));
        Input(TEXT("Eye"),Expr<UMaterialExpressionCameraVectorWS>(M));
        auto* IntersectionDepth=Expr<UMaterialExpressionDepthFade>(M);
        IntersectionDepth->OpacityDefault=1.f;
        IntersectionDepth->FadeDistanceDefault=58.f;
        Input(TEXT("IntersectionDepth"),IntersectionDepth);
        auto* SunDirection=Expr<UMaterialExpressionVectorParameter>(M);
        SunDirection->ParameterName=TEXT("SunDirection");
        SunDirection->DefaultValue=FLinearColor(0,0,1);
        Input(TEXT("SunDirection"),SunDirection);
        Scalar(TEXT("DomeAge"),0.f);
        Scalar(TEXT("DomeSway"),0.f);
        Effect->Code=TEXT("return VSSiegeVirexProtectiveField(ColorAtlas,ColorAtlasSampler,SurfaceAtlas,SurfaceAtlasSampler,CellTile,CellTileSampler,UV,SurfaceNormal,Eye,SunDirection.rgb,DomeAge,DomeSway,IntersectionDepth);");

        auto* Color=Expr<UMaterialExpressionComponentMask>(M);
        Color->R=Color->G=Color->B=true;
        Color->Input.Connect(0,Effect);
        auto* Alpha=Expr<UMaterialExpressionComponentMask>(M);
        Alpha->A=true;
        Alpha->Input.Connect(0,Effect);
        M->GetEditorOnlyData()->EmissiveColor.Connect(0,Color);
        M->GetEditorOnlyData()->Opacity.Connect(0,Alpha);
        return SaveMaterial();
    }
    if((Kind>=StrikeReticleMaterialKind&&Kind<=BomberWakeMaterialKind)||Kind==BomberFlameMaterialKind||Kind==SunRayMaterialKind) {
        M->SetShadingModel(MSM_Unlit);
        M->BlendMode=Kind==StrikeEnergyMaterialKind||Kind==SunVolumeMaterialKind||Kind==BomberFlameMaterialKind||Kind==SunRayMaterialKind?
            BLEND_Additive:BLEND_Translucent;
        M->TwoSided=true;
        // The integration shader clips to scene depth, including when the eye is inside the proxy.
        M->bDisableDepthTest=Kind==SunVolumeMaterialKind;
        auto* Effect=Expr<UMaterialExpressionCustom>(M);
        Effect->OutputType=CMOT_Float4;
        Effect->IncludeFilePaths.Add(TEXT("/VerdantSiege/StrikeAbilities.ush"));
        const auto Input=[&](const TCHAR* Label,UMaterialExpression* Expression,int32 Output=0) {
            auto& Value=Effect->Inputs.AddDefaulted_GetRef();
            Value.InputName=Label;
            Value.Input.Connect(Output,Expression);
        };
        Input(TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(M));
        auto* State=Expr<UMaterialExpressionTextureCoordinate>(M);
        State->CoordinateIndex=1;
        Input(TEXT("State"),State);
        auto* Tint=Expr<UMaterialExpressionVertexColor>(M);
        Input(TEXT("Tint"),Tint);
        Input(TEXT("Coverage"),Tint,4);
        if(Kind==SunVolumeMaterialKind) {
            auto* Shape=Expr<UMaterialExpressionTextureCoordinate>(M);Shape->CoordinateIndex=2;
            auto* Motion=Expr<UMaterialExpressionTextureCoordinate>(M);Motion->CoordinateIndex=3;
            Input(TEXT("Shape"),Shape);
            Input(TEXT("Motion"),Motion);
            Input(TEXT("ProxyPosition"),Expr<UMaterialExpressionWorldPosition>(M));
            Input(TEXT("EyePosition"),Expr<UMaterialExpressionCameraPositionWS>(M));
            Input(TEXT("BackgroundDepth"),Expr<UMaterialExpressionSceneDepth>(M));
            Input(TEXT("BoundsDepth"),Expr<UMaterialExpressionPixelDepth>(M));
            Effect->Code=TEXT("return VSSiegeSunVolume(UV,State,Shape,Motion,ProxyPosition,EyePosition,BackgroundDepth,BoundsDepth,float4(Tint,Coverage));");
        } else if(Kind==SunBeamSmokeMaterialKind) {
            auto* Atlas=Expr<UMaterialExpressionTextureObjectParameter>(M);
            Atlas->ParameterName=TEXT("SmokeAtlas");
            Atlas->Texture=LoadObject<UTexture2D>(nullptr,
                TEXT("/Game/NiagaraExplosion01/Textures/T_Smoke_SubUV_8x8_002.T_Smoke_SubUV_8x8_002"));
            const auto* Texture=Cast<UTexture2D>(Atlas->Texture);
            checkf(Texture&&Texture->GetSizeX()<=2048&&Texture->GetSizeY()<=2048,
                TEXT("Black Sun requires the Niagara smoke atlas within the 2048-pixel limit"));
            Atlas->AutoSetSampleType();
            Input(TEXT("SmokeAtlas"),Atlas);
            Input(TEXT("BackgroundDepth"),Expr<UMaterialExpressionSceneDepth>(M));
            Input(TEXT("SpriteDepth"),Expr<UMaterialExpressionPixelDepth>(M));
            Effect->Code=TEXT("return VSSiegeSunBeamSmoke(SmokeAtlas,SmokeAtlasSampler,UV,State,BackgroundDepth-SpriteDepth,float4(Tint,Coverage));");
        } else if(Kind==BomberFlameMaterialKind) {
            for(const TCHAR* ParameterName:{TEXT("JetNoise"),TEXT("JetMask")}) {
                auto* Texture=Expr<UMaterialExpressionTextureObjectParameter>(M);
                Texture->ParameterName=ParameterName;
                Texture->Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
                Texture->SamplerType=SAMPLERTYPE_LinearColor;
                Input(ParameterName,Texture);
            }
            Effect->Code=TEXT("return VSSiegeBomberJet(JetNoise,JetNoiseSampler,JetMask,JetMaskSampler,UV,State,float4(Tint,Coverage));");
        } else if(Kind==BomberWakeMaterialKind) {
            auto* Pattern=Expr<UMaterialExpressionTextureObjectParameter>(M);
            Pattern->ParameterName=TEXT("Pattern");
            Pattern->Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
            Pattern->SamplerType=SAMPLERTYPE_LinearColor;
            Input(TEXT("Pattern"),Pattern);
            Input(TEXT("Position"),Expr<UMaterialExpressionWorldPosition>(M));
            Input(TEXT("BackgroundDepth"),Expr<UMaterialExpressionSceneDepth>(M));
            Input(TEXT("SmokeDepth"),Expr<UMaterialExpressionPixelDepth>(M));
            Effect->Code=TEXT("return VSSiegeBomberWake(Pattern,PatternSampler,UV,State,Position,BackgroundDepth-SmokeDepth);");
        } else if(Kind==SunRayMaterialKind) {
            auto* Plasma=Expr<UMaterialExpressionTextureObjectParameter>(M);
            Plasma->ParameterName=TEXT("Plasma");
            Plasma->Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
            Plasma->SamplerType=SAMPLERTYPE_LinearColor;
            Input(TEXT("Plasma"),Plasma);
            Effect->Code=TEXT("return VSSiegeSunRay(Plasma,PlasmaSampler,UV,State,float4(Tint,Coverage));");
        } else if(Kind==StrikeEnergyMaterialKind) {
            Effect->Code=TEXT("return VSSiegeStrikeEnergy(UV,State,float4(Tint,Coverage));");
        } else {
            Effect->Code=Kind==StrikeReticleMaterialKind?TEXT("return VSSiegeStrikeArea(UV,State,float4(Tint,Coverage));"):
                TEXT("return VSSiegeStrikeCloud(UV,State,float4(Tint,Coverage));");
        }
        auto* RGB=Expr<UMaterialExpressionComponentMask>(M);
        RGB->R=RGB->G=RGB->B=true;RGB->Input.Connect(0,Effect);
        auto* Alpha=Expr<UMaterialExpressionComponentMask>(M);
        Alpha->A=true;Alpha->Input.Connect(0,Effect);
        M->GetEditorOnlyData()->EmissiveColor.Connect(0,RGB);
        M->GetEditorOnlyData()->Opacity.Connect(0,Alpha);
        return SaveMaterial();
    }
    if (Kind == WoodlandLeafMaterialKind) {
        BuildWoodlandMaterial(M);
        return SaveMaterial();
    }
    if(Kind==TowerMaterialKind || Kind==BlueTowerMaterialKind) {
        M->SetShadingModel(MSM_DefaultLit);
        auto Texture=[&](const TCHAR* Parameter, const TCHAR* DefaultTexture) {
            auto* Sample=Expr<UMaterialExpressionTextureSampleParameter2D>(M);
            Sample->ParameterName=Parameter;
            Sample->Texture=LoadObject<UTexture2D>(nullptr,DefaultTexture);
            Sample->AutoSetSampleType();
            return Sample;
        };
        auto Shade=[&](const TCHAR* Code, const TArray<TPair<FName, UMaterialExpression*>>& Inputs) {
            auto* Expression=Expr<UMaterialExpressionCustom>(M);
            Expression->Code=Code;
            Expression->OutputType=CMOT_Float3;
            for(const auto& Pair:Inputs) {
                auto& Input=Expression->Inputs.AddDefaulted_GetRef();
                Input.InputName=Pair.Key;
                Input.Input.Connect(0,Pair.Value);
            }
            return Expression;
        };
        auto* Color=Texture(TEXT("Color"),TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
        auto* Masks=Texture(TEXT("Masks"),TEXT("/Engine/EngineMaterials/T_Default_Material_Grid_M.T_Default_Material_Grid_M"));
        auto* Tint=Expr<UMaterialExpressionVectorParameter>(M);
        Tint->ParameterName=TEXT("AccentTint");
        Tint->DefaultValue=FLinearColor::White;
        auto* Strength=Expr<UMaterialExpressionScalarParameter>(M);
        Strength->ParameterName=TEXT("AccentStrength");
        Strength->DefaultValue=.4f;
        auto* Data=M->GetEditorOnlyData();
        if(Kind==BlueTowerMaterialKind) {
            auto* ArmorScale=Expr<UMaterialExpressionVectorParameter>(M);
            ArmorScale->ParameterName=TEXT("ArmorScale");
            ArmorScale->DefaultValue=FLinearColor::White;
            Data->BaseColor.Connect(0,Shade(TEXT(
                "float3 Armor = saturate(Color.rgb * ArmorScale.rgb);\n"
                "return lerp(Armor, Tint.rgb * max(Color.r, .12), Masks.b);"),
                {{TEXT("Color"),Color},{TEXT("ArmorScale"),ArmorScale},{TEXT("Tint"),Tint},{TEXT("Masks"),Masks}}));
        } else {
            auto* ArmorGain=Expr<UMaterialExpressionScalarParameter>(M);
            ArmorGain->ParameterName=TEXT("ArmorGain");
            ArmorGain->DefaultValue=1.f;
            Data->BaseColor.Connect(0,Shade(TEXT(
                "float SourceValue = dot(Color.rgb, float3(.2126, .7152, .0722));\n"
                "float PaintValue = SourceValue * ArmorGain / (1 + SourceValue * (ArmorGain - 1));\n"
                "float3 Armor = saturate(Color.rgb + (PaintValue - SourceValue));\n"
                "return lerp(Armor, Tint.rgb * max(Color.r, .12), Masks.b);"),
                {{TEXT("Color"),Color},{TEXT("ArmorGain"),ArmorGain},{TEXT("Tint"),Tint},{TEXT("Masks"),Masks}}));
        }
        Data->Metallic.Connect(1,Masks);
        Data->Roughness.Connect(2,Masks);
        Data->EmissiveColor.Connect(0,Shade(TEXT("return Tint.rgb * Strength * Masks.b;"),
            {{TEXT("Tint"),Tint},{TEXT("Strength"),Strength},{TEXT("Masks"),Masks}}));
        return SaveMaterial();
    }
    if (Kind == VehicleMotionArmorMaterialKind || Kind == KronexArmorMaterialKind)
    {
        const bool bKronex=Kind==KronexArmorMaterialKind;
        BuildVehicleArmorMaterial(M,bKronex);
        AddInstanceTemporalResponsiveness(M,bKronex ? SiegeVehicleRender::KronexMotionIndex : SiegeVehicleRender::ArmorMotionIndex);
        return SaveMaterial();
    }
    if (Kind == HunterLensGlowMaterialKind) {
        M->SetShadingModel(MSM_Unlit);
        M->BlendMode=BLEND_Additive;
        M->TranslucencyPass=MTP_AfterMotionBlur;
        M->TwoSided=true;
        M->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes,true);
        auto* Glow=Expr<UMaterialExpressionCustom>(M);
        Glow->OutputType=CMOT_Float3;
        auto& UV=Glow->Inputs.AddDefaulted_GetRef();
        UV.InputName=TEXT("UV");
        UV.Input.Connect(0,Expr<UMaterialExpressionTextureCoordinate>(M));
        Glow->Code=TEXT(
            "float radius = length(UV * 2 - 1);\n"
            "float core = 2.4 * (1 - smoothstep(.08, .38, radius));\n"
            "float halo = .22 * (1 - smoothstep(0, 1, radius));\n"
            "return float3(.86, .90, .39) * (core + halo);");
        M->GetEditorOnlyData()->EmissiveColor.Connect(0,Glow);
        return SaveMaterial();
    }
    if (Kind == HunterDetailMaterialKind) {
        M->MaterialDomain=MD_PostProcess;
        M->BlendableLocation=BL_SceneColorAfterTonemapping;
        auto* Detail=Expr<UMaterialExpressionCustom>(M);
        Detail->OutputType=CMOT_Float3;
        Detail->IncludeFilePaths.Add(TEXT("/VerdantSiege/HunterDetail.ush"));
        for(const auto& Entry : {TPair<FName,ESceneTextureId>(TEXT("Color"),PPI_PostProcessInput0),
                                 {TEXT("Stencil"),PPI_CustomStencil},{TEXT("TankDepth"),PPI_CustomDepth},
                                 {TEXT("SceneDepth"),PPI_SceneDepth}}) {
            auto* Texture=Expr<UMaterialExpressionSceneTexture>(M);
            Texture->SceneTextureId=Entry.Value;
            auto& Input=Detail->Inputs.AddDefaulted_GetRef();
            Input.InputName=Entry.Key;
            Input.Input.Connect(0,Texture);
        }
        Detail->Code=TEXT("return VSHunterDetail(Parameters, Color.rgb, Stencil.r, TankDepth.r, SceneDepth.r);");
        M->GetEditorOnlyData()->EmissiveColor.Connect(0,Detail);
        return SaveMaterial();
    }
    if (Kind == 21)
    {
        M->SetShadingModel(MSM_Unlit);
        M->BlendMode = BLEND_Translucent;
        M->TwoSided = true;
        BuildRainMaterial(M);
        return SaveMaterial();
    }
    if (Kind == 22)
    {
        BuildPuddleMaterial(M);
        return SaveMaterial();
    }
    if (Kind >= CopterTrailMaterialKind && Kind <= TankTracksMaterialKind) {
        BuildVehicleTrailMaterial(M, Kind);
        return SaveMaterial();
    }
    if (Kind == FlamethrowerMaterialKind) {
        M->SetShadingModel(MSM_Unlit);
        M->BlendMode = BLEND_Translucent;
        M->TwoSided = true;
        M->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
        auto* Noise = Expr<UMaterialExpressionTextureObjectParameter>(M);
        Noise->ParameterName = TEXT("Noise");
        Noise->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
        auto InstanceData = [&](int32 Index) {
            auto* Data = Expr<UMaterialExpressionPerInstanceCustomData>(M);
            Data->DataIndex = Index;
            auto* Value = Expr<UMaterialExpressionVertexInterpolator>(M);
            Value->Input.Connect(0, Data);
            return Value;
        };
        auto* Flame = Expr<UMaterialExpressionCustom>(M);
        Flame->OutputType = CMOT_Float4;
        Flame->IncludeFilePaths.Add(TEXT("/VerdantSiege/Flamethrower.ush"));
        Flame->Code = TEXT("return VSFlamePuff(Noise, NoiseSampler, UV, SeedAndAge, Coverage);");
        for (const auto& Input : {TPair<FName, UMaterialExpression*>(TEXT("Noise"), Noise),
            {TEXT("UV"), Expr<UMaterialExpressionTextureCoordinate>(M)}, {TEXT("SeedAndAge"), InstanceData(0)},
            {TEXT("Coverage"), InstanceData(1)}}) {
            auto& Slot = Flame->Inputs.AddDefaulted_GetRef();
            Slot.InputName = Input.Key;
            Slot.Input.Connect(0, Input.Value);
        }
        auto* Color = Expr<UMaterialExpressionComponentMask>(M);
        Color->Input.Connect(0, Flame);
        Color->R = Color->G = Color->B = true;
        Color->A = false;
        auto* Alpha = Expr<UMaterialExpressionComponentMask>(M);
        Alpha->Input.Connect(0, Flame);
        Alpha->R = Alpha->G = Alpha->B = false;
        Alpha->A = true;
        auto* SoftIntersection = Expr<UMaterialExpressionDepthFade>(M);
        SoftIntersection->InOpacity.Connect(0, Alpha);
        SoftIntersection->FadeDistanceDefault = 32.f;
        M->GetEditorOnlyData()->EmissiveColor.Connect(0, Color);
        M->GetEditorOnlyData()->Opacity.Connect(0, SoftIntersection);
        return SaveMaterial();
    }
    if (Kind == 26) {
        M->SetShadingModel(MSM_Unlit);
        M->BlendMode=BLEND_Translucent;
        M->TwoSided=true;
        M->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes,true);
        auto* Atlas=Expr<UMaterialExpressionTextureObject>(M);
        Atlas->Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Game/Materials/T_TankBurnAtlas.T_TankBurnAtlas"));
        check(Atlas->Texture);
        Atlas->SamplerType=SAMPLERTYPE_LinearColor;
        auto* Layer=Expr<UMaterialExpressionScalarParameter>(M);
        Layer->ParameterName=TEXT("SmokeLayer");
        auto InstanceData=[&](int32 Index) {
            auto* Data=Expr<UMaterialExpressionPerInstanceCustomData>(M);
            Data->DataIndex=Index;
            auto* Value=Expr<UMaterialExpressionVertexInterpolator>(M);
            Value->Input.Expression=Data;
            return Value;
        };
        auto* Sample=Expr<UMaterialExpressionCustom>(M);
        Sample->OutputType=CMOT_Float4;
        const TPair<FName,UMaterialExpression*> Inputs[]={
            {TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(M)}, {TEXT("Atlas"),Atlas},
            {TEXT("Frame"),InstanceData(0)}, {TEXT("Coverage"),InstanceData(1)}, {TEXT("SmokeLayer"),Layer}
        };
        for (const auto& Input : Inputs) {
            auto& Slot=Sample->Inputs.AddDefaulted_GetRef();
            Slot.InputName=Input.Key;
            Slot.Input.Expression=Input.Value;
        }
        Sample->Code=TEXT(
            "float first = floor(Frame);\n"
            "float next = fmod(first + 1, 64);\n"
            "float2 uv = (UV * 248 + 4) / 2048;\n"
            "float2 dx = ddx(uv), dy = ddy(uv);\n"
            "float2 tileA = float2(fmod(first, 8), floor(first / 8)) / 8;\n"
            "float2 tileB = float2(fmod(next, 8), floor(next / 8)) / 8;\n"
            "float4 a = Texture2DSampleGrad(Atlas, AtlasSampler, tileA + uv, dx, dy);\n"
            "float4 b = Texture2DSampleGrad(Atlas, AtlasSampler, tileB + uv, dx, dy);\n"
            "float4 texel = lerp(a, b, frac(Frame));\n"
            "if (SmokeLayer > .5) {\n"
            "    float density = texel.a * (1.85 - .85 * texel.a);\n"
            "    return float4(lerp(float3(.012,.012,.013), float3(.084,.079,.075), texel.b), density * Coverage);\n"
            "}\n"
            "float hot = saturate(texel.r);\n"
            "float3 red = lerp(float3(.22,.011,.002), float3(2.1,.38,.015), saturate(hot * 1.65));\n"
            "float3 flame = lerp(red, float3(4.6,2.1,.27), smoothstep(.49,1,hot));\n"
            "return float4(flame, saturate(texel.g * 1.25) * Coverage);\n");
        auto* Color=Expr<UMaterialExpressionComponentMask>(M);
        Color->Input.Expression=Sample;
        Color->R=Color->G=Color->B=true;
        Color->A=false;
        M->GetEditorOnlyData()->EmissiveColor.Expression=Color;
        auto* Alpha=Expr<UMaterialExpressionComponentMask>(M);
        Alpha->Input.Expression=Sample;
        Alpha->R=Alpha->G=Alpha->B=false;
        Alpha->A=true;
        M->GetEditorOnlyData()->Opacity.Expression=Alpha;
        return SaveMaterial();
    }
    const bool bTechFrontModel=Kind==15 || Kind==HunterWreckMaterialKind;
    const bool bMeadowCover=Kind==10||Kind==MeadowGrassMaterialKind;
    M->SetShadingModel(Kind==4||bMeadowCover||Kind==13?MSM_TwoSidedFoliage:Kind==0||Kind==8||Kind==9||Kind==12||Kind==14||bTechFrontModel?MSM_DefaultLit:MSM_Unlit); M->TwoSided=Kind!=14;
    M->BlendMode=Kind==7||Kind==11||Kind==16||Kind==20?BLEND_Translucent:Kind==5?BLEND_Additive:Kind==2||Kind==0||Kind==4||Kind==8||Kind==9||Kind==10||Kind==12||Kind==14||Kind==15||Kind==19?BLEND_Opaque:BLEND_Masked;M->OpacityMaskClipValue=.25f;
    if (Kind == HellcoreWaveMaterialKind) M->BlendMode = BLEND_AlphaComposite;
    if(Kind==MuzzleMaterialKind) M->BlendMode=BLEND_AlphaComposite;
    if(Kind==13) M->OpacityMaskClipValue=.45f;
    if(Kind==11||Kind==20)M->TwoSided=false;
    M->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes,true);
    auto* C=Expr<UMaterialExpressionCustom>(M);C->OutputType=CMOT_Float4;C->Inputs.Reset();
    auto Add=[&](FName Name,UMaterialExpression* E) {FCustomInput I;I.InputName=Name;I.Input.Expression=E;C->Inputs.Add(I);};
    auto Tex=[&](const TCHAR* N){auto* E=Expr<UMaterialExpressionTextureObjectParameter>(M);E->ParameterName=N;E->Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));Add(N,E);};
    auto* W=Expr<UMaterialExpressionWorldPosition>(M);
    auto* VN=Expr<UMaterialExpressionVertexNormalWS>(M);auto* N=Expr<UMaterialExpressionVertexInterpolator>(M);N->Input.Expression=VN;
    if(Kind==0) {
        Tex(TEXT("Grass"));Tex(TEXT("Rock"));Tex(TEXT("Dirt"));Tex(TEXT("Leafy"));Tex(TEXT("Dry"));Tex(TEXT("GrassStones"));Tex(TEXT("ForestRock"));Add(TEXT("W"),W);Add(TEXT("N"),N);
        auto* Canopy=Expr<UMaterialExpressionTextureObjectParameter>(M);Canopy->ParameterName=TEXT("CanopyMask");
        Canopy->Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
        auto* CanopyHeights=Expr<UMaterialExpressionTextureObjectParameter>(M);CanopyHeights->ParameterName=TEXT("CanopyHeights");
        CanopyHeights->Texture=Canopy->Texture;
        auto* CanopyLeaves=Expr<UMaterialExpressionTextureObjectParameter>(M);CanopyLeaves->ParameterName=TEXT("CanopyLeaves");
        CanopyLeaves->Texture=Canopy->Texture;
        auto* View=Expr<UMaterialExpressionCameraVectorWS>(M);
        Add(TEXT("Canopy"),Canopy);Add(TEXT("Heights"),CanopyHeights);Add(TEXT("Foliage"),CanopyLeaves);Add(TEXT("Eye"),View);
        auto* R=Expr<UMaterialExpressionScalarParameter>(M);R->ParameterName=TEXT("RockOnly");Add(TEXT("RockOnly"),R);
        auto* Cover=Expr<UMaterialExpressionVertexColor>(M);Add(TEXT("Cover"),Cover);
        auto* DuneField=Expr<UMaterialExpressionTextureObjectParameter>(M);
        DuneField->ParameterName=TEXT("DuneField");
        DuneField->Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
        auto* Bedrock=Expr<UMaterialExpressionTextureObjectParameter>(M);Bedrock->ParameterName=TEXT("BedrockControl");Bedrock->Texture=DuneField->Texture;
        auto AddSand=[&](UMaterialExpressionCustom* Target, bool WithDunes) {
            FCustomInput RockInput;RockInput.InputName=TEXT("Bedrock");RockInput.Input.Expression=Bedrock;Target->Inputs.Add(RockInput);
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
        C->IncludeFilePaths.Add(TEXT("/VerdantSiege/MeadowCanopy.ush"));
        C->Code=TEXT("VSSurface f;float rock=f.sandBedrock(Bedrock,BedrockSampler,W,RockOnly);float3 wave=f.sandWaveField(Dunes,DunesSampler,W,N,Sand,RockOnly)*(1-rock);float4 base=f.color(Grass,Leafy,Dry,Dirt,Rock,GrassSampler,W,N,RockOnly,Cover,Sand,wave.z,rock);float stones=f.grassStonesWeight(Canopy,CanopySampler,W,N,RockOnly,Sand);if(stones>.001)base.rgb=lerp(base.rgb,f.grassStonesColor(GrassStones,GrassStonesSampler,W,base.rgb),stones);float2 canopy=MeadowMaskCoverage(Canopy,CanopySampler,W);float weight=canopy.x*(1-smoothstep(.12,.38,Sand))*(1-f.road(W))*(1-saturate(f.rock(W,N,RockOnly,f.cliffSection(W))));if(weight>.001)base.rgb=lerp(base.rgb,LowGrassProjectColor(base.rgb,ShrubCanopyColor(Foliage,FoliageSampler,Heights,HeightsSampler,W,Eye,canopy.y),1),weight*.96);return base;");
        C->Code.ReplaceInline(TEXT("return base;"),TEXT("base.rgb=f.forestColor(ForestRock,ForestRockSampler,W,N,Sand,base.rgb);return base;"));
        auto* Micro=Expr<UMaterialExpressionCustom>(M);Micro->Inputs.Reset();Micro->OutputType=CMOT_Float3;
        auto MI=[&](FName Name,UMaterialExpression* E){FCustomInput I;I.InputName=Name;I.Input.Expression=E;Micro->Inputs.Add(I);};
        auto* ForestNormal=Expr<UMaterialExpressionTextureObjectParameter>(M);ForestNormal->ParameterName=TEXT("ForestRockNormal");ForestNormal->Texture=Canopy->Texture;MI(TEXT("ForestRockNormal"),ForestNormal);
        for(const TCHAR* NormalName:{TEXT("GrassNormal"),TEXT("RockNormal"),TEXT("DirtNormal"),TEXT("LeafyNormal"),TEXT("DryNormal")}){auto* TX=Expr<UMaterialExpressionTextureObjectParameter>(M);TX->ParameterName=NormalName;TX->Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));MI(NormalName,TX);}
        MI(TEXT("W"),W);MI(TEXT("N"),N);MI(TEXT("RockOnly"),R);MI(TEXT("Cover"),Cover);
        MI(TEXT("Canopy"),Canopy);MI(TEXT("Heights"),CanopyHeights);MI(TEXT("Eye"),View);
        AddSand(Micro,true);
        Micro->IncludeFilePaths.Add(TEXT("/VerdantSiege/Surface.ush"));
        Micro->IncludeFilePaths.Add(TEXT("/VerdantSiege/MeadowCanopy.ush"));
        Micro->Code=TEXT("VSSurface f;float rock=f.sandBedrock(Bedrock,BedrockSampler,W,RockOnly);float3 wave=f.sandWaveField(Dunes,DunesSampler,W,N,Sand,RockOnly)*(1-rock);float3 base=f.normal(GrassNormal,LeafyNormal,DryNormal,DirtNormal,RockNormal,GrassNormalSampler,W,N,RockOnly,Cover,Sand,wave.xy,rock);float2 canopy=MeadowMaskCoverage(Canopy,CanopySampler,W);float weight=canopy.x*(1-smoothstep(.12,.38,Sand))*(1-f.road(W))*(1-saturate(f.rock(W,N,RockOnly,f.cliffSection(W))));if(weight>.001)base=normalize(lerp(base,ShrubCanopyNormal(Heights,HeightsSampler,W,N,Eye,canopy.y),weight*.96));return base;");
        M->GetEditorOnlyData()->Normal.Expression=Micro;
        Micro->Code.ReplaceInline(TEXT("return base;"),TEXT("return f.forestNormal(ForestRockNormal,ForestRockNormalSampler,W,N,Sand,base);"));
        M->bTangentSpaceNormal=false;
        auto* Finish=Expr<UMaterialExpressionCustom>(M);Finish->OutputType=CMOT_Float2;Finish->Inputs.Reset();
        auto FI=[&](FName Name,UMaterialExpression* E){FCustomInput I;I.InputName=Name;I.Input.Expression=E;Finish->Inputs.Add(I);};
        auto* ForestARM=Expr<UMaterialExpressionTextureObjectParameter>(M);ForestARM->ParameterName=TEXT("ForestRockARM");ForestARM->Texture=Canopy->Texture;FI(TEXT("ForestRockARM"),ForestARM);
        for(const TCHAR* MapName:{TEXT("GrassARM"),TEXT("RockARM"),TEXT("DirtARM"),TEXT("LeafyARM"),TEXT("DryARM")}){auto* TX=Expr<UMaterialExpressionTextureObjectParameter>(M);TX->ParameterName=MapName;TX->Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));FI(MapName,TX);}
        FI(TEXT("W"),W);FI(TEXT("N"),N);FI(TEXT("RockOnly"),R);FI(TEXT("Cover"),Cover);FI(TEXT("Canopy"),Canopy);Finish->IncludeFilePaths.Add(TEXT("/VerdantSiege/Surface.ush"));
        Finish->IncludeFilePaths.Add(TEXT("/VerdantSiege/MeadowCanopy.ush"));
        AddSand(Finish,false);
        Finish->Code=TEXT("VSSurface f;float rock=f.sandBedrock(Bedrock,BedrockSampler,W,RockOnly);float2 base=f.finish(GrassARM,LeafyARM,DryARM,DirtARM,RockARM,GrassARMSampler,W,N,RockOnly,Cover,Sand,rock);float weight=MeadowMaskCoverage(Canopy,CanopySampler,W).x*(1-smoothstep(.12,.38,Sand))*(1-f.road(W))*(1-saturate(f.rock(W,N,RockOnly,f.cliffSection(W))));return lerp(base,float2(.89,.87),weight*.96);");
        Finish->Code.ReplaceInline(TEXT("return lerp(base,float2(.89,.87),weight*.96);"),TEXT("base=lerp(base,float2(.89,.87),weight*.96);return f.forestFinish(ForestRockARM,ForestRockARMSampler,W,N,Sand,base);"));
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
    } else if(Kind==12) {
        Tex(TEXT("Stone"));Tex(TEXT("StoneNormal"));Add(TEXT("W"),W);Add(TEXT("N"),N);
        C->IncludeFilePaths.Add(TEXT("/VerdantSiege/GroundCover.ush"));
        C->Code=TEXT("return ShadeMeadowStone(Stone,StoneSampler,W,N);");
        auto* StoneNormal=Expr<UMaterialExpressionCustom>(M);
        StoneNormal->OutputType=CMOT_Float3;StoneNormal->Inputs=C->Inputs;
        StoneNormal->IncludeFilePaths.Add(TEXT("/VerdantSiege/Surface.ush"));
        StoneNormal->Code=TEXT("VSSurface f;return normalize(lerp(normalize(N),f.triNormal(StoneNormal,StoneNormalSampler,W,normalize(N),95),.33));");
        M->GetEditorOnlyData()->Normal.Expression=StoneNormal;M->bTangentSpaceNormal=false;
    } else if(Kind==14) {
        Tex(TEXT("ScanColor"));Tex(TEXT("ScanNormal"));Tex(TEXT("ScanARM"));Tex(TEXT("SandColor"));
        Add(TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(M));
        auto* LocalHeight=Expr<UMaterialExpressionTextureCoordinate>(M);LocalHeight->CoordinateIndex=1;
        Add(TEXT("LocalHeight"),LocalHeight);Add(TEXT("W"),W);
        C->Code=TEXT("float3 rock=Texture2DSample(ScanColor,ScanColorSampler,UV).rgb;float3 sand=Texture2DSample(SandColor,SandColorSampler,W.xy/265).rgb*float3(.88,.87,.74);float dust=1-smoothstep(.48,.78,LocalHeight.x);return float4(lerp(rock,sand,.18+dust*.42),1);");
        auto* Normal=Expr<UMaterialExpressionCustom>(M);Normal->OutputType=CMOT_Float3;Normal->Inputs=C->Inputs;
        Normal->Code=TEXT("float3 n=Texture2DSample(ScanNormal,ScanNormalSampler,UV).rgb*2-1;return normalize(float3(n.x,-n.y,n.z));");
        M->GetEditorOnlyData()->Normal.Expression=Normal;M->bTangentSpaceNormal=true;
        for(int32 I=0;I<2;++I) {
            auto* Finish=Expr<UMaterialExpressionCustom>(M);Finish->OutputType=CMOT_Float1;Finish->Inputs=C->Inputs;
            Finish->Code=I?TEXT("return Texture2DSample(ScanARM,ScanARMSampler,UV).r;"):TEXT("return clamp(Texture2DSample(ScanARM,ScanARMSampler,UV).g,.66,.99);");
            if(I)M->GetEditorOnlyData()->AmbientOcclusion.Expression=Finish;else M->GetEditorOnlyData()->Roughness.Expression=Finish;
        }
    } else if(Kind==13) {
        Tex(TEXT("Relief"));Tex(TEXT("Mask"));
        Tex(TEXT("Grass"));Tex(TEXT("Leafy"));Tex(TEXT("Dry"));Tex(TEXT("Dirt"));Tex(TEXT("Rock"));Tex(TEXT("Dunes"));Tex(TEXT("Control"));
        auto* Root=Expr<UMaterialExpressionWorldPosition>(M);Root->WorldPositionShaderOffset=WPT_ExcludeAllShaderOffsets;
        auto* Crown=Expr<UMaterialExpressionVertexColor>(M);
        Add(TEXT("RootW"),Root);Add(TEXT("W"),W);Add(TEXT("Crown"),Crown);Add(TEXT("N"),N);
        C->IncludeFilePaths.Add(TEXT("/VerdantSiege/LowGrassVolume.ush"));
        C->IncludeFilePaths.Add(TEXT("/VerdantSiege/Surface.ush"));
        C->Code=TEXT("VSSurface f;float2 uv=(RootW.xy-float2(-2400,-3960))/float2(9600,7920);float4 control=Texture2DSampleLevel(Control,ControlSampler,uv,0);float3 wave=f.sandWaveField(Dunes,DunesSampler,RootW,N,control.a,0);float3 ground=f.color(Grass,Leafy,Dry,Dirt,Rock,GrassSampler,RootW,N,0,control,control.a,wave.z).rgb;return ShadeLowGrassVolume(Mask,MaskSampler,W,Crown,ground);");
        auto* Normal=Expr<UMaterialExpressionCustom>(M);Normal->OutputType=CMOT_Float3;Normal->Inputs=C->Inputs;
        Normal->IncludeFilePaths.Add(TEXT("/VerdantSiege/LowGrassVolume.ush"));
        Normal->Code=TEXT("return LowGrassVolumeNormal(Relief,ReliefSampler,RootW,N,Crown);");
        M->GetEditorOnlyData()->Normal.Expression=Normal;M->bTangentSpaceNormal=false;
        auto* Wind=Expr<UMaterialExpressionCustom>(M);Wind->OutputType=CMOT_Float3;
        auto WI=[&](FName Name,UMaterialExpression* E){FCustomInput I;I.InputName=Name;I.Input.Expression=E;Wind->Inputs.Add(I);};
        WI(TEXT("RootW"),Root);WI(TEXT("Crown"),Crown);WI(TEXT("Up"),VN);WI(TEXT("T"),Expr<UMaterialExpressionTime>(M));
        for(const auto& Input:C->Inputs) if(Input.InputName==TEXT("Mask")) Wind->Inputs.Add(Input);
        Wind->IncludeFilePaths.Add(TEXT("/VerdantSiege/LowGrassVolume.ush"));
        Wind->Code=TEXT("return LowGrassVolumeWind(Mask,MaskSampler,RootW,Up,Crown.r,T);");
        M->GetEditorOnlyData()->WorldPositionOffset.Expression=Wind;M->MaxWorldPositionOffsetDisplacement=16.f;
    } else if(bMeadowCover) {
        auto* Vertex=Expr<UMaterialExpressionVertexColor>(M);
        Tex(TEXT("Leaves"));Add(TEXT("W"),W);Add(TEXT("Crown"),Vertex);Add(TEXT("N"),N);
        auto* Data=Expr<UMaterialExpressionPerInstanceCustomData>(M);
        Data->DataIndex=0;
        auto* Variation=Expr<UMaterialExpressionVertexInterpolator>(M);
        Variation->Input.Expression=Data;
        Add(TEXT("Variation"),Variation);
        auto* Shrub=Expr<UMaterialExpressionScalarParameter>(M);
        Shrub->ParameterName=TEXT("Shrub");
        Add(TEXT("Shrub"),Shrub);
        auto* Tree=Expr<UMaterialExpressionScalarParameter>(M);
        Tree->ParameterName=TEXT("Tree");Add(TEXT("Tree"),Tree);
        auto* SnowCoverage=Expr<UMaterialExpressionScalarParameter>(M);
        SnowCoverage->ParameterName=TEXT("SnowCoverage");Add(TEXT("SnowCoverage"),SnowCoverage);
        C->IncludeFilePaths.Add(TEXT("/VerdantSiege/GroundCover.ush"));
        C->Code=TEXT("return ShadeMeadowBiome(Leaves, LeavesSampler, W, Crown, Variation, Shrub, Tree, N, SnowCoverage);");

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
        auto* WindScale=Expr<UMaterialExpressionScalarParameter>(M);
        WindScale->ParameterName=TEXT("WindScale");WindScale->DefaultValue=1.f;
        WindInput(TEXT("Scale"),WindScale);
        Wind->IncludeFilePaths.Add(TEXT("/VerdantSiege/GroundCover.ush"));
        Wind->Code=TEXT("return GroundCoverWind(W, H, T)*Scale;");
        M->GetEditorOnlyData()->WorldPositionOffset.Expression=Wind;
        M->MaxWorldPositionOffsetDisplacement=12.f;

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
        Tex(TEXT("Concrete"));Tex(TEXT("ConcreteNormal"));Tex(TEXT("ConcreteARM"));
        Add(TEXT("W"),W);Add(TEXT("N"),N);Add(TEXT("Surface"),Expr<UMaterialExpressionVertexColor>(M));
        C->IncludeFilePaths.Add(TEXT("/VerdantSiege/ConcretePlatform.ush"));
        auto* Normal=Expr<UMaterialExpressionCustom>(M);Normal->OutputType=CMOT_Float3;Normal->Inputs=C->Inputs;
        Normal->IncludeFilePaths=C->IncludeFilePaths;
        Normal->Code=TEXT("VSConcretePlatform f;return f.normal(ConcreteNormal,ConcreteNormalSampler,W,normalize(N),Surface.r);");
        M->GetEditorOnlyData()->Normal.Expression=Normal;M->bTangentSpaceNormal=false;
        auto* Finish=Expr<UMaterialExpressionCustom>(M);Finish->OutputType=CMOT_Float2;Finish->Inputs=C->Inputs;
        Finish->IncludeFilePaths=C->IncludeFilePaths;
        Finish->Code=TEXT("VSConcretePlatform f;return f.finish(ConcreteARM,ConcreteARMSampler,W,normalize(N),Surface.r);");
        Tex(TEXT("ConcreteTop"));
        C->Code=TEXT("VSConcretePlatform f;float3 top=Texture2DSample(ConcreteTop,ConcreteTopSampler,W.xy/162).rgb;return f.color(Concrete,ConcreteSampler,W,normalize(N),Surface.r,top);");
        for(int32 I=0;I<2;++I) {
            auto* Mask=Expr<UMaterialExpressionComponentMask>(M);Mask->Input.Expression=Finish;
            Mask->R=I==0;Mask->G=I==1;Mask->B=Mask->A=false;
            if(I==0)M->GetEditorOnlyData()->Roughness.Expression=Mask;
            else M->GetEditorOnlyData()->AmbientOcclusion.Expression=Mask;
        }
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
        // Keep the input layout of the serialized shared weapon material.
        for(const TCHAR* T:{TEXT("Guardian"),TEXT("Giant"),TEXT("Fortress"),TEXT("Commander"),TEXT("Glow"),TEXT("Hellcore")})Tex(T);
        Add(TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(M));Add(TEXT("T"),Expr<UMaterialExpressionTime>(M));
        const TCHAR* Inputs[]={TEXT("Kind"),TEXT("Age")};
        for(int32 I=0;I<UE_ARRAY_COUNT(Inputs);++I){auto* Data=Expr<UMaterialExpressionPerInstanceCustomData>(M);Data->DataIndex=I;auto* VI=Expr<UMaterialExpressionVertexInterpolator>(M);VI->Input.Expression=Data;Add(Inputs[I],VI);}
        C->IncludeFilePaths.Add(TEXT("/VerdantSiege/TechFrontWeapons.ush"));
        C->Code=TEXT("FTechFrontWeapons f;return f.color(Guardian,GuardianSampler,Giant,GiantSampler,Fortress,FortressSampler,Commander,CommanderSampler,Glow,GlowSampler,Hellcore,HellcoreSampler,UV,Kind,Age,T);");
    } else if (Kind == MuzzleMaterialKind) {
        Tex(TEXT("Flash"));Tex(TEXT("Smoke"));Tex(TEXT("Artillery"));
        Add(TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(M));
        const TCHAR* Inputs[]={TEXT("Style"),TEXT("Age"),TEXT("Frame")};
        for(int32 Index=0;Index<UE_ARRAY_COUNT(Inputs);++Index) {
            auto* Data=Expr<UMaterialExpressionPerInstanceCustomData>(M);
            Data->DataIndex=Index;
            auto* Interpolator=Expr<UMaterialExpressionVertexInterpolator>(M);
            Interpolator->Input.Expression=Data;
            Add(Inputs[Index],Interpolator);
        }
        C->IncludeFilePaths.Add(TEXT("/VerdantSiege/TechFrontMuzzle.ush"));
        C->Code=TEXT("return ShadeTechFrontMuzzle(Flash,FlashSampler,Smoke,SmokeSampler,Artillery,ArtillerySampler,UV,Style,Age,Frame);");
    } else if (Kind == HellcoreWaveMaterialKind) {
        Tex(TEXT("Ring"));
        const TCHAR* Channels[] = {TEXT("Offset"), TEXT("Settings"), TEXT("FrontAndSeed")};
        for (int32 Index = 0; Index < UE_ARRAY_COUNT(Channels); ++Index) {
            auto* UV = Expr<UMaterialExpressionTextureCoordinate>(M);
            UV->CoordinateIndex = Index;
            Add(Channels[Index], UV);
        }
        C->IncludeFilePaths.Add(TEXT("/VerdantSiege/ArtilleryPressureWave.ush"));
        C->Code = TEXT("FArtilleryPressureWave Wave;return Wave.Hellcore(Ring,RingSampler,Offset,Settings.x,FrontAndSeed);");
    } else if(bTechFrontModel) {
        Tex(TEXT("Color"));Tex(TEXT("Surface"));Tex(TEXT("NormalMap"));Add(TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(M));
        auto* Team=Expr<UMaterialExpressionVectorParameter>(M);Team->ParameterName=TEXT("Team");Team->DefaultValue=FLinearColor(.8f,.14f,.025f);Add(TEXT("Team"),Team);
        C->Code=TEXT("float4 c=Texture2DSample(Color,ColorSampler,UV);return float4(lerp(c.rgb,c.rgb*Team.rgb*1.65,c.a),1);");
        auto Output=[&](const TCHAR* Code,ECustomMaterialOutputType Type){auto* E=Expr<UMaterialExpressionCustom>(M);E->Inputs=C->Inputs;E->OutputType=Type;E->Code=Code;return E;};
        M->GetEditorOnlyData()->EmissiveColor.Expression=Output(TEXT("float3 c=Texture2DSample(Color,ColorSampler,UV).rgb;float glow=Texture2DSample(Surface,SurfaceSampler,UV).r;return c*glow*9;"),CMOT_Float3);
        M->GetEditorOnlyData()->Normal.Expression=Output(TEXT("return normalize(Texture2DSample(NormalMap,NormalMapSampler,UV).xyz*2-1);"),CMOT_Float3);
        M->GetEditorOnlyData()->Roughness.Expression=Output(TEXT("return lerp(.85,.28,Texture2DSample(Surface,SurfaceSampler,UV).g);"),CMOT_Float1);
        M->GetEditorOnlyData()->Metallic.Expression=Output(TEXT("return Texture2DSample(Surface,SurfaceSampler,UV).g*.65;"),CMOT_Float1);
    } else if(Kind==16) {
        Tex(TEXT("Smoke"));Add(TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(M));
        for(int32 I=0;I<2;++I){auto* D=Expr<UMaterialExpressionPerInstanceCustomData>(M);D->DataIndex=I;auto* V=Expr<UMaterialExpressionVertexInterpolator>(M);V->Input.Expression=D;Add(I==0?TEXT("Style"):TEXT("Age"),V);}
        C->IncludeFilePaths.Add(TEXT("/VerdantSiege/TechFrontSmoke.ush"));
        C->Code=TEXT("return VSTechFrontSmoke(Smoke,SmokeSampler,UV,Style,Age);");
    } else if(Kind==20) {
        Tex(TEXT("Smoke"));Add(TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(M));
        const TCHAR* WakeInputs[]={TEXT("AgeAndTaper"),TEXT("AxisXY"),TEXT("AxisZAndRadius")};
        for(int32 I=0;I<UE_ARRAY_COUNT(WakeInputs);++I) {
            auto* Channel=Expr<UMaterialExpressionTextureCoordinate>(M);Channel->CoordinateIndex=I+1;Add(WakeInputs[I],Channel);
        }
        Add(TEXT("Normal"),N);
        Add(TEXT("View"),Expr<UMaterialExpressionCameraVectorWS>(M));
        C->IncludeFilePaths.Add(TEXT("/VerdantSiege/EDFMissileWake.ush"));
        C->Code=TEXT("FEDFMissileWake Wake;return Wake.color(Smoke,SmokeSampler,UV,AgeAndTaper,float3(AxisXY,AxisZAndRadius.x),AxisZAndRadius.y,Normal,View);");
    } else if(Kind==19) {
        Add(TEXT("N"),Expr<UMaterialExpressionPixelNormalWS>(M));Add(TEXT("View"),Expr<UMaterialExpressionCameraVectorWS>(M));
        auto* D=Expr<UMaterialExpressionPerInstanceCustomData>(M);auto* V=Expr<UMaterialExpressionVertexInterpolator>(M);V->Input.Expression=D;Add(TEXT("Energy"),V);
        // Filmic highlights desaturated the old 12x cream emission to white.
        // Keep a yellow core through the final tone mapper, with an amber rim.
        C->Code=TEXT("float hot=pow(saturate(abs(dot(normalize(N),normalize(View)))),.55);return float4(lerp(float3(1,.38,.008)*1.3,float3(1,.76,.018)*3.2,hot)*Energy,1);");
    } else if(Kind==1 || Kind==CorpseMaterialKind) {
        Tex(TEXT("Atlas"));Add(TEXT("UV"),Expr<UMaterialExpressionTextureCoordinate>(M));Add(TEXT("T"),Expr<UMaterialExpressionTime>(M));
        if(Kind==1) {
            // Walking changes the sprite silhouette independently of the billboard's velocity.
            M->bHasPixelAnimation=true;
            AddInstanceTemporalResponsiveness(M,3);
            const TCHAR* Inputs[]={TEXT("Phase"),TEXT("Direction")};
            for(int32 I=0;I<UE_ARRAY_COUNT(Inputs);++I) {
                auto* Data=Expr<UMaterialExpressionPerInstanceCustomData>(M);Data->DataIndex=I;
                auto* Value=Expr<UMaterialExpressionVertexInterpolator>(M);Value->Input.Expression=Data;
                Add(Inputs[I],Value);
            }
            C->Code=TEXT("float row=round(Direction); float frames=row==0 ? 6 : 4;\n")
                TEXT("float column=floor(frac(T*1.5+Phase)*frames);\n")
                TEXT("float4 c=Texture2DSampleBias(Atlas,AtlasSampler,(UV+float2(column,row))/float2(6,8),-.35);\n")
                TEXT("return float4(c.rgb*1.05,c.a);");
        } else C->Code=TEXT("return Texture2DSample(Atlas,AtlasSampler,UV)*float4(.65,.65,.65,1);");
    } else if(Kind==11) {
        auto* Tint=Expr<UMaterialExpressionVectorParameter>(M);Tint->ParameterName=TEXT("Tint");Tint->DefaultValue=FLinearColor(.08f,1.f,.22f);Add(TEXT("Tint"),Tint);Add(TEXT("N"),N);
        C->Code=TEXT("float light=.6+.4*saturate(dot(N,normalize(float3(-.4,-.5,.9))));return float4(Tint.rgb*light,.46);");
    } else {
        auto* Tint=Expr<UMaterialExpressionVectorParameter>(M);Tint->ParameterName=TEXT("Tint");Tint->DefaultValue=FLinearColor(.5f,.5f,.5f);Add(TEXT("Tint"),Tint);Add(TEXT("N"),N);Add(TEXT("W"),W);
        C->Code=TEXT("float light=.42+.58*saturate(dot(N,normalize(float3(-.4,-.5,.9))));float grain=frac(sin(dot(floor(W.xy/4),float2(12.98,78.23)))*43758.54);return float4(Tint.rgb*light*(.94+.10*grain),1);");
    }
    auto* RGB=Expr<UMaterialExpressionComponentMask>(M);RGB->Input.Expression=C;RGB->R=RGB->G=RGB->B=true;RGB->A=false;
    if(Kind==0||Kind==4||Kind==8||Kind==9||bMeadowCover||Kind==12||Kind==13||Kind==14||bTechFrontModel){M->GetEditorOnlyData()->BaseColor.Expression=RGB;if(Kind!=0&&Kind!=8&&Kind!=9&&Kind!=14&&!bTechFrontModel){auto* Rough=Expr<UMaterialExpressionConstant>(M);Rough->R=.93f;M->GetEditorOnlyData()->Roughness.Expression=Rough;}if(Kind==4||bMeadowCover||Kind==13)M->GetEditorOnlyData()->SubsurfaceColor.Expression=RGB;}
    else M->GetEditorOnlyData()->EmissiveColor.Expression=RGB;
    if(bInfantry) ConfigureInfantryDamage(M,Kind==CorpseMaterialKind?1:2);
    if(Kind==5||Kind==7||Kind==11||Kind==16||Kind==20||Kind==HellcoreWaveMaterialKind||Kind==MuzzleMaterialKind){auto* A=Expr<UMaterialExpressionComponentMask>(M);A->Input.Expression=C;A->R=A->G=A->B=false;A->A=true;M->GetEditorOnlyData()->Opacity.Expression=A;}
    else if (Kind==HunterWreckMaterialKind) {
        M->GetEditorOnlyData()->OpacityMask.Connect(0,BuildInstanceFade(M));
    } else if (Kind==MeadowGrassMaterialKind) {
        M->DitheredLODTransition=true;
        M->OpacityMaskClipValue=.3333f;
        auto* Fade=Expr<UMaterialExpressionPerInstanceFadeAmount>(M);
        M->GetEditorOnlyData()->OpacityMask.Connect(0,BuildTemporalDither(M,Fade));
    } else if(Kind!=2&&Kind!=0&&Kind!=4&&Kind!=8&&Kind!=9&&Kind!=10&&Kind!=12&&Kind!=14) {
        auto* Alpha=Expr<UMaterialExpressionComponentMask>(M);
        Alpha->Input.Expression=C;
        Alpha->R=Alpha->G=Alpha->B=false;
        Alpha->A=true;
        if(Kind==CorpseMaterialKind)AddCorpseFade(M,Alpha);
        else M->GetEditorOnlyData()->OpacityMask.Connect(0,Alpha);
    }
    if (Kind == 0 || Kind == 8)
        AddSurfaceWetness(M, Kind == 0);
    return SaveMaterial();
}
#endif
}

void ASiegeGameMode::CreateTowerMaterials(UMaterialInterface* GrayParent, UMaterialInterface* BlueParent) {
    FString SourceText;
    TSharedPtr<FJsonObject> Source;
    if(!FFileHelper::LoadFileToString(SourceText,*(FPaths::ProjectContentDir()/TEXT("Art/TurretPack/Source.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(SourceText),Source) || !Source.IsValid())
        UE_LOG(LogTemp,Fatal,TEXT("Could not read the Turret Pack material data"));
    const auto ReadRGB=[](const FJsonObject& Object, const TCHAR* Field) {
        const auto& RGB=Object.GetArrayField(Field);
        if(RGB.Num()!=3) UE_LOG(LogTemp,Fatal,TEXT("Invalid Turret Pack material color: %s"),Field);
        return FLinearColor(RGB[0]->AsNumber(),RGB[1]->AsNumber(),RGB[2]->AsNumber());
    };
    const auto Luminance=[](FLinearColor Color) {return .2126f*Color.R+.7152f*Color.G+.0722f*Color.B;};
    const FLinearColor DisplayColor=ReadRGB(*Source,TEXT("armor_display_linear_rgb"));
    const float Display=Luminance(DisplayColor);
    const auto& Models=Source->GetObjectField(TEXT("models"));
    TeslaModelScale=Models->GetObjectField(TowerModelId(TeslaTower))->GetNumberField(TEXT("relative_model_scale"));
    TMap<FString, TPair<UTexture2D*,UTexture2D*>> Textures;
    const FLinearColor Accent[TowerTypes]={
        {.95f,.65f,.19f}, {1.f,.10f,.025f}, {.10f,.54f,1.f}, {.30f,1.f,.45f},
        {1.f,.055f,.025f}, {.12f,.66f,1.f}, {1.f,.34f,.065f}, {1.f,.58f,.045f}, {1.f,.31f,.10f}
    };
    for(int32 Kind=0; Kind<TowerTypes; ++Kind) {
        const FString Id=TowerModelId(Kind);
        const FLinearColor Encoded=ReadRGB(*Models->GetObjectField(Id),TEXT("armor_reference_srgb"));
        const FLinearColor ReferenceColor=FLinearColor::FromSRGBColor(FColor(uint8(Encoded.R),uint8(Encoded.G),uint8(Encoded.B)));
        const float Reference=Luminance(ReferenceColor);
        // Map the texture reference to the authored gray while preserving black, white and the original chroma.
        const float Gain=Display*(1-Reference)/(Reference*(1-Display));
        auto* Maps=Textures.Find(Id);
        if(!Maps) {
            const FString Path=FString(TEXT("TurretPack/"))+Id+TEXT("_");
            auto* Color=LoadArt(Path+TEXT("Color.png"),false,true,TF_Default);
            auto* Masks=LoadArt(Path+TEXT("Masks.png"),false,false,TF_Default);
            Resources.Add(Color);
            Resources.Add(Masks);
            Maps=&Textures.Add(Id,{Color,Masks});
        }
        auto Make=[&](FLinearColor Tint, int32 Level) {
            auto* Material=UMaterialInstanceDynamic::Create(Kind==3?BlueParent:GrayParent,this);
            Material->SetTextureParameterValue(TEXT("Color"),Maps->Key);
            Material->SetTextureParameterValue(TEXT("Masks"),Maps->Value);
            if(Kind==3) {
                Material->SetVectorParameterValue(TEXT("ArmorScale"),FLinearColor(
                    DisplayColor.R/ReferenceColor.R,DisplayColor.G/ReferenceColor.G,DisplayColor.B/ReferenceColor.B));
            } else Material->SetScalarParameterValue(TEXT("ArmorGain"),Gain);
            Material->SetVectorParameterValue(TEXT("AccentTint"),Tint);
            Material->SetScalarParameterValue(TEXT("AccentStrength"),.45f+.22f*Level);
            Resources.Add(Material);
            return Material;
        };
        if(Kind==FortressTower) {
            auto* BlueAccent=Make(Accent[Kind],0);
            VeteranFortressMaterial=Make(FLinearColor(.62f,.16f,1.f),0);
            for(auto*& Material:TowerMaterials[Kind])Material=BlueAccent;
            continue;
        }
        for(int32 Level=0; Level<MaxTowerLevel; ++Level) {
            TowerMaterials[Kind][Level]=Make(Accent[Kind],Level);
            if(Kind==TeslaTower) VeteranTowerMaterials[Level]=Make(FLinearColor(1.f,.19f,.012f),Level);
        }
    }
}

UMaterialInstanceDynamic* SnowVillage::MakeSurface(UObject* Outer,UMaterialInstanceDynamic* Ground,
    const TCHAR* Asset,float SnowLine,float SnowAmount) {
    const bool bTimber=FCString::Strcmp(Asset,TEXT("StoneHouse"))==0;
#if WITH_EDITOR
    auto* Parent=MakeMaterial(bTimber?TEXT("M_SnowVillageTimber"):TEXT("M_SnowVillageProps"),
        bTimber?SnowVillageTimberMaterialKind:SnowVillageMaterialKind);
#else
    auto* Parent=LoadObject<UMaterial>(nullptr,bTimber?TEXT("/Game/Materials/M_SnowVillageTimber.M_SnowVillageTimber"):
        TEXT("/Game/Materials/M_SnowVillageProps.M_SnowVillageProps"));
#endif
    auto* Material=UMaterialInstanceDynamic::Create(Parent,Outer);
    const FString Prefix=FString(TEXT("SnowVillage/"))+Asset;
    Material->SetTextureParameterValue(TEXT("Color"),LoadArt(Prefix+TEXT("Color.jpg"),false,true,TF_Default));
    Material->SetTextureParameterValue(TEXT("NormalMap"),LoadArt(Prefix+TEXT("Normal.jpg"),false,false,TF_Default));
    Material->SetTextureParameterValue(TEXT("ARM"),LoadArt(Prefix+TEXT("ARM.jpg"),false,false,TF_Default));
    Material->SetTextureParameterValue(TEXT("Snow"),Ground->K2_GetTextureParameterValue(TEXT("SnowColor")));
    Material->SetScalarParameterValue(TEXT("SnowLine"),SnowLine);
    Material->SetScalarParameterValue(TEXT("SnowAmount"),SnowAmount);
    return Material;
}

void ASiegeGameMode::CreateMaterials() {
    auto Get=[&](const TCHAR* Name,int32 Kind){
#if WITH_EDITOR
        return MakeMaterial(Name,Kind);
#else
        return LoadObject<UMaterial>(nullptr,*(FString(TEXT("/Game/Materials/"))+Name+TEXT(".")+Name));
#endif
    };
    auto* Ground=Get(TEXT("M_SurfaceTerrain_OrganicHighlands_R1"),0);auto* Sprite=Get(TEXT("M_InfantryRun_Directions_R3"),1);auto* Solid=Get(TEXT("M_StoneMetal"),2);auto* Dead=Get(TEXT("M_Corpse_R2"),CorpseMaterialKind);
    GroundCraterMaterial=Get(TEXT("M_GroundCrater"),GroundCraterMaterialKind);
    RainMaterial=UMaterialInstanceDynamic::Create(Get(TEXT("M_WeatherRain"),21),this);
    PuddleMaterial=UMaterialInstanceDynamic::Create(Get(TEXT("M_WeatherPuddleWater"),22),this);
    GroundMaterial=UMaterialInstanceDynamic::Create(Ground,this);Resources.Add(GroundMaterial);
    for(auto Set:{TPair<FString,FString>(TEXT("Grass"),TEXT("Grass")),TPair<FString,FString>(TEXT("Rock"),TEXT("Stone")),TPair<FString,FString>(TEXT("Dirt"),TEXT("Dirt")),TPair<FString,FString>(TEXT("Leafy"),TEXT("Leafy")),TPair<FString,FString>(TEXT("Dry"),TEXT("DryGrass")),TPair<FString,FString>(TEXT("ForestRock"),TEXT("ForestRock"))}) {
        const TextureFilter Filter=Set.Key==TEXT("Grass")||Set.Key==TEXT("Leafy") ? TF_Trilinear : TF_Default;
        for(const TCHAR* Channel:{TEXT("Color"),TEXT("Normal"),TEXT("ARM")}) {
            const bool Color=FCString::Strcmp(Channel,TEXT("Color"))==0;
            auto* T=LoadArt(TEXT("PBR/")+Set.Value+Channel+TEXT(".jpg"),true,Color,Filter);Resources.Add(T);
            GroundMaterial->SetTextureParameterValue(FName(*(Set.Key+(Color?TEXT(""):Channel))),T);
        }
    }
    auto* GrassStones=LoadArt(TEXT("PBR/GrassStonesColor.png"),true,true,TF_Default);Resources.Add(GrassStones);
    GroundMaterial->SetTextureParameterValue(TEXT("GrassStones"),GrassStones);
    auto* DuneField=LoadArt(TEXT("PBR/SandWaveField.png"),true,false,TF_Default);
    Resources.Add(DuneField);
    GroundMaterial->SetTextureParameterValue(TEXT("DuneField"),DuneField);
    UTexture* SandPebbleGround=GroundMaterial->K2_GetTextureParameterValue(TEXT("Dry"));
    auto MakeTint=[&](FLinearColor Color){auto* M=UMaterialInstanceDynamic::Create(Solid,this);M->SetVectorParameterValue(TEXT("Tint"),Color);Resources.Add(M);return M;};
    if(!IsDesertMission()) {
        RockMaterial=UMaterialInstanceDynamic::Create(Ground,this);
        RockMaterial->CopyInterpParameters(GroundMaterial);
        RockMaterial->SetScalarParameterValue(TEXT("RockOnly"),1);
        Resources.Add(RockMaterial);
    }
    if(IsRockyDesert()) {
        auto* Desert=UMaterialInstanceDynamic::Create(Get(TEXT("M_RockyDesert_R3"),RockyDesertDemoFinishMaterialKind),this);
        {
            for(const auto& [Parameter,Name]:{TPair<const TCHAR*,const TCHAR*>{TEXT("Sand"),TEXT("T_Sand_A_alb")},
                    {TEXT("Ripple"),TEXT("T_Sand_B_alb")},{TEXT("SandNormal"),TEXT("T_Sand_A_nm")},
                    {TEXT("RippleNormal"),TEXT("T_Sand_B_nm")},{TEXT("Cliff"),TEXT("T_Cliff_Surface_alb")},
                    {TEXT("CliffNormal"),TEXT("T_Cliff_Surface_nm")}}) {
                const FString Path=FString::Printf(TEXT("/Game/RockyDesert/Textures/%s.%s"),Name,Name);
                auto* Texture=LoadObject<UTexture2D>(nullptr,*Path);
                checkf(Texture,TEXT("Missing Rocky Desert texture %s"),*Path);
                Desert->SetTextureParameterValue(Parameter,Texture);
            }
        }
        auto* Mountain=UMaterialInstanceDynamic::Create(Get(TEXT("M_RockyDesertMountain"),RockyDesertMountainMaterialKind),this);
        {
            for(const auto& [Parameter,Source]:{TPair<const TCHAR*,const TCHAR*>{TEXT("Stone"),TEXT("Rock")},
                    {TEXT("StoneNormal"),TEXT("RockNormal")},{TEXT("StoneARM"),TEXT("RockARM")}})
                Mountain->SetTextureParameterValue(Parameter,GroundMaterial->K2_GetTextureParameterValue(Source));
        }
        {
            for(const auto& [Parameter,File]:{TPair<const TCHAR*,const TCHAR*>{TEXT("Deposit"),TEXT("PBR/RockyDesertDepositColor.jpg")},
                    {TEXT("DepositNormal"),TEXT("PBR/RockyDesertDepositNormal.jpg")},
                    {TEXT("DepositRoughness"),TEXT("PBR/RockyDesertDepositRoughness.jpg")}}) {
                auto* Texture=LoadArt(File,true,FCString::Strcmp(Parameter,TEXT("Deposit"))==0);
                Resources.Add(Texture);
                Desert->SetTextureParameterValue(Parameter,Texture);
            }
        }
        Mountain->SetTextureParameterValue(TEXT("Sand"),Desert->K2_GetTextureParameterValue(TEXT("Deposit")));
        Mountain->SetTextureParameterValue(TEXT("SandRoughness"),Desert->K2_GetTextureParameterValue(TEXT("DepositRoughness")));
        RockMaterial=Mountain;
        Resources.Add(Mountain);
        GroundMaterial=Desert;
        Resources.Add(Desert);
    } else if(IsPassMission()) {
        const bool bWinter=IsSnowMission();
        auto* Pass=bWinter?Get(TEXT("M_SnowPass"),SummerPassMaterialKind):
            IsOutpostMission()?Get(TEXT("M_OutpostPass"),SummerPassMaterialKind):Get(TEXT("M_SummerPass_R2"),SummerPassMaterialKind);
        auto* Summer=UMaterialInstanceDynamic::Create(Pass,this);
        Summer->SetScalarParameterValue(TEXT("HalfWidth"),SummerAsphaltHalfWidth);
        Summer->SetScalarParameterValue(TEXT("SnowCoverage"),bWinter?1.f:0.f);
        for(const TCHAR* Channel:{TEXT("Grass"),TEXT("Leafy"),TEXT("Dirt"),TEXT("GrassNormal"),TEXT("DirtNormal")})
            Summer->SetTextureParameterValue(Channel,GroundMaterial->K2_GetTextureParameterValue(Channel));
        Summer->SetTextureParameterValue(TEXT("Rock"),GroundMaterial->K2_GetTextureParameterValue(TEXT("ForestRock")));
        const TextureFilter RoadFilter=bWinter?TF_Default:TF_Trilinear;
        for(const auto& [Parameter,Scan]:{TPair<FString,FString>{TEXT("Paving"),TEXT("SummerTrack")},
                {TEXT("Worn"),TEXT("SummerWornAsphalt")}}) {
            for(const FString Channel:{FString(TEXT("Color")),FString(TEXT("Normal")),FString(TEXT("ARM"))}) {
                const bool Color=Channel==TEXT("Color");
                auto* Map=LoadArt(TEXT("PBR/")+Scan+Channel+TEXT(".jpg"),true,Color,RoadFilter);
                Resources.Add(Map);
                Summer->SetTextureParameterValue(FName(*(Color?Parameter:Parameter+Channel)),Map);
            }
        }
        if(bWinter) {
            for(const auto& [Parameter,Scan]:{TPair<FString,FString>{TEXT("Snow"),TEXT("WinterPowder")},
                    {TEXT("Packed"),TEXT("WinterPacked")},{TEXT("Wind"),TEXT("WinterWind")}}) {
                for(const FString Channel:{FString(TEXT("Color")),FString(TEXT("Normal")),FString(TEXT("ARM"))}) {
                    auto* Map=LoadArt(TEXT("PBR/")+Scan+Channel+TEXT(".jpg"),true,Channel==TEXT("Color"),TF_Default);
                    Resources.Add(Map);
                    Summer->SetTextureParameterValue(FName(*(Parameter+Channel)),Map);
                }
            }
        }
        GroundMaterial=Summer;
        Resources.Add(Summer);
    }
    StoneMaterial=MakeTint(FLinearColor(.29f,.32f,.27f));
    MetalMaterial=MakeTint(FLinearColor(.075f,.11f,.13f));
    ConcreteMaterial=UMaterialInstanceDynamic::Create(Get(TEXT("M_ConcretePlatform_Finish_R1"),8),this);Resources.Add(ConcreteMaterial);
    PlacementMaterial=UMaterialInstanceDynamic::Create(Get(TEXT("M_TowerPlacement_R1"),11),this);Resources.Add(PlacementMaterial);
    for(const TCHAR* Channel:{TEXT("Color"),TEXT("Normal"),TEXT("ARM")}) {
        const bool IsColor=FCString::Strcmp(Channel,TEXT("Color"))==0;
        auto* Map=LoadArt(FString(TEXT("Platforms/Concrete"))+Channel+TEXT(".jpg"),true,IsColor,TF_Default);
        Resources.Add(Map);
        ConcreteMaterial->SetTextureParameterValue(FName(*(FString(TEXT("Concrete"))+(IsColor?TEXT(""):Channel))),Map);
    }
    auto* ConcreteTop = LoadArt(TEXT("Platforms/ConcreteTopColor.jpg"), true, true, TF_Default);
    Resources.Add(ConcreteTop);
    ConcreteMaterial->SetTextureParameterValue(TEXT("ConcreteTop"), ConcreteTop);
    auto* PebbleMaterial=Get(TEXT("M_SandPebbles_R1"),14);
    for(int32 Variant=0;Variant<4;++Variant) {
        auto* Material=UMaterialInstanceDynamic::Create(PebbleMaterial,this);SandPebbleMaterials.Add(Material);
        Material->SetTextureParameterValue(TEXT("SandColor"),SandPebbleGround);
        for(const TCHAR* Channel:{TEXT("Color"),TEXT("Normal"),TEXT("ARM")}) {
            auto* Map=LoadArt(FString::Printf(TEXT("SandPebbles/Rock%d%s.jpg"),Variant,Channel),true,FCString::Strcmp(Channel,TEXT("Color"))==0,TF_Default);
            Resources.Add(Map);Material->SetTextureParameterValue(FName(*(FString(TEXT("Scan"))+Channel)),Map);
        }
    }
    auto* InfantryAtlas=LoadArt(TEXT("Units/InfantryRunDirections.png"),false,true,TF_Bilinear);
    auto* DamageMap=LoadArt(TEXT("Units/UnitDamage.png"),true,true,TF_Trilinear);
    Resources.Add(DamageMap);
    auto* InfantryMaterial=UMaterialInstanceDynamic::Create(Sprite,this);
    InfantryMaterial->SetTextureParameterValue(TEXT("Atlas"),InfantryAtlas);
    InfantryMaterial->SetTextureParameterValue(TEXT("DamageMap"),DamageMap);
    Crowd->SetMaterial(0,InfantryMaterial);
    Resources.Add(InfantryAtlas);
    Resources.Add(InfantryMaterial);
    auto* CorpseM=UMaterialInstanceDynamic::Create(Dead,this);Resources.Add(CorpseM);auto* CorpseT=LoadArt(TEXT("Units/InfantryDown.png"),false,true,TF_Bilinear);Resources.Add(CorpseT);CorpseM->SetTextureParameterValue(TEXT("Atlas"),CorpseT);
    CorpseM->SetTextureParameterValue(TEXT("DamageMap"),DamageMap);
    Corpses->SetMaterial(0,CorpseM);
    auto* FX=UMaterialInstanceDynamic::Create(Get(TEXT("M_TechFrontWeapons_R2"),5),this);Resources.Add(FX);
    for(auto Pair:{TPair<FName,FString>(TEXT("Guardian"),TEXT("GuardianTrail")),{TEXT("Giant"),TEXT("GiantBeam")},{TEXT("Fortress"),TEXT("FortressBeam")},{TEXT("Commander"),TEXT("CommanderBeam")},{TEXT("Glow"),TEXT("Glow")}}){auto* T=LoadArt(TEXT("TechFront/")+Pair.Value+TEXT(".png"),false,false,TF_Bilinear);Resources.Add(T);FX->SetTextureParameterValue(Pair.Key,T);}
    WeaponFX->SetMaterial(0,FX);
    auto* MuzzleMaterial=Get(TEXT("M_TechFrontMuzzle_R6"),MuzzleMaterialKind);
    auto* Muzzle=UMaterialInstanceDynamic::Create(MuzzleMaterial,this);
    Resources.Add(Muzzle);
    for(const auto& Pair:{TPair<FName,FString>(TEXT("Flash"),TEXT("MuzzleSide")),{TEXT("Smoke"),TEXT("MuzzleSmokeAxial")}}) {
        auto* Texture=LoadArt(TEXT("TechFront/")+Pair.Value+TEXT(".png"),false,false,TF_Bilinear);
        Resources.Add(Texture);
        Muzzle->SetTextureParameterValue(Pair.Key,Texture);
    }
    auto* ArtilleryFlash=LoadArt(TEXT("Effects/ArtilleryMuzzle60.png"),false,true,TF_Bilinear);
    Resources.Add(ArtilleryFlash);
    Muzzle->SetTextureParameterValue(TEXT("Artillery"),ArtilleryFlash);
    MuzzleFX->SetMaterial(0,Muzzle);
    auto BindLaserAtlas=[&](UInstancedStaticMeshComponent* Layer,const TCHAR* Path) {
        auto* Material=UMaterialInstanceDynamic::Create(MuzzleMaterial,this);
        auto* Atlas=LoadArt(Path,false,false,TF_Bilinear);
        Resources.Add(Material);
        Resources.Add(Atlas);
        Material->SetTextureParameterValue(TEXT("Artillery"),Atlas);
        Layer->SetMaterial(0,Material);
    };
    BindLaserAtlas(LaserMuzzleFX,TEXT("Effects/LaserMuzzle60.png"));
    BindLaserAtlas(LaserImpactFX,TEXT("Effects/LaserImpact30.png"));
    auto* HellcoreWave = UMaterialInstanceDynamic::Create(Get(TEXT("M_HellcoreShockwave_R2"),HellcoreWaveMaterialKind), this);
    auto* HellcoreRing = LoadArt(TEXT("TechFront/HellcoreShockwave.png"), false, false, TF_Trilinear);
    Resources.Add(HellcoreWave);Resources.Add(HellcoreRing);
    HellcoreWave->SetTextureParameterValue(TEXT("Ring"), HellcoreRing);
    ArtilleryWaveMesh->SetMaterial(0, HellcoreWave);
    ProjectileCores->SetMaterial(0,Get(TEXT("M_SolidProjectileCore_R3"),19));
    auto* Smoke=UMaterialInstanceDynamic::Create(Get(TEXT("M_TechFrontSmoke_R4"),16),this);Resources.Add(Smoke);
    auto* Wisps=LoadArt(TEXT("TechFront/SmokeWisps.png"),false,false,TF_Bilinear);Resources.Add(Wisps);Smoke->SetTextureParameterValue(TEXT("Smoke"),Wisps);CombatSmoke->SetMaterial(0,Smoke);
    auto* TankBurn=Get(TEXT("M_TankBurn"),26);
    auto* TankBurnSmokeMat=UMaterialInstanceDynamic::Create(TankBurn,this);
    TankBurnSmokeMat->SetScalarParameterValue(TEXT("SmokeLayer"),1.f);
    TankDamageFire->SetMaterial(0,TankBurn);
    InfantryBurnFire->SetMaterial(0,TankBurn);
    TankDamageSmoke->SetMaterial(0,TankBurnSmokeMat);
    FlamethrowerSmoke->SetMaterial(0,TankBurnSmokeMat);
    for (auto* Layer : {TankDamageFire.Get(), TankDamageSmoke.Get()}) {
        Layer->AddInstance(FTransform(FRotator::ZeroRotator,FVector(100000,100000,0),FVector(1)));
    }
    auto* Wake=UMaterialInstanceDynamic::Create(Get(TEXT("M_EDFMissileWake_R3"),20),this);Resources.Add(Wake);
    auto* WakeTexture=LoadArt(TEXT("Effects/AntiAirWakeDensity.png"),true,false,TF_Trilinear);Resources.Add(WakeTexture);
    Wake->SetTextureParameterValue(TEXT("Smoke"),WakeTexture);MissileWakeMesh->SetMaterial(0,Wake);
    auto* TrailNoise = LoadArt(TEXT("TechFront/VehicleTrailSmoke.png"), true, false, TF_Trilinear);
    auto* Flame = UMaterialInstanceDynamic::Create(Get(TEXT("M_Flamethrower"), FlamethrowerMaterialKind), this);
    Flame->SetTextureParameterValue(TEXT("Noise"), TrailNoise);
    FlamethrowerFire->SetMaterial(0, Flame);
    auto* Tread = LoadArt(TEXT("TechFront/HunterGroundTrack.png"), true, false, TF_Trilinear);
    Resources.Add(TrailNoise);
    Resources.Add(Tread);
    auto SetTrailMaterial = [&](UProceduralMeshComponent* Mesh, UMaterial* Base, UTexture2D* Pattern) {
        auto* Material = UMaterialInstanceDynamic::Create(Base, this);
        Resources.Add(Material);
        Material->SetTextureParameterValue(TEXT("Pattern"), Pattern);
        Mesh->SetMaterial(0, Material);
    };
    SetTrailMaterial(AirTrailMesh, Get(TEXT("M_CopterAirTrail"), 23), TrailNoise);
    SetTrailMaterial(TankDustMesh, Get(TEXT("M_TankTrackDust"), 24), TrailNoise);
    SetTrailMaterial(TankTrackMesh, Get(TEXT("M_TankTrackMarks"), 25), Tread);
    PrimeVehicleTrailMaterials();
    WeaponFX->AddInstance(FTransform(FRotator::ZeroRotator,FVector(100000,100000,0),FVector(1)));
    auto* VehicleArmor=Get(TEXT("M_HunterMotionArmor_R2"),VehicleMotionArmorMaterialKind);
    VehicleDetailMaterial=Get(TEXT("M_HunterDetail"),HunterDetailMaterialKind);
    TankLensGlows->SetMaterial(0,Get(TEXT("M_HunterLensGlow_R2"),HunterLensGlowMaterialKind));
    auto* Model=Get(TEXT("M_TechFrontModels_R1"),15);
    auto* DomeColor=LoadShieldDDS(TEXT("VirexShieldColor.dds"));
    auto* DomeSurface=LoadShieldDDS(TEXT("VirexShieldSurface.dds"));
    if(DomeColor&&DomeSurface) {
        auto* DomeMaterial=UMaterialInstanceDynamic::Create(Get(TEXT("M_VirexProtectiveField"),VirexShieldMaterialKind),this);
        DomeMaterial->SetTextureParameterValue(TEXT("ColorAtlas"),DomeColor);
        DomeMaterial->SetTextureParameterValue(TEXT("SurfaceAtlas"),DomeSurface);
        DomeMaterial->SetTextureParameterValue(TEXT("CellTile"),LoadArt(TEXT("TechFront/VirexShieldCells.png"),true,false,TF_Trilinear));
        ShieldDome->SetMaterial(0,DomeMaterial);
    }
    StrikeReticle->SetMaterial(0,Get(TEXT("M_StrikeReticle_R1"),StrikeReticleMaterialKind));
    StrikeVisuals->SetMaterial(0,Get(TEXT("M_StrikeEnergy_R2"),StrikeEnergyMaterialKind));
    StrikeVisuals->SetMaterial(1,Get(TEXT("M_StrikeCloud_R1"),StrikeCloudMaterialKind));
    StrikeVisuals->SetMaterial(2,StrikeReticle->GetMaterial(0));
    StrikeVisuals->SetMaterial(3,Get(TEXT("M_SunLightVolume_R1"),SunVolumeMaterialKind));
    StrikeVisuals->SetMaterial(4,Get(TEXT("M_SunBeamSmoke"),SunBeamSmokeMaterialKind));
    auto* BomberWake=UMaterialInstanceDynamic::Create(Get(TEXT("M_BomberWake"),BomberWakeMaterialKind),this);
    BomberWake->SetTextureParameterValue(TEXT("Pattern"),TrailNoise);
    StrikeVisuals->SetMaterial(SiegeStrike::BomberSmokeSection,BomberWake);
    auto* BomberFlame=UMaterialInstanceDynamic::Create(Get(TEXT("M_BomberFlame"),BomberFlameMaterialKind),this);
    auto* JetNoise=LoadArt(TEXT("TechFront/VirexJetNoise.jpg"),true,false,TF_Trilinear);
    auto* JetMask=LoadArt(TEXT("TechFront/VirexJetMask.png"),false,false,TF_Bilinear);
    BomberFlame->SetTextureParameterValue(TEXT("JetNoise"),JetNoise);
    BomberFlame->SetTextureParameterValue(TEXT("JetMask"),JetMask);
    Resources.Add(JetNoise);Resources.Add(JetMask);
    StrikeVisuals->SetMaterial(SiegeStrike::BomberFlameSection,BomberFlame);
    auto* SunRay=UMaterialInstanceDynamic::Create(Get(TEXT("M_SunRay"),SunRayMaterialKind),this);
    auto* SunPlasma=LoadArt(TEXT("TechFront/BlackSunOrbitalBeam.png"),true,false,TF_Default);
    Resources.Add(SunPlasma);
    SunRay->SetTextureParameterValue(TEXT("Plasma"),SunPlasma);
    StrikeVisuals->SetMaterial(SiegeStrike::SunShaftTextureSection,SunRay);
    auto* WreckBase=Get(TEXT("M_HunterWreck"),HunterWreckMaterialKind);
    auto* WreckSurface=LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/Black.Black"));
    // The shared shader decodes all three channels from a colour texture.
    // Supply an uncompressed tangent-space +Z normal for the wreck.
    const FColor FlatNormal(128,128,255);
    auto* WreckNormal=UTexture2D::CreateTransient(1,1,PF_B8G8R8A8,NAME_None,
        TConstArrayView64<uint8>(reinterpret_cast<const uint8*>(&FlatNormal),sizeof(FlatNormal)));
    WreckNormal->SRGB=false;
    WreckNormal->UpdateResource();
    Resources.Add(WreckNormal);
    for(auto* Part:{StrikeBombers.Get(),StrikeBombs.Get()}) {
        const bool Bomber=Part==StrikeBombers;
        const FString Name=Bomber?TEXT("VirexBomber"):TEXT("VirexBomb");
        auto* Mat=UMaterialInstanceDynamic::Create(Bomber?VehicleArmor:Model,this);
        Mat->SetVectorParameterValue(TEXT("Team"),Bomber?FLinearColor(.165f,.175f,.19f):FLinearColor(.175f,.175f,.175f));
        Mat->SetScalarParameterValue(TEXT("HunterDetails"),0.f);
        Mat->SetTextureParameterValue(TEXT("DamageMap"),DamageMap);
        Mat->SetTextureParameterValue(TEXT("Color"),LoadArt(TEXT("TechFront/")+Name+TEXT("Color.png"),true));
        Mat->SetTextureParameterValue(TEXT("Surface"),LoadArt(TEXT("TechFront/")+Name+TEXT("Surface.png"),true,false));
        Mat->SetTextureParameterValue(TEXT("NormalMap"),Bomber?
            LoadArt(TEXT("TechFront/VirexBomberNormal.png"),true,false):WreckNormal);
        Part->SetMaterial(0,Mat);
    }
    const auto MakeWreckMaterial=[&](UTexture2D* Color) {
        auto* Material=UMaterialInstanceDynamic::Create(WreckBase,this);
        Material->SetTextureParameterValue(TEXT("Color"),Color);
        Material->SetTextureParameterValue(TEXT("Surface"),WreckSurface);
        Material->SetTextureParameterValue(TEXT("NormalMap"),WreckNormal);
        // Keep the original charcoal tones through the team mask.
        Material->SetVectorParameterValue(TEXT("Team"),FLinearColor::White*(1.f/1.65f));
        Resources.Add(Material);
        return Material;
    };
    // Source wreck maps are already dark; read their values as linear.
    auto* WreckColor=LoadArt(TEXT("TechFront/HunterWreckColor.png"),true,false,TF_Default);
    HunterWrecks->SetMaterial(0,MakeWreckMaterial(WreckColor));
    KronexWreckMaterial=MakeWreckMaterial(LoadArt(TEXT("TechFront/KronexWreckColor.png"),true,false,TF_Trilinear));
    for(const TCHAR* Name:{TEXT("Hunter"),TEXT("Copter"),TEXT("AAMissile")}) {
        const bool IsMissile=FCString::Strcmp(Name,TEXT("AAMissile"))==0;
        const bool IsHunter=FCString::Strcmp(Name,TEXT("Hunter"))==0;
        auto* Mat=UMaterialInstanceDynamic::Create(IsMissile?Model:VehicleArmor,this);Resources.Add(Mat);CombatModelMaterials.Add(Mat);
        if(IsMissile)
            Mat->SetVectorParameterValue(TEXT("Team"),FLinearColor(.055f,.13f,.40f));
        else
            Mat->SetTextureParameterValue(TEXT("DamageMap"),DamageMap);
        if(FCString::Strcmp(Name,TEXT("Copter"))==0)
            Mat->SetScalarParameterValue(TEXT("HunterDetails"),0.f);
        for(const TCHAR* Channel:{TEXT("Color"),TEXT("Surface"),TEXT("Normal")}) {
            const bool Normal=FCString::Strcmp(Channel,TEXT("Normal"))==0;
            if(Normal&&IsMissile){Mat->SetTextureParameterValue(TEXT("NormalMap"),LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineMaterials/DefaultNormal.DefaultNormal")));continue;}
            auto* T=LoadArt(FString(TEXT("TechFront/"))+Name+Channel+TEXT(".png"),true,
                FCString::Strcmp(Channel,TEXT("Color"))==0,IsHunter?TF_Trilinear:TF_Default);
            Resources.Add(T);Mat->SetTextureParameterValue(Normal?TEXT("NormalMap"):Channel,T);
        }
    }
    auto* KronexArmor=Get(TEXT("M_KronexArmor_R5"),KronexArmorMaterialKind);
    auto* KronexColor=LoadArt(TEXT("TechFront/KronexColor.png"),true,true,TF_Trilinear);
    auto* KronexSurface=LoadArt(TEXT("TechFront/KronexSurface.png"),true,false,TF_Trilinear);
    auto* KronexNormal=LoadArt(TEXT("TechFront/KronexNormal.png"),true,false,TF_Trilinear);
    for(int32 Finish=0;Finish<3;++Finish) {
        auto* Material=UMaterialInstanceDynamic::Create(KronexArmor,this);
        Material->SetTextureParameterValue(TEXT("Color"),KronexColor);
        Material->SetTextureParameterValue(TEXT("Surface"),KronexSurface);
        Material->SetTextureParameterValue(TEXT("NormalMap"),KronexNormal);
        Material->SetTextureParameterValue(TEXT("DamageMap"),DamageMap);
        Material->SetTextureParameterValue(TEXT("WreckMap"),WreckColor);
        Material->SetScalarParameterValue(TEXT("Finish"),Finish);
        KronexMaterials.Add(Material);
    }
    CreateTowerMaterials(Get(TEXT("M_TurretPack"),TowerMaterialKind),Get(TEXT("M_TurretPackBlue"),BlueTowerMaterialKind));
    static constexpr const TCHAR* PortraitNames[]={
        TEXT("AntiInfantry"), TEXT("Artillery"), TEXT("FortressLaser"), TEXT("AirDefense"),
        TEXT("SiegeLaser"), TEXT("Tesla"), TEXT("Tracer"), TEXT("Flamethrower"), TEXT("Pulse")
    };
    static_assert(UE_ARRAY_COUNT(PortraitNames)==TowerTypes);
    BuildPortraits.Reset(TowerTypes);
    for(const TCHAR* Name:PortraitNames) {
        BuildPortraits.Add(LoadArt(FString(TEXT("UI/Towers/"))+Name+TEXT(".png"),false,true,TF_Trilinear));
    }
    AbilityPortraits.Reset(3);
    for(const TCHAR* Name:{TEXT("UI/Abilities/Portraits-1x.png"),TEXT("UI/Abilities/Portraits-2x.png"),TEXT("UI/Abilities/Portraits-4x.png")})
        AbilityPortraits.Add(LoadArt(Name,false,true,TF_Trilinear));
    // Damage icons in ESiegeDamageType order, then armor icons in ESiegeArmorType order.
    static constexpr const TCHAR* CombatIconNames[]={
        TEXT("type_attack_normal"),TEXT("type_attack_artillery"),TEXT("type_attack_universal"),TEXT("type_attack_heavy"),
        TEXT("type_defense_normal"),TEXT("type_defense_heavy"),TEXT("type_defense_experimental"),TEXT("shield")
    };
    static_assert(UE_ARRAY_COUNT(CombatIconNames)==int32(ESiegeDamageType::Count)+int32(ESiegeArmorType::Count));
    CombatIcons.Reset(UE_ARRAY_COUNT(CombatIconNames));
    for(const TCHAR* Name:CombatIconNames)
        CombatIcons.Add(LoadArt(FString(TEXT("UI/CombatTypes/"))+Name+TEXT(".png"),false,true,TF_Trilinear));
    MeadowRockMaterial=UMaterialInstanceDynamic::Create(Get(TEXT("M_MeadowStone_R2"),12),this);Resources.Add(MeadowRockMaterial);
    MeadowRockMaterial->SetTextureParameterValue(TEXT("Stone"),GroundMaterial->K2_GetTextureParameterValue(TEXT("Rock")));
    MeadowRockMaterial->SetTextureParameterValue(TEXT("StoneNormal"),GroundMaterial->K2_GetTextureParameterValue(TEXT("RockNormal")));
    auto* Cover=Get(TEXT("M_MeadowBiomes_R3"),MeadowShrubMaterialKind);
    Resources.Add(Get(TEXT("M_WoodlandLeaf_R1"), WoodlandLeafMaterialKind));
    CoverGrassMaterial=UMaterialInstanceDynamic::Create(Get(TEXT("M_MeadowGrass_Dither"),MeadowGrassMaterialKind),this);
    CoverShrubMaterial=UMaterialInstanceDynamic::Create(Cover,this);
    const float SnowCoverage=IsSnowMission()?1.f:0.f;
    CoverGrassMaterial->SetScalarParameterValue(TEXT("SnowCoverage"),SnowCoverage);
    CoverShrubMaterial->SetScalarParameterValue(TEXT("SnowCoverage"),SnowCoverage);
    auto* LeafPattern=LoadArt(TEXT("PBR/LayersColor.png"),true);Resources.Add(LeafPattern);
    CoverGrassMaterial->SetTextureParameterValue(TEXT("Leaves"),LeafPattern);
    CoverShrubMaterial->SetTextureParameterValue(TEXT("Leaves"),LeafPattern);
    CoverShrubMaterial->SetScalarParameterValue(TEXT("Shrub"),1.f);
}
