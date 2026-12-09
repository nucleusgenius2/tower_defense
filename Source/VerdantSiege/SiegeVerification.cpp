#include "SiegeWorld.h"
#include "SiegeEntranceGrove.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformMisc.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealClient.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture2D.h"
#include "Engine/StaticMesh.h"
#include "ProceduralMeshComponent.h"
#include "HAL/IConsoleManager.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif

void ASiegeGameMode::VerifyRoadExit(TFunctionRef<void(const TCHAR*,bool)> Check) {
    const FTransform OriginalView=Camera->GetComponentTransform();
    const float RoadEnd=MissionLength();
    const FVector Offset(0,1800,2100);
    auto* PC=GetWorld()->GetFirstPlayerController();
    auto LookAtRoad=[&](float X) {
        const FVector Focus=WorldAt(X,RoadCenter(X),90);
        Camera->SetWorldLocationAndRotation(Focus+Offset,(-Offset).Rotation());
        PC->PlayerCameraManager->UpdateCamera(0);
    };
    Reset();SpawnHorde(1);
    Orcs[0].Position={RoadEnd-1.f,RoadCenter(RoadEnd-1.f)};
    LookAtRoad(RoadEnd-2600.f);
    Simulate(0);
    Check(TEXT("panning away from the road cannot leak enemies before the exit"),
        Orcs[0].Alive&&Lives==MaxLives&&Leaks==0);

    LookAtRoad(RoadEnd);
    int32 Width=0,Height=0;
    PC->GetViewportSize(Width,Height);
    auto CenterVisible=[&](const FSiegeOrc& Unit) {
        FVector2D Pixel;
        return PC->ProjectWorldLocationToScreen(EnemyLocation(Unit),Pixel)&&
            Pixel.X>=0&&Pixel.X<Width&&Pixel.Y>=0&&Pixel.Y<Height;
    };
    bool StayedAliveInView=true,EscapedOnce=true;
    for(int32 Kind:{0,1,2,FSiegeOrc::KronexKind}) {
        Reset();Gold=5000;SpawnHorde(1);
        auto& Unit=Orcs[0];
        Unit.Kind=Kind;Unit.TankLane=1;
        const float StartX=Kind==0?MapEntranceX+(NX-3)*Grid-1.f:RoadEnd;
        Unit.Position={StartX,RoadCenter(StartX)};
        bool VisibleBeyondRoadEnd=false;
        for(int32 Step=0;Step<1000&&Unit.Alive;++Step) {
            Simulate(.025f);
            if(Unit.Position.X>=RoadEnd&&CenterVisible(Unit)) {
                VisibleBeyondRoadEnd=true;
                StayedAliveInView&=Unit.Alive&&Lives==MaxLives&&Leaks==0;
            }
        }
        StayedAliveInView&=VisibleBeyondRoadEnd;
        Damage(0,1000,0);Simulate(0);
        EscapedOnce&=!Unit.Alive&&Lives==MaxLives-1&&Leaks==1&&Alive==0&&Kills==0&&Gold==5000;
    }
    Check(TEXT("infantry, tanks, aircraft and Kronex continue past the road end while visible"),StayedAliveInView);
    Check(TEXT("each enemy leaving the camera view costs one base HP without a kill reward"),EscapedOnce);

    Reset();Gold=5000;Lives=1;
    SpawnHorde(2);
    for(auto& Unit:Orcs)Unit.Position={RoadEnd+3500.f,RoadCenter(RoadEnd+3500.f)};
    Simulate(0);
    Check(TEXT("multiple breaches clamp base HP at zero"),Lives==0&&Leaks==2&&Gold==5000);
    Reset();
    Camera->SetWorldTransform(OriginalView);
    PC->PlayerCameraManager->UpdateCamera(0);
}

