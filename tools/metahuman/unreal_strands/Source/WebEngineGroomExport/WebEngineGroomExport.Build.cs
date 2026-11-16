using UnrealBuildTool;
public class WebEngineGroomExport : ModuleRules
{
    public WebEngineGroomExport(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new string[] {"Core", "CoreUObject", "Engine", "UnrealEd", "HairStrandsCore", "MeshDescription", "Json"});
    }
}
