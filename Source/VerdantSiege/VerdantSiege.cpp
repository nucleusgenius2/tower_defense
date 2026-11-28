#include "Modules/ModuleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "ShaderCore.h"

class FVerdantSiegeModule : public FDefaultGameModuleImpl {
public:
    virtual void StartupModule() override {
        AddShaderSourceDirectoryMapping(TEXT("/VerdantSiege"), FPaths::Combine(FPaths::ProjectDir(),TEXT("Shaders")));
    }
};
IMPLEMENT_PRIMARY_GAME_MODULE(FVerdantSiegeModule, VerdantSiege, "VerdantSiege");
