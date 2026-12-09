#pragma once

#include "CoreMinimal.h"

class SWidget;

namespace SiegeMissionLoading {
enum class EStage : uint8 { Travel, Assets, Terrain, World, Rendering, Count };

void PrepareTravel(const FText& MissionTitle);
void SetTravelStage(EStage Stage);
TSharedRef<SWidget> MakeWarmupScreen(const FText& MissionTitle);
}
