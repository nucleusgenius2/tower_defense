#include "SiegeWorld.h"
#include "Algo/Count.h"
#include "Particles/ParticleSystem.h"
#include "Particles/ParticleSystemComponent.h"
#include "Particles/ParticleEmitter.h"
#include "ParticleEmitterInstances.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

namespace {
float ParticleClock(bool Frozen,int32 Speed,const UWorld* World) {
    const float Dt=World->GetDeltaSeconds();
    // Gameplay clamps large frames to 50ms. Keep authored particle lifetimes
    // on that same clock, so a slow frame cannot age/shrink/restart the beam
    // while the actual tower shot is still near the start of its lifetime.
    return Frozen?0.f:Speed*FMath::Min(Dt,.05f)/FMath::Max(Dt,.0001f);
}
}

void ASiegeGameMode::LoadNativeWeapons() {
    // Managed emitters with a scene parent tick after that parent's group.
    // Keep batching, but let the game update positions and this frame's clock
    // before particles simulate; a previous-frame rate is wrong on a hitch.
    NativeTracers->PrimaryComponentTick.EndTickGroup=TG_PrePhysics;
    auto* Tracer=LoadObject<UStaticMesh>(nullptr,TEXT("/Game/ProjectileExamples/Meshes/SM_TracerTail_Extended.SM_TracerTail_Extended"));
    auto* TracerMaterial=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/ProjectileExamples/Materials/MI_Tracer_Orange_Fade.MI_Tracer_Orange_Fade"));
    checkf(Tracer&&TracerMaterial,TEXT("Missing native tracer visual examples"));
    NativeTracers->SetStaticMesh(Tracer);NativeTracers->SetMaterial(0,TracerMaterial);
    auto* HellcoreMaterial=UMaterialInstanceDynamic::Create(TracerMaterial,this);
    HellcoreMaterial->SetVectorParameterValue(TEXT("EmissiveColor"),FLinearColor(.012f,.17f,1.f,0.f));
    HellcoreMaterial->SetScalarParameterValue(TEXT("EmissiveStrength"),150.f);
    HellcoreMaterial->SetScalarParameterValue(TEXT("Opacity"),.40f);
    HellcoreProjectiles->SetStaticMesh(Tracer);
    HellcoreProjectiles->SetMaterial(0,HellcoreMaterial);
    const FVector Size=Tracer->GetBounds().BoxExtent*2;TracerCenter=Tracer->GetBounds().Origin;
    int32 Along=0;for(int32 I=1;I<3;++I)if(Size[I]>Size[Along])Along=I;
    TracerAxis=FVector::ZeroVector;TracerAxis[Along]=1;
    for(int32 I=0;I<3;++I)TracerScale[I]=(I==Along?65.f:8.f)/FMath::Max(.01,Size[I]);
    NativeTracers->AddInstance(FTransform(FRotator::ZeroRotator,FVector(100000,100000,0),TracerScale));
    HellcoreProjectiles->AddInstance(FTransform(FRotator::ZeroRotator,FVector(100000,100000,0),TracerScale));
    M5Lightning=LoadObject<UParticleSystem>(nullptr,TEXT("/Game/M5VFXRPG2/Projectile/Beam_Proj/Proj_00_B_S_Lightning.Proj_00_B_S_Lightning"));
    checkf(M5Lightning,TEXT("Missing original M5 electric beam"));
    M5LightningMuzzle=LoadObject<UParticleSystem>(nullptr,TEXT("/Game/M5VFXRPG2/Projectile/MuzzleFlash/MF_00_B_S_Lightning.MF_00_B_S_Lightning"));
    M5VeteranLightning=LoadObject<UParticleSystem>(nullptr,TEXT("/Game/M5VFXRPG2/Projectile/Beam_Proj/Proj_00_B_S_Lightning1.Proj_00_B_S_Lightning1"));
    M5VeteranMuzzle=LoadObject<UParticleSystem>(nullptr,TEXT("/Game/M5VFXRPG2/Projectile/MuzzleFlash/MF_00_B_S_Lightning1.MF_00_B_S_Lightning1"));
    check(M5LightningMuzzle&&M5VeteranLightning&&M5VeteranMuzzle);
    // Compile the actual particle material permutations before gameplay.
    FSiegeEffect Warm;Warm.A=FVector(100000,100000,0);Warm.B=Warm.A+FVector(100,0,0);
    Warm.Kind=13;RenderNativeWeapon(Warm,Warm.A,FQuat::Identity);
    Warm.VeteranBeam=true;Warm.VisualId=0;RenderNativeWeapon(Warm,Warm.A,FQuat::Identity);
    UE_LOG(LogTemp,Display,TEXT("Native weapons: M5 lightning (%d emitters), instanced tracer mesh size %s."),M5Lightning->Emitters.Num(),*Size.ToString());
}

