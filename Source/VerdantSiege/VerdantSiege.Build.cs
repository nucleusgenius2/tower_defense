using UnrealBuildTool;
public class VerdantSiege : ModuleRules {
    public VerdantSiege(ReadOnlyTargetRules Target) : base(Target) {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        bUseUnity = false;
        PublicIncludePaths.Add(ModuleDirectory);
        PublicDependencyModuleNames.AddRange(new [] {"Core","CoreUObject","Engine","InputCore","RenderCore","RHI","ImageWrapper","ImageCore","SlateCore","ProceduralMeshComponent","Projects","Json","JsonUtilities","MeshDescription","StaticMeshDescription"});
        PrivateDependencyModuleNames.AddRange(new [] {"Chaos","MoviePlayer","Niagara","PreLoadScreen","Slate"});
        if (Target.bBuildEditor) PrivateDependencyModuleNames.AddRange(new [] {"UnrealEd","MaterialEditor","MeshReductionInterface","MeshUtilitiesCommon"});
        RuntimeDependencies.Add("$(ProjectDir)/Content/Art/...", StagedFileType.UFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/RockyDesert/DemoUpperMountain.bin", StagedFileType.UFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/RockyDesert/SandRelief.r8", StagedFileType.UFS);
        RuntimeDependencies.Add("$(ProjectDir)/Shaders/...", StagedFileType.UFS);
    }
}
