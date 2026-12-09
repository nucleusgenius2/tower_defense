#pragma once

#include "Components/InstancedStaticMeshComponent.h"

namespace SiegeVehicleRender {
inline constexpr int32 ArmorMotionIndex=2; // Track scroll, scorch, then motion.
inline constexpr int32 KronexMotionIndex=8; // Two piece-local scorch positions and radii, then motion.

inline void Configure(UInstancedStaticMeshComponent& Mesh,int32 MotionIndex) {
    Mesh.SetMobility(EComponentMobility::Movable);
    Mesh.SetHasPerInstancePrevTransforms(true);
    // Keep the proxies registered when the detail pass switches on and off.
    Mesh.SetCustomDepthStencilValue(1);
    Mesh.SetRenderCustomDepth(true);
    Mesh.NumCustomDataFloats=MotionIndex+1;
}
}

struct FVehicleMeshPoses {
    TArray<FTransform> Current, Previous;

    void AddPart(const FTransform& Body,const FTransform& PreviousBody,const FVector& Pivot,
        const FQuat& Rotation,const FQuat& PreviousRotation) {
        Current.Emplace(Body.GetRotation()*Rotation,Body.TransformPosition(Pivot),Body.GetScale3D());
        Previous.Emplace(PreviousBody.GetRotation()*PreviousRotation,PreviousBody.TransformPosition(Pivot),
            PreviousBody.GetScale3D());
    }

    bool Upload(UInstancedStaticMeshComponent& Mesh,bool bRenderMovement,TArrayView<float> CustomData={}) const {
        if(Mesh.GetInstanceCount()!=Current.Num()) {
            Mesh.ClearInstances();
            Mesh.AddInstances(Current,false,false,false);
        }
        if(Current.IsEmpty()) return false;

        check(Previous.Num()==Current.Num());
        const int32 Stride=Mesh.NumCustomDataFloats;
        TArray<float> DefaultData;
        if(CustomData.IsEmpty()) {
            DefaultData.SetNumZeroed(Current.Num()*Stride);
            CustomData=DefaultData;
        }
        check(CustomData.Num()==Current.Num()*Stride);
        bool bAnyMoved=false;
        for(int32 Index=0;Index<Current.Num();++Index) {
            const bool bMoved=bRenderMovement&&!Previous[Index].Equals(Current[Index]);
            CustomData[(Index+1)*Stride-1]=bMoved ? 1.f : 0.f;
            bAnyMoved|=bMoved;
        }
        Mesh.BatchUpdateInstancesTransforms(0,Current,bRenderMovement ? Previous : Current);
        Mesh.SetCustomData(0,Current.Num()-1,CustomData);
        Mesh.MarkRenderInstancesDirty();
        return bAnyMoved;
    }
};
