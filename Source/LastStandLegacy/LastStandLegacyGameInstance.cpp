#include "LastStandLegacyGameInstance.h"
#include "steam/steam_api.h"

void ULastStandLegacyGameInstance::Init()
{
    Super::Init();

#if USE_STEAM_INPUT
    if (SteamAPI_IsSteamRunning() && SteamInput())
    {
        SteamInput()->Init(false);
    }
#endif
}