using UnrealBuildTool;
public class VerdantSiegeEditorTarget : TargetRules {
    public VerdantSiegeEditorTarget(TargetInfo Target) : base(Target) {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.V7;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_8;
        ExtraModuleNames.Add("VerdantSiege");
    }
}
