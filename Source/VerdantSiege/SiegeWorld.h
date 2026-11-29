#pragma once
#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "SiegeWorld.generated.h"

class UProceduralMeshComponent;
class UInstancedStaticMeshComponent;
class UStaticMeshComponent;
class UMaterialInstanceDynamic;
class UCameraComponent;
class UTexture2D;

struct FSiegeOrc {
    FVector2f Position, Velocity;
    float Health=60, Phase=0, Slow=0;
    int32 Next=-1;
    bool Alive=true;
};
struct FSiegePad {
    FVector Position;
    int32 Kind=-1, Level=1;
    float Cooldown=0, Aim=0;
    UStaticMeshComponent* Head=nullptr;
    TArray<UStaticMeshComponent*> Parts;
};
struct FSiegeEffect {
    FVector A,B;
    float Life=0, MaxLife=0;
    int32 Kind=0;
    float Damage=0;
};
struct FSiegeNumber { FVector Position; float Life; int32 Damage; };

struct FSiegeCameraInput {
    FIntPoint Size=FIntPoint::ZeroValue;
    FVector2D Cursor=FVector2D::ZeroVector, Keys=FVector2D::ZeroVector;
    bool HasCursor=false, Dragging=false, OtherMouseButton=false;
    float Wheel=0, Orbit=0, Tilt=0;
};

UCLASS()
class ASiegeGameMode : public AGameModeBase {
    GENERATED_BODY()
public:
    ASiegeGameMode();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;

    static float Height(float X,float Y);
    static float Edge(float X,int32 Side);
    static float RoadCenter(float X);
    static bool Walkable(float X,float Y,float Margin=0);
    static float TowerRange(int32 Kind,int32 Level=1){return (Kind==1?1850.f:1550.f)+Level*90;}
    FVector WorldAt(float X,float Y,float Offset=0) const;
    void StartWave();
    void SpawnHorde(int32 Count,bool AcrossMap=false);
    bool Build(int32 Pad,int32 Kind);
    static int32 TowerCost(int32 Kind){return Kind==0?120:Kind==1?220:Kind==2?180:MAX_int32;}
    void BeginPlacement(int32 Kind);
    void CancelPlacement();
    void UpdatePlacement(FVector2D Screen,bool PointerInWorld);
    bool ConfirmPlacement();
    int32 FindPadAtScreen(FVector2D Screen,float Assist=28.f) const;
    void Upgrade(int32 Pad);
    void Sell(int32 Pad);
    void Reset();
    void RebuildNavigation();
    void Verify();
    void SetSpeed();
    void Damage(int32 Index,float Amount,int32 Kind);
    int32 Cell(FVector2f P) const;
    bool ScreenToWorld(FVector2D Screen,FVector2D& Out) const;

    TArray<FSiegeOrc> Orcs;
    TArray<FSiegePad> Pads;
    TArray<FSiegeEffect> Effects;
    TArray<FSiegeNumber> Numbers;
    static constexpr int32 MaxLives=100,KillReward=2;
    int32 Gold=600,Lives=MaxLives,Wave=0,Kills=0,Alive=0,Selected=-1,BuildKind=-1;
    int32 PlacementPad=-1;
    FVector PlacementPosition=FVector::ZeroVector;
    bool PlacementVisible=false,PlacementValid=false;
    int32 WaveRemaining=0,TotalSpawned=0,Leaks=0;
    float GameTime=0,Speed=1,SimMilliseconds=0,FrameMilliseconds=16;
    float SpawnClock=0,Intermission=0;
    bool Paused=false,Finished=false,Stress=false;
    bool DesignPhoto=false;
    FString Notice;
    int32 PreviewTooltip=-1;
    FVector2D PreviewPointer=FVector2D(-1,-1);
    float NoticeTime=0;

    UPROPERTY() TObjectPtr<UCameraComponent> Camera;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Crowd;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Corpses;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> WeaponFX;
    UPROPERTY() TArray<TObjectPtr<UTexture2D>> UIAssets;
    UPROPERTY() TObjectPtr<UTexture2D> ResourceFrame;
    UPROPERTY() TArray<TObjectPtr<UObject>> Resources;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> GroundMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> RockMaterial;
    UPROPERTY() TObjectPtr<UTexture2D> SandBedrockControl;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> MeadowRockMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> StoneMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> MetalMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> BrassMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> BlueMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ConcreteMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> PlacementMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> CoverGrassMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> CoverShrubMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> GrassVolumeMaterial;

