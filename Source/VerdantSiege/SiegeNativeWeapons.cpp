#include "SiegeWorld.h"
#include "Particles/ParticleSystem.h"
#include "Particles/ParticleSystemComponent.h"
#include "Particles/ParticleEmitter.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/Color/ParticleModuleColorOverLife.h"
#include "Particles/Beam/ParticleModuleBeamSource.h"
#include "Particles/Beam/ParticleModuleBeamTarget.h"
#include "Particles/Beam/ParticleModuleBeamNoise.h"
#include "Particles/TypeData/ParticleModuleTypeDataBeam2.h"
#include "Distributions/DistributionVectorConstant.h"
#include "Distributions/DistributionVectorConstantCurve.h"
#include "Distributions/DistributionVectorUniform.h"
#include "Distributions/DistributionFloatConstant.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"

namespace {
float ParticleClock(bool Frozen,int32 Speed,const UWorld* World) {
    const float Dt=World->GetDeltaSeconds();
    // Gameplay clamps large frames to 50ms. Keep authored particle lifetimes
    // on that same clock, so a slow frame cannot age/shrink/restart the beam
    // while the actual tower shot is still near the start of its lifetime.
    return Frozen?0.f:Speed*FMath::Min(Dt,.05f)/FMath::Max(Dt,.0001f);
}
FVector Gold(FVector V){const double Energy=FMath::Max3(V.X,V.Y,V.Z);return FVector(Energy,Energy*.80,Energy*.003);}
void Yellow(FRawDistributionVector& Value) {
    auto* D=Value.Distribution.Get();if(!D)return;
    if(auto* Constant=Cast<UDistributionVectorConstant>(D)){Constant->bLockAxes=false;Constant->LockedAxes=EDVLF_None;Constant->Constant=Gold(Constant->Constant);}
    else if(auto* Curve=Cast<UDistributionVectorConstantCurve>(D)){Curve->bLockAxes=false;Curve->LockedAxes=EDVLF_None;for(auto& P:Curve->ConstantCurve.Points){P.OutVal=Gold(P.OutVal);P.ArriveTangent=FVector(P.ArriveTangent.X,P.ArriveTangent.X*.8,P.ArriveTangent.X*.003);P.LeaveTangent=FVector(P.LeaveTangent.X,P.LeaveTangent.X*.8,P.LeaveTangent.X*.003);}}
    else if(auto* Uniform=Cast<UDistributionVectorUniform>(D)){Uniform->bLockAxes=false;Uniform->LockedAxes=EDVLF_None;Uniform->Min=Gold(Uniform->Min);Uniform->Max=Gold(Uniform->Max);}
    D->bIsDirty=true;Value.Initialize();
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
    const FVector Size=Tracer->GetBounds().BoxExtent*2;TracerCenter=Tracer->GetBounds().Origin;
    int32 Along=0;for(int32 I=1;I<3;++I)if(Size[I]>Size[Along])Along=I;
    TracerAxis=FVector::ZeroVector;TracerAxis[Along]=1;
    for(int32 I=0;I<3;++I)TracerScale[I]=(I==Along?65.f:8.f)/FMath::Max(.01,Size[I]);
    NativeTracers->AddInstance(FTransform(FRotator::ZeroRotator,FVector(100000,100000,0),TracerScale));
    auto* Source=LoadObject<UParticleSystem>(nullptr,TEXT("/Game/M5VFXRPG2/Projectile/Ribbon_proj/Proj_00_R_S_YLight.Proj_00_R_S_YLight"));
    checkf(Source,TEXT("Missing original M5 artillery effect"));Resources.Add(Source);M5Artillery=DuplicateObject<UParticleSystem>(Source,this);
    Source=LoadObject<UParticleSystem>(nullptr,TEXT("/Game/M5VFXRPG2/Projectile/Beam_Proj/Proj_00_B_S_Lightning.Proj_00_B_S_Lightning"));
    checkf(Source,TEXT("Missing original M5 electric beam"));M5Lightning=Source;
    // ThirdPersonCharacter_Fix.Default__... Beam_00: copy the complete preset,
    // including the three supporting systems used by Proj_Beam_BP. These four
    // assets are used directly, with their original modules and materials.
    M5LightningMuzzle=LoadObject<UParticleSystem>(nullptr,TEXT("/Game/M5VFXRPG2/Projectile/MuzzleFlash/MF_00_B_S_Lightning.MF_00_B_S_Lightning"));
    M5LightningImpact=LoadObject<UParticleSystem>(nullptr,TEXT("/Game/M5VFXRPG2/Projectile/Impact/IMP_B_S_00_Lightning.IMP_B_S_00_Lightning"));
    M5LightningEnd=LoadObject<UParticleSystem>(nullptr,TEXT("/Game/M5VFXRPG2/Projectile/Impact/IMP_B_S_00_End.IMP_B_S_00_End"));
    check(M5LightningMuzzle&&M5LightningImpact&&M5LightningEnd);
    // Beam_01 is the pack's complete orange preset, used without overrides.
    M5VeteranLightning=LoadObject<UParticleSystem>(nullptr,TEXT("/Game/M5VFXRPG2/Projectile/Beam_Proj/Proj_00_B_S_Lightning1.Proj_00_B_S_Lightning1"));
    M5VeteranMuzzle=LoadObject<UParticleSystem>(nullptr,TEXT("/Game/M5VFXRPG2/Projectile/MuzzleFlash/MF_00_B_S_Lightning1.MF_00_B_S_Lightning1"));
    M5VeteranImpact=LoadObject<UParticleSystem>(nullptr,TEXT("/Game/M5VFXRPG2/Projectile/Impact/IMP_B_S_00_Lightning1.IMP_B_S_00_Lightning1"));
    M5VeteranEnd=LoadObject<UParticleSystem>(nullptr,TEXT("/Game/M5VFXRPG2/Projectile/Impact/IMP_B_S_00_End1.IMP_B_S_00_End1"));
    check(M5VeteranLightning&&M5VeteranMuzzle&&M5VeteranImpact&&M5VeteranEnd);
    for(auto Emitter:M5Artillery->Emitters)for(auto LOD:Emitter->LODLevels)for(auto Module:LOD->Modules)
        if(auto* Color=Cast<UParticleModuleColorOverLife>(Module))Yellow(Color->ColorOverLife);
    // Compile the actual particle material permutations before gameplay.
    FSiegeEffect Warm;Warm.A=FVector(100000,100000,0);Warm.B=Warm.A+FVector(100,0,0);
    Warm.Kind=1;Warm.VisualId=0;RenderNativeWeapon(Warm,Warm.A,FQuat::Identity);
    Warm.Kind=13;Warm.VisualId=0;RenderNativeWeapon(Warm,Warm.A,FQuat::Identity);
    Warm.VeteranBeam=true;Warm.VisualId=0;RenderNativeWeapon(Warm,Warm.A,FQuat::Identity);
    UE_LOG(LogTemp,Display,TEXT("Native weapons: M5 yellow projectile (%d emitters), M5 lightning (%d emitters), instanced tracer mesh size %s."),M5Artillery->Emitters.Num(),M5Lightning->Emitters.Num(),*Size.ToString());
}

void ASiegeGameMode::RenderNativeWeapon(FSiegeEffect& E,FVector At,FQuat Rotation,int32 Layer) {
    if(E.VisualId==0)E.VisualId=++NativeVisualSerial;
    const int32 Binding=Layer==0?E.VisualId:-(E.VisualId*4+Layer);
    UParticleSystem* Template=E.Kind==1?M5Artillery.Get():E.VeteranBeam?
        (Layer==0?M5VeteranLightning.Get():Layer==1?M5VeteranMuzzle.Get():Layer==2?M5VeteranImpact.Get():M5VeteranEnd.Get()):
        (Layer==0?M5Lightning.Get():Layer==1?M5LightningMuzzle.Get():Layer==2?M5LightningImpact.Get():M5LightningEnd.Get());
    int32 Index=NativeParticleIds.Find(Binding);bool Fresh=Index==INDEX_NONE;
    if(Fresh) {
        if(Layer>0&&NativeParticleIds.FilterByPredicate([](int32 Id){return Id<0;}).Num()>=12)return;
        Index=NativeParticleIds.Find(0);
        // A ribbon and a beam have different native emitter-instance layouts.
        // Keep components with their template family instead of retaining a
        // recycled ribbon's instance/cache when it becomes a beam.
        for(int32 I=0;I<NativeParticleIds.Num();++I)if(NativeParticleIds[I]==0&&NativeParticles[I]->Template==Template){Index=I;break;}
        // Keep a visible main beam ahead of optional muzzle/impact decorations
        // if the shared 48-component budget is full.
        if(Index==INDEX_NONE&&Layer==0&&NativeParticles.Num()>=48)for(int32 I=0;I<NativeParticleIds.Num();++I)if(NativeParticleIds[I]<0){Index=I;break;}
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
    C->SetWorldLocationAndRotation(At,Rotation);C->SetWorldScale3D(FVector(E.Kind==1?1.2f:1));
    C->CustomTimeDilation=ParticleClock(Paused||MenuOpen||Finished,Speed,GetWorld());C->SetVisibility(true);
    if(Fresh){C->ResetParticles(true);C->SetTemplate(Template);C->ActivateSystem(true);}
    if(E.Kind==13&&Layer==0)for(int32 I=0;I<Template->Emitters.Num();++I){C->SetBeamSourcePoint(I,E.A,0);C->SetBeamTargetPoint(I,E.B,0);C->SetBeamEndPoint(I,E.B);}
    if(Fresh){const float Clock=C->CustomTimeDilation;C->CustomTimeDilation=1;AdvanceNativeWeapon(*C,.001f);C->CustomTimeDilation=Clock;}
    if(E.Kind==13&&Layer==0) {
        RenderNativeWeapon(E,E.A,Rotation,1);
        RenderNativeWeapon(E,E.B,(-((E.B-E.A).GetSafeNormal())).Rotation().Quaternion(),2);
        RenderNativeWeapon(E,E.B,Rotation,3);
    }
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
            // The preset's muzzle/impact particles finish their authored
            // fade, as in Proj_Beam_BP; main projectiles stop on impact.
            if(NativeParticleIds[I]<0&&!C->HasCompleted())continue;
            C->ResetParticles(true);C->SetVisibility(false);NativeParticleIds[I]=0;
        }
    }
}