void ASiegeGameMode::RenderNativeWeapon(FSiegeEffect& E,FVector At,FQuat Rotation,bool Muzzle) {
    if(E.VisualId==0)E.VisualId=++NativeVisualSerial;
    const int32 Binding=Muzzle?-E.VisualId:E.VisualId;
    UParticleSystem* Template=E.VeteranBeam?
        (Muzzle?M5VeteranMuzzle.Get():M5VeteranLightning.Get()):
        (Muzzle?M5LightningMuzzle.Get():M5Lightning.Get());
    int32 Index=NativeParticleIds.Find(Binding);bool Fresh=Index==INDEX_NONE;
    if(Fresh) {
        if(Muzzle&&Algo::CountIf(NativeParticleIds,[](int32 Id){return Id<0;})>=12)return;
        Index=NativeParticleIds.Find(0);
        // Prefer reusing an existing component with the same emitter layout.
        for(int32 I=0;I<NativeParticleIds.Num();++I)if(NativeParticleIds[I]==0&&NativeParticles[I]->Template==Template){Index=I;break;}
        // Keep a visible main beam ahead of muzzle flashes at the pool limit.
        if(Index==INDEX_NONE&&!Muzzle&&NativeParticles.Num()>=48)for(int32 I=0;I<NativeParticleIds.Num();++I)if(NativeParticleIds[I]<0){Index=I;break;}
        if(Index!=INDEX_NONE&&NativeParticles[Index]->Template!=Template) {
            NativeParticles[Index]->DestroyComponent();NativeParticles[Index]=nullptr;
        }
        if(Index==INDEX_NONE) {
            if(NativeParticles.Num()>=48)return;
            Index=NativeParticles.Add(nullptr);NativeParticleIds.Add(0);
        }
        if(!NativeParticles[Index]) {
            auto* C=NewObject<UParticleSystemComponent>(this);C->SetAutoActivate(false);C->bAutoDestroy=false;C->SecondsBeforeInactive=0;
            C->SetupAttachment(NativeTracers);
            C->SetCollisionEnabled(ECollisionEnabled::NoCollision);C->SetCastShadow(false);C->SetCanEverAffectNavigation(false);C->RegisterComponent();
            NativeParticles[Index]=C;
        }
        NativeParticleIds[Index]=Binding;
    }
    auto* C=NativeParticles[Index].Get();NativeParticlesUsed.Add(Index);
    C->SetWorldLocationAndRotation(At,Rotation);
    C->CustomTimeDilation=ParticleClock(Paused||MenuOpen||Finished,Speed,GetWorld());C->SetVisibility(true);
    if(Fresh) {
        C->ResetParticles(true);
        if(C->Template!=Template)C->SetTemplate(Template);
        C->ActivateSystem(true);
        if (Muzzle && E.VeteranBeam) {
            for (int32 EmitterIndex=1; EmitterIndex<C->EmitterInstances.Num(); ++EmitterIndex) {
                if (auto* Emitter=C->EmitterInstances[EmitterIndex]) Emitter->SetHaltSpawningExternal(true);
            }
        }
    }
    if(!Muzzle) {
        const float RepeatScale=FMath::Max(1.f,float(FVector::Dist(E.A,E.B)/950.0));
        for(int32 I=0;I<Template->Emitters.Num();++I) {
            C->SetBeamSourcePoint(I,E.A,0);
            C->SetBeamTargetPoint(I,E.B,0);
            if(!Fresh)continue;
            auto* Material=Cast<UMaterialInstanceDynamic>(C->GetMaterial(I));
            if(!Material) {
                Material=UMaterialInstanceDynamic::Create(C->GetMaterial(I),C);
                C->SetMaterial(I,Material);
            }
            // Cascade's noisy beam uses normalized U along the whole shot.
            // Reuse the archive's panners and sample the pattern at a fixed
            // world scale past 9.5 m. Two V repeats draw two orange tracks.
            static const FName TileX(TEXT("TileX")),TileY(TEXT("TileY"));
            float AuthoredTileX=1;
            Material->Parent->GetScalarParameterValue(FHashedMaterialParameterInfo(TileX),AuthoredTileX);
            Material->SetScalarParameterValue(TileX,AuthoredTileX*RepeatScale);
            if(E.VeteranBeam)Material->SetScalarParameterValue(TileY,1.f);
            // The archive mask occasionally dims the core below a pixel at
            // gameplay zoom. Keep its thin arcs visible between flashes.
            Material->SetScalarParameterValue(TEXT("LowBrightAdd"),.6f);
        }
    }
    if(Fresh){const float Clock=C->CustomTimeDilation;C->CustomTimeDilation=1;AdvanceNativeWeapon(*C,.001f);C->CustomTimeDilation=Clock;}
    if(!Muzzle)RenderNativeWeapon(E,E.A,Rotation,true);
}

void ASiegeGameMode::AdvanceNativeWeapon(UParticleSystemComponent& C,float Dt) {
    C.ForceAsyncWorkCompletion(UParticleSystemComponent::STALL);
    if(Dt<=0||C.CustomTimeDilation<=0)return;
    C.TickComponent(Dt,LEVELTICK_All,nullptr);
    // Managed Cascade components only prepare their tick in TickComponent.
    // Complete the same phases as the engine's particle world manager when
    // priming a new shot or advancing a frozen comparison scene explicitly.
    if(C.IsTickManaged()) {C.ComputeTickComponent_Concurrent();C.FinalizeTickComponent();}
}

void ASiegeGameMode::FinishNativeWeapons() {
    for(int32 I=0;I<NativeParticles.Num();++I) {
        auto* C=NativeParticles[I].Get();
        C->CustomTimeDilation=ParticleClock(Paused||MenuOpen||Finished,Speed,GetWorld());
        if(!NativeParticlesUsed.Contains(I)&&NativeParticleIds[I]!=0) {
            if(!C->bWasDeactivated)C->DeactivateSystem();
            // Muzzle particles finish their authored fade after the beam stops.
            if(NativeParticleIds[I]<0&&!C->HasCompleted())continue;
            C->ResetParticles(true);C->SetVisibility(false);NativeParticleIds[I]=0;
        }
    }
}