    static constexpr int32 NX=192,NY=64;
    static constexpr float Grid=25.f;
    TArray<int32> Distance,Heads;
    TArray<FVector2f> Directions,NextPositions;
    TArray<uint8> Blocked;
    TArray<FTransform> Transforms;
    FQuat CrowdViewRotation=FQuat::Identity;
    int32 CorpseCursor=0;
private:
    static constexpr float TerrainCenterX=2400.f;
    static constexpr float TerrainRadius=20000.f;
    void CreateTerrain();
    void CreateFoundation(FVector Position);
    void CreateScenery();
    void CreateMaterials();
    void CreateTower(int32 Index);
    void CreateTower(FSiegePad& Pad);
    void Simulate(float Dt);
    void UpdateCrowd();
    void UpdateTowers(float Dt);
    void UpdateWeaponFX(float Dt);
    void UpdateCamera(APlayerController& PC,float Dt);
    void ApplyCameraInput(const FSiegeCameraInput& Input,float Dt);
    FVector CameraPointOnPlane(FVector2D Cursor,FIntPoint Size,double Z) const;
    void VerifyCamera(TFunctionRef<void(const TCHAR*,bool)> Check);
    FVector CameraFocus{TerrainCenterX,0,0};
    FRotator CameraOrbit=FRotator::ZeroRotator;
    double CameraZoom=0;
    bool CameraDragging=false;
    FVector CameraDragAnchor=FVector::ZeroVector;
    FIntPoint CameraDragSize=FIntPoint::ZeroValue;
    void PrepareGroundCover();
    bool CanGrowAt(FVector2f Position, float Radius) const;
    void CreateMeadowTrees(TArray<FVector2f>& Positions);
    void CreateMeadowCoverage();
    void CreateGrassVolume(TConstArrayView<FColor> Coverage);
    void CheckVegetation(int32& SandOverlaps, int32& BlockedOverlaps, int32& LowlandOverlaps, int32& Trees, int32& RockVariants) const;
    FLinearColor GroundCoverAt(float X, float Y) const;
    static float SandCoverageAt(float X, float Y, const FLinearColor& Cover);
    static float OriginalSandCoverageAt(float X,float Y,const FLinearColor& Cover);
    void PrepareForestMountains();
    static FVector2f ForestMountainAt(float X,float Y);
    float ForestMountainMaxHeight=0,ForestMountainMaxSlope=0;
    void PrepareTerrainControl();
    void PrepareSandBedrock();
    static FVector2f SandBedrockAt(float X,float Y);
    static float SandRockEdgeWeight(float X,float Y);
    static float SandMountainProgressAt(float X,float Y);
    void CreateVegetation();
    void RenderBuildIcons();
    UStaticMeshComponent* Piece(FName Mesh,FVector Position,FVector Scale,UMaterialInstanceDynamic* Material,FRotator Rotation=FRotator::ZeroRotator);
    float VerifyClock=0;
    bool VerifyMode=false,Verified=false;
    bool IconsReady=false;
    FSiegePad PlacementGhost;
    TArray<uint8> GroundCoverCells;
    int32 EligibleCoverCells=0, DenseCoverCells=0;
    int32 ShaderCoverBefore=0, ShaderCoverAfter=0;
    int32 ExpandedRealGrassClumps=0,OpenFormerShaderCells=0;
    int32 PlainGrassSamples=0;
    float StonyGrassCoverage=0;
    FVector StonyGrassReviewFocus=FVector(2400,1200,300);
    FVector DenseStandReviewFocus=FVector(2450,1650,300);
    FVector ShrubCanopyReviewFocus=FVector(2450,1550,300);
    FVector PadReviewFocus=FVector(3600,-1650,300);
    FVector SandInlayReviewFocus=FVector(3650,-1740,300);
    FVector BedrockReviewFocus=FVector(3900,-1650,300);
    FVector FarSandRockReviewFocus=FVector(6000,-3000,500);
    FVector NearSideMountainReviewFocus=FVector(3000,3000,500);
    FVector SandPebbleReviewFocus=FVector(1500,1650,300);
    FVector GreenMountainReviewFocus=FVector(5200,-3000,500);
    FVector2f BedrockZoneFractions=FVector2f::ZeroVector;
    TArray<FVector2f> SandRockSites;
    int32 ApprovedInlaySamples=0,ChangedApprovedInlaySamples=0;
    int32 AbsorbedSandInlays=0;
    float SandMountainMaxSlope=0;
    void CreateSandPebbles();
    UPROPERTY() TArray<TObjectPtr<UMaterialInstanceDynamic>> SandPebbleMaterials;
    TArray<float> Samples;
};

UCLASS()
class ASiegeHUD : public AHUD {
    GENERATED_BODY()
public:
    virtual void DrawHUD() override;
private:
    ASiegeGameMode* Game=nullptr;
    float Scale=1;
    bool WasClick=false;
    FVector2D Mouse;
    void Text(const FString& Value,float X,float Y,float Size,FLinearColor Color);
    void Rect(float X,float Y,float W,float H,FLinearColor Color);
    void ResourceBar();
    bool Button(const FString& Label,float X,float Y,float W,float H,bool Active=false);
    void Ring(FVector Position,float Radius,FLinearColor Color,float Thickness=1.5f);
};