void ASiegeGameMode::Verify() {
#if WITH_EDITOR
    if(GShaderCompilingManager&&GShaderCompilingManager->IsCompiling())return;
#endif
    if(!ReadyToPlay)return;
    if(FParse::Param(FCommandLine::Get(),TEXT("SiegeVegetationMotion"))) {VerifyVegetationMotion();return;}
    static int32 Stage=0;static double Start=0,Last=0;static bool All=true;static int32 CollisionFailures=0;
    static TArray<TSharedPtr<FJsonValue>> Checks;
    auto Check=[&](const TCHAR* Name,bool OK){
        auto O=MakeShared<FJsonObject>();O->SetStringField(TEXT("name"),Name);O->SetBoolField(TEXT("passed"),OK);Checks.Add(MakeShared<FJsonValueObject>(O));All&=OK;
        UE_LOG(LogTemp,Display,TEXT("SIEGE CHECK %s: %s"),Name,OK?TEXT("PASS"):TEXT("FAIL"));
    };
    double Now=FPlatformTime::Seconds();
    FString OutputDir=FPaths::ProjectDir()/TEXT(".task/verification");
    bool CustomOutput=FParse::Value(FCommandLine::Get(),TEXT("SiegeVerificationDir="),OutputDir);
    if(Stage==0) {
        VerifyCamera(Check);
        VerifyCombat(Check);
        int32 SandPlants=0,BlockedPlants=0,LowlandPlants=0,Trees=0,RockVariants=0;
        CheckVegetation(SandPlants,BlockedPlants,LowlandPlants,Trees,RockVariants);
        Check(TEXT("all plant mesh vertices stay off sand"),SandPlants==0);
        Check(TEXT("foliage leaves the road and foundations clear"),BlockedPlants==0);
        Check(TEXT("no vegetation below the mountain foot in the mob valley"),LowlandPlants==0);
        Check(TEXT("dense cover occupies 60 percent of eligible green cells"),EligibleCoverCells>0&&FMath::Abs(DenseCoverCells/float(EligibleCoverCells)-.60f)<.005f);
        Check(TEXT("spaced meadow trees are present"),Trees>=3);
        Check(TEXT("six distinct meadow rock meshes are present"),RockVariants==6);
        UE_LOG(LogTemp,Display,TEXT("Vegetation audit: %d sand overlaps, %d blocked overlaps, %d lowland overlaps, %d trees, %d rock variants, %d/%d dense cells."),
            SandPlants,BlockedPlants,LowlandPlants,Trees,RockVariants,DenseCoverCells,EligibleCoverCells);
        bool FullResolution=true;
        for(const TCHAR* Surface:{TEXT("Grass"),TEXT("Leafy"),TEXT("Dry"),TEXT("Dirt"),TEXT("Rock"),TEXT("ForestRock")}) {
            for(const TCHAR* Channel:{TEXT(""),TEXT("Normal"),TEXT("ARM")}) {
                auto* Texture=Cast<UTexture2D>(GroundMaterial->K2_GetTextureParameterValue(FName(*(FString(Surface)+Channel))));
                FullResolution&=Texture&&Texture->GetSizeX()==2048&&Texture->GetSizeY()==2048&&Texture->NeverStream;
            }
        }
        Check(TEXT("all six terrain surfaces including mossy forest rock use resident 2048px PBR maps"),FullResolution);
        bool PlatformMaps=true;
        for(const TCHAR* Channel:{TEXT(""),TEXT("Normal"),TEXT("ARM"),TEXT("Top")}) {
            const auto* Map=Cast<UTexture2D>(ConcreteMaterial->K2_GetTextureParameterValue(FName(*(FString(TEXT("Concrete"))+Channel))));
            const bool IsColor = FCString::Strlen(Channel)==0 || FCString::Strcmp(Channel,TEXT("Top"))==0;
            PlatformMaps&=Map&&Map->GetSizeX()==2048&&Map->GetSizeY()==2048&&Map->NeverStream
                &&Map->SRGB==IsColor&&Map->GetPlatformData()->Mips.Num()==12;
        }
        Check(TEXT("concrete uses full 2K PBR maps with linear normals ARM and complete mips"),PlatformMaps);
        int32 StonePlatforms=0,ConcretePlatforms=0,EmbeddedPlatforms=0;
        bool PlatformGeometry=true,ClearBearingSurfaces=true;
        TInlineComponentArray<UProceduralMeshComponent*> FoundationMeshes(this);
        for(auto* Mesh:FoundationMeshes) {
            if(Mesh->ComponentHasTag(TEXT("StoneFoundation"))) ++StonePlatforms;
            if(!Mesh->ComponentHasTag(TEXT("ConcreteFoundation"))) continue;
            ++ConcretePlatforms;const auto* Section=Mesh->GetProcMeshSection(0);
            PlatformGeometry&=Section&&Mesh->GetMaterial(0)==ConcreteMaterial&&Mesh->CastShadow;
            if(!Section)continue;
            PlatformGeometry&=FMath::IsNearlyEqual(Section->SectionLocalBox.Max.Z,16.04,.01)
                &&FMath::IsNearlyEqual(Section->SectionLocalBox.GetExtent().X,101.)
                &&FMath::IsNearlyEqual(Section->SectionLocalBox.GetExtent().Y,101.);
            const FVector At=Mesh->GetComponentLocation();
            EmbeddedPlatforms+=At.Z+Section->SectionLocalBox.Min.Z<Height(At.X,At.Y)?1:0;
            double BearingArea=0;
            for(int32 I=0;I<Section->ProcIndexBuffer.Num();I+=3) {
                const auto& A=Section->ProcVertexBuffer[Section->ProcIndexBuffer[I]];
                const auto& B=Section->ProcVertexBuffer[Section->ProcIndexBuffer[I+1]];
                const auto& C=Section->ProcVertexBuffer[Section->ProcIndexBuffer[I+2]];
                const FVector Outward=FVector::CrossProduct(C.Position-A.Position,B.Position-A.Position).GetSafeNormal();
                PlatformGeometry&=FVector::DotProduct(Outward,A.Normal)>.99;
                if(FMath::IsNearlyEqual(A.Position.Z,15.8,.01)&&FMath::IsNearlyEqual(B.Position.Z,15.8,.01)
                    &&FMath::IsNearlyEqual(C.Position.Z,15.8,.01)&&Outward.Z>.99)
                    BearingArea+=FVector::CrossProduct(B.Position-A.Position,C.Position-A.Position).Size()*.5;
            }
            ClearBearingSurfaces&=FMath::IsNearlyEqual(BearingArea,19472.0,1.0);
        }
        bool PadPositionsPreserved = true;
        for (const FSiegePad& Pad : Pads) {
            PadPositionsPreserved &= Pad.Position.Equals(WorldAt(Pad.Position.X, Pad.Position.Y, 14.f), .01);
        }
        int32 RockBuildPads = 0;
        int32 Outcrops = 0;
        TInlineComponentArray<UInstancedStaticMeshComponent*> RockBatches(this);
        int32 GroveTrees=0,GrovePlants=0,GroveStones=0;
        for(const auto* Batch:RockBatches) {
            const bool Tree=Batch->ComponentHasTag(TEXT("MeadowTree"));
            const bool Plant=Batch->ComponentHasTag(TEXT("MeadowPlant"));
            const bool Stone=Batch->ComponentHasTag(TEXT("MeadowStone"));
            if(!Plant&&!Stone)continue;
            for(int32 I=0;I<Batch->GetInstanceCount();++I) {
                FTransform Instance;Batch->GetInstanceTransform(I,Instance,true);
                const FVector At=Instance.GetLocation();
                if(SiegeEntranceGrove::Weight(FVector2f(At.X,At.Y))<=.08f)continue;
                if(Tree)++GroveTrees;else if(Plant)++GrovePlants;
                if(Stone)++GroveStones;
            }
        }
        const float RidgeHead=ForestMountainAt(-300,1330).Y,RidgeMiddle=ForestMountainAt(-510,1600).Y;
        const float RidgeRoot=ForestMountainAt(-700,1860).Y,OpenFlank=ForestMountainAt(80,1590).Y;
        Check(TEXT("entrance rock beds form a continuous oblique ridge with a lower open flank and living vegetation"),
            FMath::Min3(RidgeHead,RidgeMiddle,RidgeRoot)>70&&OpenFlank<25&&GroveTrees>=2&&GrovePlants>=100&&GroveStones>=6);
        UE_LOG(LogTemp,Display,TEXT("Entrance ridge audit: %d trees, %d plants, %d stones; %.1f/%.1f/%.1fcm along ridge, %.1fcm open flank."),
            GroveTrees,GrovePlants,GroveStones,RidgeHead,RidgeMiddle,RidgeRoot,OpenFlank);
        for (const auto* Batch : RockBatches) {
            if (Batch->ComponentHasTag(TEXT("NaturalStonePlatform"))) RockBuildPads += Batch->GetInstanceCount();
            if (Batch->ComponentHasTag(TEXT("SandOutcrop"))) Outcrops += Batch->GetInstanceCount();
        }
        Check(TEXT("18 concrete platforms keep their approved geometry and original build locations"),
            ConcretePlatforms==18&&StonePlatforms==0&&RockBuildPads==0&&PlatformGeometry&&PadPositionsPreserved);
        Check(TEXT("large separate sand boulders remain removed"),Outcrops==0);
        int32 Pebbles=0;TSet<const UStaticMesh*> PebbleShapes;
        double PebbleMin=MAX_dbl,PebbleMax=0,PebbleBurialError=0;bool PebblesClear=true;
        for(const auto* Batch:RockBatches) {
            if(!Batch->ComponentHasTag(TEXT("SandPebble")))continue;
            const auto* Mesh=Batch->GetStaticMesh().Get();PebbleShapes.Add(Mesh);
            const FBox Box=Mesh->GetBoundingBox();
            for(int32 I=0;I<Batch->GetInstanceCount();++I) {
                FTransform Instance;Batch->GetInstanceTransform(I,Instance,true);++Pebbles;
                const FVector Center=Instance.TransformPosition(Box.GetCenter()),Size=Box.GetSize()*Instance.GetScale3D();
                const double Width=FMath::Max(Size.X,Size.Y),Radius=FVector2D(Size).Size()*.5;
                PebbleMin=FMath::Min(PebbleMin,Width);PebbleMax=FMath::Max(PebbleMax,Width);
                PebbleBurialError=FMath::Max(PebbleBurialError,FMath::Abs(Center.Z-Height(Center.X,Center.Y)));
                PebblesClear&=GroundCoverAt(Center.X,Center.Y).A>=.85f&&!Walkable(Center.X,Center.Y,0);
                for(const FSiegePad& Pad:Pads)PebblesClear&=FVector::DistSquaredXY(Pad.Position,Center)>FMath::Square(Radius+150);
            }
        }
        Check(TEXT("four original small scan shapes are restored on sand with no large stones"),Pebbles>=30&&PebbleShapes.Num()==4&&PebbleMin<30&&PebbleMax<=78.01);
        Check(TEXT("restored sand pebbles are half buried and leave platforms and navigation clear"),PebblesClear&&PebbleBurialError<.01);
        UE_LOG(LogTemp,Display,TEXT("Restored pebbles: %d, %d shapes, %.1f-%.1fcm wide, burial error %.6fcm."),Pebbles,PebbleShapes.Num(),PebbleMin,PebbleMax,PebbleBurialError);
        Check(TEXT("inlays outside new slopes retain their samples and overlapping inlays are retired"),
            SandRockSites.Num()+AbsorbedSandInlays==16&&SandRockSites.Num()>0&&ApprovedInlaySamples>0&&ChangedApprovedInlaySamples==0);
        FString InventoryText;
        TSharedPtr<FJsonObject> Inventory;
        bool InventoryValid=FFileHelper::LoadFileToString(InventoryText,*(FPaths::ProjectConfigDir()/TEXT("MapAssets.json")));
        if(InventoryValid)InventoryValid=FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(InventoryText),Inventory)&&Inventory.IsValid();
        TSet<FString> ExpectedFiles;
        const TArray<TSharedPtr<FJsonValue>>* InventoryFiles=nullptr;
        InventoryValid&=Inventory.IsValid()&&Inventory->TryGetArrayField(TEXT("files"),InventoryFiles);
        if(InventoryFiles) for(const auto& Entry:*InventoryFiles) {
            const FString Relative=Entry->AsString();ExpectedFiles.Add(Relative);
            InventoryValid&=FPaths::FileExists(FPaths::ProjectDir()/Relative);
        }
        TArray<FString> ContentFiles;
        IFileManager::Get().FindFilesRecursive(ContentFiles,*FPaths::ProjectContentDir(),TEXT("*"),true,false);
        const FString ProjectRoot=FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
        for(FString File:ContentFiles) {
            File=FPaths::ConvertRelativePathToFull(File);FPaths::MakePathRelativeTo(File,*ProjectRoot);File.ReplaceInline(TEXT("\\"),TEXT("/"));
            InventoryValid&=ExpectedFiles.Contains(File);
        }
        Check(TEXT("Content contains exactly the map assets and required provenance files"),
            InventoryValid&&ExpectedFiles.Num()>0&&ContentFiles.Num()==ExpectedFiles.Num());
        Check(TEXT("obsolete loose rock generator and importer are removed from the project"),
            !FPaths::FileExists(FPaths::ProjectDir()/TEXT("Source/VerdantSiege/SiegeSandOutcrops.cpp"))
            &&!FPaths::FileExists(FPaths::ProjectDir()/TEXT("Tools/Import-SandOutcrops.py")));
        Check(TEXT("larger mountain rock surfaces grow outward while retaining sandy corridors"),
            BedrockZoneFractions.X>=0&&BedrockZoneFractions.X<.25f&&BedrockZoneFractions.Y>.20f&&BedrockZoneFractions.Y<.80f
            &&BedrockZoneFractions.Y>BedrockZoneFractions.X+.15f);
        bool BedrockClear=true;
        float RimMax[2]={},FootMax=0;
        int32 BedrockSandLeaks=0,BedrockPadLeaks=0,BedrockValleyLeaks=0;
        for(float Y=-3800;Y<3900;Y+=53) for(float X=-2200;X<7000;X+=53) {
            const FVector2f Sample=SandBedrockAt(X,Y);
            if(Sample.Y<.05f) continue;
            const float Progress=SandMountainProgressAt(X,Y);
            if(Progress>.75f) RimMax[Y>0?1:0]=FMath::Max(RimMax[Y>0?1:0],Sample.Y);
            if(Progress<.20f) FootMax=FMath::Max(FootMax,Sample.Y);
            BedrockSandLeaks+=GroundCoverAt(X,Y).A<=.66f?1:0;
            BedrockValleyLeaks+=Walkable(X,Y,0)?1:0;
            for(const FSiegePad& Pad:Pads)
                BedrockPadLeaks+=FVector::DistSquaredXY(Pad.Position,FVector(X,Y,0))<=FMath::Square(175.0)?1:0;
        }
        BedrockClear=BedrockSandLeaks==0&&BedrockValleyLeaks==0&&BedrockPadLeaks==0;
        UE_LOG(LogTemp,Display,TEXT("Sand bedrock audit: %d sand-boundary leaks, %d valley overlaps, %d pad overlaps; interior %.2f%%, perimeter %.2f%%."),
            BedrockSandLeaks,BedrockValleyLeaks,BedrockPadLeaks,BedrockZoneFractions.X*100,BedrockZoneFractions.Y*100);
        Check(TEXT("mountain surfaces follow their sand and green biomes and leave platforms and the valley clear"),BedrockClear);
        Check(TEXT("both outer slopes stay at least three times lower than the rejected 10m mountains"),
            FootMax<140&&RimMax[0]>80&&RimMax[1]>80&&RimMax[0]<=300.01f&&RimMax[1]<=300.01f);
        Check(TEXT("new mountain relief has gentle slopes without vertical blocks"),SandMountainMaxSlope<=.90f);
        Check(TEXT("underlying sand mountains retain their approved coverage slopes and original inlays"),
            FMath::Abs(OriginalBedrockZoneFractions.X-.0888695791f)<.000002f&&FMath::Abs(OriginalBedrockZoneFractions.Y-.7053202391f)<.000002f
            &&FMath::Abs(SandMountainMaxSlope-.662554145f)<.00001f&&SandRockSites.Num()==6&&AbsorbedSandInlays==10
            &&ApprovedInlaySamples==43719&&ChangedApprovedInlaySamples==0);
        Check(TEXT("two low inlays sit outside the original mountains in the marked foot strip"),
            AddedSandOutcrops==2&&AddedSandOutcropMaxRise>5&&AddedSandOutcropMaxRise<=24.01f
            &&ChangedSandMountainSamples==0&&BedrockZoneFractions.X>OriginalBedrockZoneFractions.X);
        int32 ForestSandLeaks=0,ForestValleyLeaks=0,ForestNegativeHeights=0,ForestPadLeaks=0;
        float ForestRim[2]={};
        for(float Y=-3800;Y<3900;Y+=53)for(float X=-2200;X<7000;X+=53) {
            const FVector2f Rock=ForestMountainAt(X,Y);
            ForestNegativeHeights+=Rock.Y<0?1:0;
            if(Rock.Y<.05f)continue;
            ForestRim[Y>0?1:0]=FMath::Max(ForestRim[Y>0?1:0],Rock.Y);
            if(GroundCoverAt(X,Y).A>.06f) {
                ++ForestSandLeaks;
                UE_LOG(LogTemp,Warning,TEXT("Forest boundary overlap at %.1f, %.1f: sand %.5f, relief %.5fcm."),X,Y,GroundCoverAt(X,Y).A,Rock.Y);
            }
            ForestValleyLeaks+=Walkable(X,Y,0)?1:0;
            for(const FSiegePad& Pad:Pads)ForestPadLeaks+=FVector::DistSquaredXY(Pad.Position,FVector(X,Y,0))<=FMath::Square(175.0)?1:0;
        }
        Check(TEXT("forest rock mountains have raised strata on both sides within the approved height and slope limits"),
            ForestRim[0]>150&&ForestRim[1]>150&&ForestMountainMaxHeight<=300.01f&&ForestMountainMaxSlope<=.90f);
        Check(TEXT("forest relief only raises green terrain and leaves sand the valley and all platforms unchanged"),
            ForestNegativeHeights==0&&ForestSandLeaks==0&&ForestValleyLeaks==0&&ForestPadLeaks==0);
        TMap<FVector,FVector> TileEdgeNormals;int32 SharedEdges=0,NormalSeams=0;
        for(auto* Mesh:FoundationMeshes) {
            if(!Mesh->ComponentHasTag(TEXT("TerrainSurface")))continue;
            const auto* Section=Mesh->GetProcMeshSection(0);if(!Section)continue;
            const FBox Bounds=Section->SectionLocalBox;
            for(const auto& Vertex:Section->ProcVertexBuffer) {
                const FVector P=Vertex.Position;
                if(!FMath::IsNearlyEqual(P.X,Bounds.Min.X)&&!FMath::IsNearlyEqual(P.X,Bounds.Max.X)&&!FMath::IsNearlyEqual(P.Y,Bounds.Min.Y)&&!FMath::IsNearlyEqual(P.Y,Bounds.Max.Y))continue;
                if(const FVector* Normal=TileEdgeNormals.Find(P)){++SharedEdges;NormalSeams+=Normal->Equals(Vertex.Normal,1.e-5)?0:1;}
                else TileEdgeNormals.Add(P,Vertex.Normal);
            }
        }
        Check(TEXT("terrain tile boundaries share identical area-weighted normals without a seam"),SharedEdges>1000&&NormalSeams==0);
        UE_LOG(LogTemp,Display,TEXT("Restored mountain seams: %d/%d; forest %.1f/%.1fcm rims, %d sand leaks, %d valley leaks, %d pad leaks, %d negative heights."),
            NormalSeams,SharedEdges,ForestRim[0],ForestRim[1],ForestSandLeaks,ForestValleyLeaks,ForestPadLeaks,ForestNegativeHeights);
        UE_LOG(LogTemp,Display,TEXT("Sand mountain audit: %.1fcm foothill maximum, %.1fcm south rim, %.1fcm north rim; %d loose scan props."),
            FootMax,RimMax[0],RimMax[1],Outcrops);
        Check(TEXT("sand bedrock control is linear resident 2048px with complete mip levels"),
            SandBedrockControl&&SandBedrockControl->GetSizeX()==2048&&SandBedrockControl->GetSizeY()==2048
            &&!SandBedrockControl->SRGB&&SandBedrockControl->NeverStream&&SandBedrockControl->GetPlatformData()->Mips.Num()==12);
        Check(TEXT("concrete footings stay embedded in the ground"),EmbeddedPlatforms==18);
        Check(TEXT("platform bearing surfaces are continuous without bolt holes"),ConcretePlatforms==18&&ClearBearingSurfaces);
        bool RaisedGrass=false;
        TInlineComponentArray<UInstancedStaticMeshComponent*> Volumes(this);
        for(const auto* Batch:Volumes) {
            RaisedGrass|=Batch->ComponentHasTag(TEXT("LowGrassVolume"))&&Batch->GetInstanceCount()>0;
        }
        Check(TEXT("shader grass volume and its material are disabled"),!RaisedGrass&&!GrassVolumeMaterial);
        Check(TEXT("real grass expands into part of the former shader area while retaining open ground"),ExpandedRealGrassClumps>100&&OpenFormerShaderCells>100);
        const auto* StonyTexture=Cast<UTexture2D>(GroundMaterial->K2_GetTextureParameterValue(TEXT("GrassStones")));
        Check(TEXT("painted grass stones use an ordinary resident color texture within 2048px"),StonyTexture&&StonyTexture->SRGB&&StonyTexture->NeverStream&&StonyTexture->GetSizeX()<=2048&&StonyTexture->GetSizeY()<=2048);
        const auto* GrassMask=Cast<UTexture2D>(GroundMaterial->K2_GetTextureParameterValue(TEXT("CanopyMask")));
        const auto& GrassMaskMip=GrassMask->GetPlatformData()->Mips[0];
        const FColor* MaskPixels=static_cast<const FColor*>(GrassMaskMip.BulkData.LockReadOnly());
        double PaintedArea=0;int32 PaintedOverlap=0,PaintedLowland=0,ShaderSamples=0;
        float LowestPaintedGround=MAX_flt;
        for(int32 I=0;I<GrassMaskMip.SizeX*GrassMaskMip.SizeY;++I) {
            PaintedArea+=MaskPixels[I].A/255.0;
            ShaderSamples+=MaskPixels[I].R>0?1:0;
            if(MaskPixels[I].A>0&&(MaskPixels[I].R>1||MaskPixels[I].B>8)) ++PaintedOverlap;
            if(MaskPixels[I].A>0) {
                const float WX=-2400+(I%GrassMaskMip.SizeX+.5f)*9600/GrassMaskMip.SizeX;
                const float WY=-3960+(I/GrassMaskMip.SizeX+.5f)*7920/GrassMaskMip.SizeY;
                LowestPaintedGround=FMath::Min(LowestPaintedGround,Height(WX,WY));
                if(Walkable(WX,WY)||FMath::Abs(WY)<=Edge(WX,WY>0?1:-1)+80) ++PaintedLowland;
            }
        }
        GrassMaskMip.BulkData.Unlock();
        Check(TEXT("shader grass terrain color and normals are disabled everywhere"),ShaderSamples==0);
        Check(TEXT("painted stone texture replaces 20 percent of ordinary highland grass by area"),PlainGrassSamples>0&&FMath::Abs(PaintedArea/PlainGrassSamples-.20)<.001&&FMath::Abs(StonyGrassCoverage-.20f)<.001f);
        Check(TEXT("painted stone texture stays out of the low grass canopy and sand"),PaintedOverlap==0);
        Check(TEXT("painted stone texture stays above the valley and out of the walkable mob route"),PaintedLowland==0&&LowestPaintedGround>150.f);
        UE_LOG(LogTemp,Display,TEXT("Painted highland audit: %d valley overlaps, %.1fcm lowest painted ground."),PaintedLowland,LowestPaintedGround);
        Check(TEXT("native rendering stabilizes the terrain with TSR and a high resolution history"),
            IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage"))->GetInt()==100&&
            IConsoleManager::Get().FindConsoleVariable(TEXT("r.SecondaryScreenPercentage.GameViewport"))->GetInt()==100&&
            IConsoleManager::Get().FindConsoleVariable(TEXT("r.DynamicRes.OperationMode"))->GetInt()==0&&
            IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod"))->GetInt()==AAM_TSR&&
            IConsoleManager::Get().FindConsoleVariable(TEXT("r.TSR.History.ScreenPercentage"))->GetInt()==200);
        Check(TEXT("wind deformation writes motion vectors and sharpening stays mild"),
            IConsoleManager::Get().FindConsoleVariable(TEXT("r.Velocity.EnableVertexDeformation"))->GetInt()==1&&
            IConsoleManager::Get().FindConsoleVariable(TEXT("r.Tonemapper.Sharpen"))->GetFloat()<=.2f);
        Check(TEXT("motion blur and depth of field remain disabled"),
            IConsoleManager::Get().FindConsoleVariable(TEXT("r.MotionBlurQuality"))->GetInt()==0&&
            IConsoleManager::Get().FindConsoleVariable(TEXT("r.DepthOfFieldQuality"))->GetInt()==0);
        if(FParse::Param(FCommandLine::Get(),TEXT("SiegeReview"))) {
            Reset();Paused=true;NoticeTime=0;Stage=4;Start=Now;return;
        }
        VerifyMenu(Check);
        VerifyAbilities(Check);
        Reset();Gold=5000;
        int32 Disconnected=0;
        for(int32 I=0;I<Blocked.Num();++I)if(!Blocked[I]&&Distance[I]==MAX_int32)++Disconnected;
        Check(TEXT("all walkable cells reach exit"),Disconnected==0);
        Check(TEXT("exactly 18 terrace foundations"),Pads.Num()==18);
        Check(TEXT("placement starts inactive"),BuildKind==-1&&!PlacementVisible&&PlacementGhost.Parts.IsEmpty());
        auto* PC=GetWorld()->GetFirstPlayerController();
        auto PadScreen=[&](int32 Pad){FVector2D S;PC->ProjectWorldLocationToScreen(Pads[Pad].Position+FVector(0,0,18),S);return S;};
        BeginPlacement(GuardianTower);
        Check(TEXT("the legacy Guardian cannot enter construction placement"),BuildKind==INDEX_NONE);
        Selected=2;int32 PlacementGold=Gold;BeginPlacement(TracerTower);
        Check(TEXT("menu selection starts preview without building or charging"),BuildKind==TracerTower&&Selected==-1&&Gold==PlacementGold&&Pads[2].Kind<0);
        FVector2D RoadScreen;PC->ProjectWorldLocationToScreen(WorldAt(2400,0,8),RoadScreen);UpdatePlacement(RoadScreen,true);
        Check(TEXT("road shows invalid ghost and rejects construction"),PlacementVisible&&!PlacementValid&&PlacementPad==-1&&!ConfirmPlacement()&&Gold==PlacementGold);
        // Unreal deprojection truncates fractional screen coordinates to a
        // pixel. Verify the cursor in screen space at that same precision.
        FVector2D GhostScreen;PC->ProjectWorldLocationToScreen(PlacementPosition,GhostScreen);
        Check(TEXT("invalid ghost tracks terrain under cursor within one pixel"),FVector2D::Distance(GhostScreen,FVector2D(FMath::TruncToDouble(RoadScreen.X),FMath::TruncToDouble(RoadScreen.Y)))<1);
        Check(TEXT("preview uses translucent tower geometry without shadows"),!PlacementGhost.Parts.IsEmpty()&&PlacementMaterial->GetBlendMode()==BLEND_Translucent&&PlacementGhost.Parts[0]->GetMaterial(0)==PlacementMaterial&&!PlacementGhost.Parts[0]->CastShadow);
        int32 ViewWidth=0,ViewHeight=0;PC->GetViewportSize(ViewWidth,ViewHeight);
        FVector2D Center=PadScreen(2);double Right=Center.X;
        for(FVector Corner:{FVector(-102,-102,18),FVector(102,-102,18),FVector(102,102,18),FVector(-102,102,18)}){FVector2D S;PC->ProjectWorldLocationToScreen(Pads[2].Position+Corner,S);Right=FMath::Max(Right,S.X);}
        FVector2D Assisted(Right+18*ViewWidth/1600.f,Center.Y);UpdatePlacement(Assisted,true);
        Check(TEXT("cursor outside platform snaps ghost to its exact center"),PlacementVisible&&PlacementValid&&PlacementPad==2&&PlacementPosition.Equals(Pads[2].Position,.01));
        Check(TEXT("preview tint is green on valid platform"),PlacementMaterial->K2_GetVectorParameterValue(TEXT("Tint")).G>.9f);
        UpdatePlacement(Center,false);
        Check(TEXT("UI hides preview and cannot place a tower"),!PlacementVisible&&!ConfirmPlacement()&&Gold==PlacementGold&&PlacementGhost.Parts[0]->bHiddenInGame);
        UpdatePlacement(Assisted,true);bool Placed=ConfirmPlacement();UpdatePlacement(Center,true);
        Check(TEXT("one click constructs snapped tower and charges once"),Placed&&Pads[2].Kind==TracerTower&&Gold==PlacementGold-120&&BuildKind==TracerTower);
        PlacementGold=Gold;
        Check(TEXT("occupied platform is red and cannot charge twice"),PlacementVisible&&!PlacementValid&&PlacementPad==2&&PlacementMaterial->K2_GetVectorParameterValue(TEXT("Tint")).R>.9f&&!ConfirmPlacement()&&Gold==PlacementGold);
        bool AllTypes=true;
        for(int32 Kind:BuildTowerKinds){BeginPlacement(Kind);UpdatePlacement(PadScreen(6+Kind),true);AllTypes&=PlacementValid&&PlacementGhost.Kind==Kind&&ConfirmPlacement()&&Pads[6+Kind].Kind==Kind;}
        Check(TEXT("all eight construction options can be placed from their previews"),AllTypes);
        BeginPlacement(2);Gold=0;UpdatePlacement(PadScreen(3),true);
        Check(TEXT("insufficient gold makes preview invalid without constructing"),PlacementVisible&&!PlacementValid&&!ConfirmPlacement()&&Gold==0&&Pads[3].Kind<0);
        Gold=5000;FVector OldEye=Camera->GetComponentLocation();FRotator OldRotation=Camera->GetComponentRotation();bool CameraSnap=true;
        for(float Yaw:{-65.f,55.f}) {
            FVector Focus(2400,0,0),Eye=Focus+(OldEye-Focus).RotateAngleAxis(Yaw,FVector::UpVector)*.72;
            Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());PC->PlayerCameraManager->UpdateCamera(0);
            UpdatePlacement(PadScreen(3),true);CameraSnap&=PlacementValid&&PlacementPad==3&&PlacementPosition.Equals(Pads[3].Position,.01);
        }
        Camera->SetWorldLocation(OldEye);Camera->SetWorldRotation(OldRotation);PC->PlayerCameraManager->UpdateCamera(0);
        Check(TEXT("platform snapping follows camera orbit and zoom"),CameraSnap);
        CancelPlacement();
        Check(TEXT("cancel removes ghost and disarms construction"),BuildKind==-1&&PlacementPad==-1&&!PlacementVisible&&PlacementGhost.Parts.IsEmpty()&&!ConfirmPlacement());
        BeginPlacement(1);Finished=true;UpdatePlacement(PadScreen(3),true);
        Check(TEXT("finished game blocks preview and construction"),!PlacementVisible&&!ConfirmPlacement());
        Reset();Gold=5000;
        Check(TEXT("restart clears placement state"),BuildKind==-1&&!PlacementVisible&&PlacementGhost.Parts.IsEmpty());
        bool PortraitsReady=BuildPortraits.Num()==TowerTypes;
        for(const UTexture2D* Portrait:BuildPortraits)
            PortraitsReady&=Portrait&&Portrait->GetSizeX()==256&&Portrait->GetSizeY()==256;
        Check(TEXT("all nine tower portraits are loaded at 256x256"),PortraitsReady);
        bool CombatIconsReady=CombatIcons.Num()==int32(ESiegeDamageType::Count)+int32(ESiegeArmorType::Count);
        for(const UTexture2D* Icon:CombatIcons)
            CombatIconsReady&=Icon&&Icon->GetResource()&&Icon->GetSizeX()==Icon->GetSizeY();
        Check(TEXT("all eight TechFront combat icons are loaded for the HUD"),CombatIconsReady);
        SpawnHorde(1);
        const FVector InfantryTarget=WorldAt(2200,0,20);
        const FVector InfantryEye=InfantryTarget+FVector(-1000,0,1500);
        Camera->SetWorldLocationAndRotation(InfantryEye,(InfantryTarget-InfantryEye).Rotation());
        Orcs[0].Position=FVector2f(2200,0);
        bool InfantryDirections=true;
        const FVector2f Headings[]={{1,0},{1,1},{0,1},{-1,1},{-1,0},{-1,-1},{0,-1},{1,-1}};
        for(int32 I=0;I<UE_ARRAY_COUNT(Headings);++I) {
            Orcs[0].InfantryHeading=Headings[I];
            UpdateCrowd();
            InfantryDirections&=Crowd->PerInstanceSMCustomData.IsValidIndex(1)&&Crowd->PerInstanceSMCustomData[1]==I;
        }
        Orcs[0].InfantryHeading=FVector2f(1,0);
        const FVector ReverseEye=InfantryTarget+FVector(1000,0,1500);
        Camera->SetWorldLocationAndRotation(ReverseEye,(InfantryTarget-ReverseEye).Rotation());
        UpdateCrowd();
        InfantryDirections&=Crowd->PerInstanceSMCustomData.IsValidIndex(1)&&Crowd->PerInstanceSMCustomData[1]==4;
        Camera->SetWorldLocationAndRotation(OldEye,OldRotation);
        PC->PlayerCameraManager->UpdateCamera(0);
        Check(TEXT("infantry uses eight movement-facing views and updates when the camera orbits"),InfantryDirections);
        VerifyRoadExit(Check);
        Reset();TestMode=true;Gold=0;
        BeginPlacement(2);UpdatePlacement(PadScreen(3),true);
        Check(TEXT("test mode previews and builds with zero gold"),PlacementValid&&ConfirmPlacement()&&Pads[3].Kind==2&&Gold==0);
        Upgrade(3);Upgrade(3);Upgrade(3);
        Check(TEXT("test mode upgrades to level four with zero gold"),Pads[3].Level==4&&Gold==0);
        Sell(3);TestMode=false;
        Reset();Gold=5000;
        Check(TEXT("build all three tower types"),Build(1,0)&&Build(4,1)&&Build(13,2));
        Check(TEXT("reject occupied and invalid foundations"),!Build(1,0)&&!Build(-1,0)&&!Build(0,TowerTypes));
        Gold=0;Check(TEXT("reject unaffordable build"),!Build(2,0));Gold=5000;
        Upgrade(1);Upgrade(1);Upgrade(1);int32 Before=Gold;Upgrade(1);Check(TEXT("three upgrades capped at level 4"),Pads[1].Level==4&&Gold==Before);
        Sell(1);Check(TEXT("sale returns 60 percent of construction and upgrades and shows the actual refund"),
            Pads[1].Kind==-1&&Pads[1].Parts.IsEmpty()&&Gold==Before+432&&Numbers.Num()==1&&
            Numbers[0].Reward==432&&Numbers[0].Damage==0);
        Numbers.Reset();Build(1,0);
        Check(TEXT("replacement tower starts at 1000 HP and needs no repair"),
            Pads[1].Health==FSiegePad::MaxHealth&&!Repair(1));
        Pads[1].Health=500.f;Gold=29;
        Check(TEXT("half a base tower repair costs $30, takes 6 seconds and rejects insufficient funds"),
            RepairCost(Pads[1])==30&&RepairSeconds(Pads[1])==6.f&&!Repair(1)&&Gold==29);
        Gold=30;
        Check(TEXT("starting repair charges once"),Repair(1)&&!Repair(1)&&Gold==0);
        UpdateTowerHealth(3.f);
        Check(TEXT("repair restores 250 HP in 3 seconds"),Pads[1].Health==750.f&&Pads[1].Repairing);
        UpdateTowerHealth(3.f);
        Check(TEXT("repair ends at 1000 HP"),Pads[1].Health==FSiegePad::MaxHealth&&!Pads[1].Repairing);
        SpawnHorde(1);
        Orcs[0].Health=1000.f;
        Orcs[0].Position=FVector2f(Pads[1].Position.X+300,Pads[1].Position.Y);
        UpdateTowers(.15f);UpdateTowerHealth(.15f);UpdateWeaponFX(.25f);
        Check(TEXT("tower keeps full HP while firing and hitting a nearby enemy"),
            Orcs[0].Health<1000.f&&Pads[1].Kind==0&&Pads[1].Health==FSiegePad::MaxHealth&&
            Pads[4].Health==FSiegePad::MaxHealth);
        Reset();Gold=5000;Build(4,1);Build(13,2);
        Build(1,0);StartWave();Check(TEXT("first wave starts once"),Wave==1&&WaveRemaining==56&&WavesLeft()==30);
        int32 Remaining=WaveRemaining;StartWave();Check(TEXT("reject simultaneous wave"),Wave==1&&WaveRemaining==Remaining);
        WaveRemaining=0;Stress=true;SpawnHorde(1200,true);
        float HP=Orcs[0].Health;int32 K=Kills,RewardGold=Gold,BaseHP=Lives;
        Damage(0,HP*.25f,0);
        Check(TEXT("nonlethal damage displays damage only"),Gold==RewardGold&&Kills==K&&Lives==BaseHP&&Numbers.Num()==1&&Numbers[0].Reward==0);
        Damage(0,HP+1,0);
        Check(TEXT("infantry kill awards $50 and creates a corpse without losing base HP"),Gold==RewardGold+50&&Kills==K+1&&Lives==BaseHP&&Corpses->GetInstanceCount()==1);
        Damage(0,HP+1,0);
        Check(TEXT("dead enemy cannot award or display dollars twice"),Gold==RewardGold+50&&Kills==K+1&&Numbers.Num()==2&&Numbers.Last().Reward==50);
        UpdateCrowd();Check(TEXT("CPU GPU index counts agree after swap removal"),Orcs.Num()==Crowd->GetInstanceCount());
        Stage=1;Start=Now;return;
    }
    if(Stage==1&&Now-Start>7) {
        Check(TEXT("towers damage moving horde"),Kills>1);
        Reset();Stress=true;SpawnHorde(8000,true);
        for(auto& O:Orcs)O.Health=1000000;
        for(int32 I=0;I<Pads.Num();++I)Build(I,I%TowerTypes);
        Check(TEXT("8000 simultaneous visible orcs"),Alive==8000&&Crowd->GetInstanceCount()==8000);
        Start=Now;Last=Now;Samples.Reset();Stage=2;return;
    }
    if(Stage==2) {
        if(Now-Start>2)Samples.Add((Now-Last)*1000);Last=Now;
        if(Now-Start>4 && Now-Start<4.1f) {
            for(auto& O:Orcs)if(O.Alive&&!Walkable(O.Position.X,O.Position.Y,17))++CollisionFailures;
        }
        if(Now-Start>11) {
            Check(TEXT("orcs stay outside rocks and cliffs"),CollisionFailures==0);
            Check(TEXT("horde stays alive and indices synchronized"),Alive==8000&&Orcs.Num()==Crowd->GetInstanceCount());
            int32 Moving=0;for(auto& O:Orcs)if(O.Velocity.Size()>5)++Moving;
            Check(TEXT("horde continues moving around obstacles"),Moving>7200);
            FString Dir=OutputDir;IFileManager::Get().MakeDirectory(*Dir,true);
            FScreenshotRequest::RequestScreenshot(Dir/TEXT("Horde.png"),true,false);Stage=3;Start=Now;return;
        }
    }
    if(Stage==3&&Now-Start>1) {
        Samples.Sort();double Mean=0;for(float T:Samples)Mean+=T;Mean/=FMath::Max(1,Samples.Num());
        auto Report=MakeShared<FJsonObject>();Report->SetBoolField(TEXT("passed"),All);Report->SetArrayField(TEXT("checks"),Checks);
        Report->SetNumberField(TEXT("ordinary_grass_stone_fraction"),StonyGrassCoverage);
        Report->SetNumberField(TEXT("ordinary_grass_samples"),PlainGrassSamples);
        Report->SetNumberField(TEXT("sand_foothill_rock_fraction"),BedrockZoneFractions.X);
        Report->SetNumberField(TEXT("sand_outer_mountain_rock_fraction"),BedrockZoneFractions.Y);
        Report->SetNumberField(TEXT("agreed_sand_inlays"),SandRockSites.Num());
        Report->SetNumberField(TEXT("overlapping_inlays_retired"),AbsorbedSandInlays);
        Report->SetNumberField(TEXT("changed_agreed_inlay_samples"),ChangedApprovedInlaySamples);
        Report->SetNumberField(TEXT("additional_foot_inlays"),AddedSandOutcrops);
        Report->SetNumberField(TEXT("additional_sand_shelf_max_relief_cm"),AddedSandOutcropMaxRise);
        Report->SetNumberField(TEXT("changed_original_sand_mountain_samples"),ChangedSandMountainSamples);
        Report->SetNumberField(TEXT("original_sand_foothill_rock_fraction"),OriginalBedrockZoneFractions.X);
        Report->SetNumberField(TEXT("original_sand_outer_mountain_rock_fraction"),OriginalBedrockZoneFractions.Y);
        Report->SetNumberField(TEXT("new_mountain_max_slope"),SandMountainMaxSlope);
        Report->SetNumberField(TEXT("forest_mountain_max_slope"),ForestMountainMaxSlope);
        Report->SetNumberField(TEXT("forest_mountain_max_height_cm"),ForestMountainMaxHeight);
        Report->SetNumberField(TEXT("simultaneous_orcs"),8000);Report->SetNumberField(TEXT("sample_frames"),Samples.Num());
        Report->SetNumberField(TEXT("active_towers"),Pads.Num());
        TArray<int32> Histogram;Histogram.Init(0,10);float MinX=10000,MaxX=-10000;
        for(const auto& O:Orcs){MinX=FMath::Min(MinX,O.Position.X);MaxX=FMath::Max(MaxX,O.Position.X);++Histogram[FMath::Clamp(int32(O.Position.X/480),0,9)];}
        TArray<TSharedPtr<FJsonValue>> Bins;for(int32 N:Histogram)Bins.Add(MakeShared<FJsonValueNumber>(N));
        Report->SetArrayField(TEXT("orc_x_histogram"),Bins);Report->SetNumberField(TEXT("min_orc_x"),MinX);Report->SetNumberField(TEXT("max_orc_x"),MaxX);Report->SetNumberField(TEXT("simulation_time"),GameTime);
        Report->SetNumberField(TEXT("mean_frame_ms"),Mean);Report->SetNumberField(TEXT("mean_fps"),1000/FMath::Max(.1f,Mean));
        Report->SetNumberField(TEXT("p95_frame_ms"),Samples.IsEmpty()?0:Samples[FMath::Min(Samples.Num()-1,FMath::FloorToInt(Samples.Num()*.95f))]);
        Report->SetNumberField(TEXT("last_simulation_step_ms"),SimMilliseconds);Report->SetNumberField(TEXT("collision_failures"),CollisionFailures);
        Report->SetStringField(TEXT("cpu"),FPlatformMisc::GetCPUBrand());Report->SetStringField(TEXT("gpu"),FPlatformMisc::GetPrimaryGPUBrand());
        FString Json;auto Writer=TJsonWriterFactory<>::Create(&Json);FJsonSerializer::Serialize(Report,Writer);
        FString Dir=CustomOutput?OutputDir:FPaths::ProjectDir()/TEXT("Verification");IFileManager::Get().MakeDirectory(*Dir,true);FFileHelper::SaveStringToFile(Json,*(Dir/TEXT("Latest.json")));
        UE_LOG(LogTemp,Display,TEXT("SIEGE VERIFY %s: 8000 orcs, %.1f FPS, sim %.3f ms"),All?TEXT("PASS"):TEXT("FAIL"),1000/FMath::Max(.1f,Mean),SimMilliseconds);
        Reset();Gold=1500;Wave=3;
        const int32 DemoPads[]={1,3,5,10,12,14};
        for(int32 I=0;I<6;++I)Build(DemoPads[I],BuildTowerKinds[I]);
        SpawnHorde(140,true);NoticeTime=0;Stage=4;Start=Now;return;
    }
    if(Stage==4&&Now-Start>1.5) {
        FString Dir=OutputDir;
        FScreenshotRequest::RequestScreenshot(Dir/TEXT("Map.png"),true,false);Stage=5;Start=Now;return;
    }
    if(Stage==5&&Now-Start>1) {
        PreviewTooltip=1;FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("BuildMenu.png"),true,false);Stage=6;Start=Now;return;
    }
    if(Stage==6&&Now-Start>1) {
        if(FParse::Param(FCommandLine::Get(),TEXT("SiegeReview"))){
            DesignPhoto=true;Paused=true;PreviewTooltip=-1;
            Orcs.Reset();Crowd->ClearInstances();Corpses->ClearInstances();CorpseExpirations.Reset();Effects.Reset();WeaponFX->ClearInstances();Numbers.Reset();Alive=0;
            CorpseBurnExpirations.Reset();InfantryBurnFire->ClearInstances();
            FVector Eye(2900,2230,2600),Target(2400,0,60);Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Target-Eye).Rotation());Stage=7;Start=Now;return;
        }
        PreviewTooltip=-1;NoticeTime=0;Paused=true;BeginPlacement(TracerTower);
        GetWorld()->GetFirstPlayerController()->ProjectWorldLocationToScreen(WorldAt(2400,0,8),PreviewPointer);
        Stage=11;Start=Now;return;
    }
    if(Stage==7&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("TerrainDetail.png"),true,false);Stage=8;Start=Now;return;}
    if(Stage==8&&Now-Start>.8){FVector Eye(1950,-2400,2600),Target(2400,0,60);Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Target-Eye).Rotation());Stage=9;Start=Now;return;}
    if(Stage==9&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("TerrainReverse.png"),true,false);Stage=10;Start=Now;return;}
    if(Stage==10&&Now-Start>.8) {
        FVector Focus(2400,0,0),Offset(750,4000,5700);
        FVector Eye=Focus+Offset.GetSafeNormal()*3600;
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=15;Start=Now;return;
    }
    if(Stage==15&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("ZoomNear.png"),true,false);Stage=16;Start=Now;return;}
    if(Stage==16&&Now-Start>.8) {
        FVector Focus(2400,0,0),Offset(750,4000,5700);FVector Eye=Focus+Offset.GetSafeNormal()*9200;
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=17;Start=Now;return;
    }
    if(Stage==17&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("ZoomFar.png"),true,false);Stage=18;Start=Now;return;}
    if(Stage==18&&Now-Start>.8) {
        FVector Focus(2400,0,0),Eye=Focus+FRotator(30,105,0).Vector()*3600;
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=19;Start=Now;return;
    }
    if(Stage==19&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("SlopeLowAngle.png"),true,false);Stage=20;Start=Now;return;}
    if(Stage==20&&Now-Start>.8) {
        const FVector Focus(2450,1550,Height(2450,1550)),Eye=Focus+FVector(430,1080,1440);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=21;Start=Now;return;
    }
    if(Stage==21&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("MeadowDetail.png"),true,false);Stage=22;Start=Now;return;}
    if(Stage==22&&Now-Start>.8) {
        const FVector Focus=SandInlayReviewFocus+FVector(0,200,0),Eye=Focus+FVector(-350,-1140,1240);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=23;Start=Now;return;
    }
    if(Stage==23&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("SandBoundary.png"),true,false);Stage=24;Start=Now;return;}
    if(Stage==24&&Now-Start>.8) {
        const FVector Focus=DenseStandReviewFocus,Eye=Focus+FVector(380,820,760);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=25;Start=Now;return;
    }
    if(Stage==25&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("RealVegetation.png"),true,false);Stage=26;Start=Now;return;}
    if(Stage==26&&Now-Start>.8) {
        const FVector Focus=ShrubCanopyReviewFocus,Eye=Focus+FVector(210,610,580);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=27;Start=Now;return;
    }
    if(Stage==27&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("LowGrassCanopy.png"),true,false);Stage=28;Start=Now;return;}
    if(Stage==28&&Now-Start>.8) {
        const FVector Focus=ShrubCanopyReviewFocus,Eye=Focus+FVector(0,0,900);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=29;Start=Now;return;
    }
    if(Stage==29&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("GrassVolumeTop.png"),true,false);Stage=30;Start=Now;return;}
    if(Stage==30&&Now-Start>.8) {
        const FVector Focus=PadReviewFocus,Eye=Focus+FVector(-470,-1180,1400);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=31;Start=Now;return;
    }
    if(Stage==31&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("ConcretePlatforms.png"),true,false);Stage=32;Start=Now;return;}
    if(Stage==32&&Now-Start>.8) {
        const FVector Focus=PadReviewFocus,Eye=Focus+FVector(-350,-1500,580);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=33;Start=Now;return;
    }
    if(Stage==33&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("ConcretePlatformLowAngle.png"),true,false);Stage=34;Start=Now;return;}
    if((Stage==34||Stage==36)&&Now-Start>.8) {
        if(Stage==36&&!Numbers.IsEmpty()) {
            const int32 PreviousCount=Numbers.Num();
            Numbers[0].Age=.5f;
            AddCombatNumber(Numbers[0].Position,60,50,true);
            Check(TEXT("a later infantry kill at the same position starts its own reward"),Numbers.Num()==PreviousCount+1&&Numbers.Last().Reward==50);
        }
        DesignPhoto=true;Paused=true;PreviewPointer=FVector2D(-1,-1);PreviewTooltip=-1;
        Effects.Reset();Numbers.Reset();WeaponFX->ClearInstances();
        const FVector Focus=StonyGrassReviewFocus,Eye=Focus+FVector(0,350,1600);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());
        Stage=37;Start=Now;return;
    }
    if(Stage==11&&Now-Start>.5){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("PlacementInvalid.png"),true,false);Stage=12;Start=Now;return;}
    if(Stage==12&&Now-Start>.5) {
        BeginPlacement(2);auto* PC=GetWorld()->GetFirstPlayerController();FVector2D Center;
        PC->ProjectWorldLocationToScreen(Pads[11].Position+FVector(0,0,18),Center);double Right=Center.X;
        for(FVector Corner:{FVector(-102,-102,18),FVector(102,-102,18),FVector(102,102,18),FVector(-102,102,18)}){FVector2D S;PC->ProjectWorldLocationToScreen(Pads[11].Position+Corner,S);Right=FMath::Max(Right,S.X);}
        int32 Width=0,H=0;PC->GetViewportSize(Width,H);PreviewPointer=FVector2D(Right+18*Width/1600.f,Center.Y);
        Stage=13;Start=Now;return;
    }
    if(Stage==13&&Now-Start>.5){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("PlacementValid.png"),true,false);Stage=14;Start=Now;return;}
    if(Stage==14&&Now-Start>.5) {
        Reset();PreviewPointer=FVector2D(-1,-1);NoticeTime=0;
        TestMode=true;Lives=1;Wave=1;SpawnHorde(MaxLives+1);
        const float ExitX=TerrainColumns.Last();
        for(int32 I=0;I<MaxLives;++I)Orcs[I].Position={ExitX,RoadCenter(ExitX)};
        Simulate(0);Damage(MaxLives,Orcs[MaxLives].Health+1,0);UpdateCrowd();
        Check(TEXT("test mode immediately restores base HP after breaches"),Lives==MaxLives&&Leaks==MaxLives&&Gold==650&&Kills==1);
        Stage=35;Start=Now;return;
    }
    if(Stage==35&&Now-Start>.5) {
        Check(TEXT("test mode automatically starts the next wave after lethal breaches"),!Finished&&Wave==2&&(Alive>0||WaveRemaining>0));
        Reset();TestMode=false;Paused=true;NoticeTime=0;
        constexpr int32 ExpectedRewards[]={150,0,0,400,250,50,400,400};
        constexpr int32 EnemyKinds[]={0,0,0,1,2,0,1,1},EnemyHealth[]={60,60,60,700,220,60,700,700};
        constexpr float EnemyX[]={2130.f,2178.f,2226.f,2410.f,2640.f,2850.f,2660.f,3060.f};
        constexpr int32 Weapons[]={1,1,1,FlamethrowerTower,3,1,1,SiegeLaserTower};
        SpawnHorde(UE_ARRAY_COUNT(ExpectedRewards));
        for(int32 I=0;I<Orcs.Num();++I) {
            FSiegeOrc& Enemy=Orcs[I];
            const float X=EnemyX[I];
            Enemy.Kind=EnemyKinds[I];Enemy.Health=EnemyHealth[I];Enemy.Position={X,RoadCenter(X)};
            // Each tank shows the same damage number, with three different armor multipliers.
            Damage(I,Weapons[I]==FlamethrowerTower?1400.f:1000.f,Weapons[I]);
        }
        bool RewardsMatch=Numbers.Num()==UE_ARRAY_COUNT(ExpectedRewards);
        for(int32 I=0;RewardsMatch&&I<Numbers.Num();++I)RewardsMatch=Numbers[I].Reward==ExpectedRewards[I];
        Check(TEXT("nearby infantry share one $150 label while distant infantry and vehicles keep separate payouts"),RewardsMatch&&Gold==2250&&Kills==8);
        const FVector Focus=WorldAt(2560,RoadCenter(2560),65),Eye=Focus+FVector(-50,-850,1200);
        Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());
        GetWorld()->GetFirstPlayerController()->PlayerCameraManager->UpdateCamera(0);
        UpdateCrowd();
        FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("ResourceBar.png"),true,false);Stage=36;Start=Now;return;
    }
    if(Stage==37&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("GrassStonesDetail.png"),true,false);Stage=38;Start=Now;return;}
    if(Stage==38&&Now-Start>.8) {
        Reset();DesignPhoto=true;Paused=true;NoticeTime=0;
        const FVector Focus=Pads[4].Position+FVector(0,0,5),Eye=Focus+FVector(230,330,400);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=39;Start=Now;return;
    }
    if(Stage==39&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("PlatformEmpty.png"),true,false);Stage=40;Start=Now;return;}
    if(Stage==40&&Now-Start>.8) {
        Gold=5000;Build(4,0);
        const FVector Focus=Pads[4].Position+FVector(0,0,48),Eye=Focus+FVector(230,330,440);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=41;Start=Now;return;
    }
    if(Stage==41&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("PlatformBuilt.png"),true,false);Stage=42;Start=Now;return;}
    if(Stage==42&&Now-Start>.8) {
        Sell(4);
        const FVector Focus=Pads[4].Position,Eye=Focus+FVector(0,0,530);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=43;Start=Now;return;
    }
    if(Stage==43&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("PlatformTop.png"),true,false);Stage=44;Start=Now;return;}
    if(Stage==44&&Now-Start>.8) {
        const FVector Focus=SandInlayReviewFocus,Eye=Focus+FVector(-450,-780,270);
        Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());Stage=45;Start=Now;return;
    }
    if(Stage==45&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("SandInlayDetail.png"),true,false);Stage=46;Start=Now;return;}
    if(Stage==46&&Now-Start>.8) {
        const FVector Focus=SandInlayReviewFocus,Eye=Focus+FVector(-400,-1250,1500);
        Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());Stage=47;Start=Now;return;
    }
    if(Stage==47&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("SandRockSections.png"),true,false);Stage=48;Start=Now;return;}
    if(Stage==48&&Now-Start>.8) {
        const FVector Focus=SandInlayReviewFocus,Eye=Focus+FVector(-200,-1150,600);
        Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());Stage=49;Start=Now;return;
    }
    if(Stage==49&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("SandRockLowAngle.png"),true,false);Stage=50;Start=Now;return;}
    if(Stage==50&&Now-Start>.8) {
        const FVector Focus=BedrockReviewFocus,Eye=Focus+FVector(0,0,2200);
        Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());Stage=51;Start=Now;return;
    }
    if(Stage==51&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("SandRockTop.png"),true,false);Stage=52;Start=Now;return;}
    if(Stage==52&&Now-Start>.8) {
        const FVector Focus=FarSandRockReviewFocus,Eye=Focus+FVector(-500,-1450,1600);
        Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());Stage=53;Start=Now;return;
    }
    if(Stage==53&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("FarSandRockSections.png"),true,false);Stage=54;Start=Now;return;}
    if(Stage==54&&Now-Start>.8) {
        FVector Focus=FarSandRockReviewFocus;
        Focus.Z-=SandBedrockAt(Focus.X,Focus.Y).Y*.40f;
        const FVector Eye=Focus+FVector(600,2400,2600);
        Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());Stage=55;Start=Now;return;
    }
    if(Stage==55&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("UpperSandMountains.png"),true,false);Stage=56;Start=Now;return;}
    if(Stage==56&&Now-Start>.8) {
        FVector Focus=NearSideMountainReviewFocus;
        Focus.Z-=SandBedrockAt(Focus.X,Focus.Y).Y*.40f;
        const FVector Eye=Focus+FVector(-600,-2400,2600);
        Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());Stage=57;Start=Now;return;
    }
    if(Stage==57&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("LowerSandMountains.png"),true,false);Stage=58;Start=Now;return;}
    if(Stage==58&&Now-Start>.8) {
        FVector Focus=FarSandRockReviewFocus;
        Focus.Z-=SandBedrockAt(Focus.X,Focus.Y).Y*.40f;
        const FVector Eye=Focus+FVector(900,1800,950);
        Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());Stage=59;Start=Now;return;
    }
    if(Stage==59&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("SandMountainLowAngle.png"),true,false);Stage=60;Start=Now;return;}
    if(Stage==60&&Now-Start>.8) {
        const FVector Focus=SandPebbleReviewFocus,Eye=Focus+FVector(250,800,1150);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=61;Start=Now;return;
    }
    if(Stage==61&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("SandPebbles.png"),true,false);Stage=62;Start=Now;return;}
    if(Stage==62&&Now-Start>.8) {
        const FVector Focus=GreenMountainReviewFocus,Eye=Focus+FVector(800,1800,1800);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=63;Start=Now;return;
    }
    if(Stage==63&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("GreenMountains.png"),true,false);Stage=64;Start=Now;return;}
    if(Stage==64&&Now-Start>.8) {
        const FVector Focus=WorldAt(3800,-4650,12),Eye=Focus+FVector(-450,1500,1700);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=65;Start=Now;return;
    }
    if(Stage==65&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("MountainContinuation.png"),true,false);Stage=66;Start=Now;return;}
    if(Stage==66&&Now-Start>.8) {
        const FVector Focus=ShrubCanopyReviewFocus,Eye=Focus+FVector(0,0,3600);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=67;Start=Now;return;
    }
    if(Stage==67&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("RealMeadowTopPlay.png"),true,false);Stage=68;Start=Now;return;}
    if(Stage==68&&Now-Start>.8) {
        const FVector Focus=ShrubCanopyReviewFocus,Eye=Focus+FVector(0,0,9200);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=69;Start=Now;return;
    }
    if(Stage==69&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("RealMeadowTopFar.png"),true,false);Stage=70;Start=Now;return;}
    if(Stage==70&&Now-Start>.8) {
        const FVector Focus=ShrubCanopyReviewFocus,Eye=Focus+FVector(280,1500,2400);
        Camera->SetWorldLocation(Eye);Camera->SetWorldRotation((Focus-Eye).Rotation());Stage=71;Start=Now;return;
    }
    if(Stage==71&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("RealMeadowExpanded.png"),true,false);Stage=72;Start=Now;return;}
    if(Stage==72&&Now-Start>.8) {
        const FVector Focus=WorldAt(2850,2650,12),Eye=Focus+FVector(120,1500,1900);
        Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());Stage=73;Start=Now;return;
    }
    if(Stage==73&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("LowerForestMountains.png"),true,false);Stage=74;Start=Now;return;}
    if(Stage==74&&Now-Start>.8) {
        const FVector Focus=WorldAt(-220,1510,12),Eye=Focus+FVector(300,1550,2000);
        Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());Stage=75;Start=Now;return;
    }
    if(Stage==75&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("EntranceGrove.png"),true,false);Stage=76;Start=Now;return;}
    if(Stage==76&&Now-Start>.8) {
        const FVector Focus=WorldAt(1200,950,12),Eye=Focus+FVector(500,3500,4200);
        Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());Stage=77;Start=Now;return;
    }
    if(Stage==77&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("EntranceGroveOverview.png"),true,false);Stage=78;Start=Now;return;}
    if(Stage==78&&Now-Start>.8) {
        const FVector Focus=SandOutcropReviewFocus+FVector(-350,-150,0),Eye=Focus+FVector(0,1400,2200);
        Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());Stage=79;Start=Now;return;
    }
    if(Stage==79&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("FootInlays.png"),true,false);Stage=80;Start=Now;return;}
    if(Stage==80&&Now-Start>.8) {
        const FVector Focus=SandOutcropReviewFocus+FVector(-350,-150,0),Eye=Focus+FVector(-250,1050,520);
        Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());Stage=81;Start=Now;return;
    }
    if(Stage==81&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("FootInlaysLowAngle.png"),true,false);Stage=82;Start=Now;return;}
    if(Stage==82&&Now-Start>.8) {
        const FVector Focus=SandOutcropReviewFocus+FVector(-350,-150,0),Eye=Focus+FVector(0,0,2200);
        Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());Stage=83;Start=Now;return;
    }
    if(Stage==83&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("FootInlaysTop.png"),true,false);Stage=84;Start=Now;return;}
    if(Stage==84&&Now-Start>.8) {
        const FVector Focus=WorldAt(-420,1680,12),Eye=Focus+FVector(0,0,2600);
        Camera->SetWorldLocationAndRotation(Eye,(Focus-Eye).Rotation());Stage=85;Start=Now;return;
    }
    if(Stage==85&&Now-Start>.8){FScreenshotRequest::RequestScreenshot(OutputDir/TEXT("EntranceRidgeTop.png"),true,false);Stage=86;Start=Now;return;}
    if(Stage==86&&Now-Start>.8)FPlatformMisc::RequestExitWithStatus(false,All?0:1);
}
