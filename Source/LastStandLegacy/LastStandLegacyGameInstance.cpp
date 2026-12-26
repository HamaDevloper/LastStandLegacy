#include "LastStandLegacyGameInstance.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Animation/AnimInstance.h"
#include "Engine/SkeletalMesh.h"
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

    if (PreloadRoleMeshes.Num() > 0 || PreloadRoleAnimBPs.Num() > 0)
    {
        if (UAssetManager* AssetMgr = UAssetManager::GetIfInitialized())
        {
            TArray<FSoftObjectPath> PathsToLoad;
            PathsToLoad.Reserve(PreloadRoleMeshes.Num() + PreloadRoleAnimBPs.Num());

            for (const TSoftObjectPtr<USkeletalMesh>& MeshPtr : PreloadRoleMeshes)
            {
                if (!MeshPtr.IsNull())
                {
                    PathsToLoad.Add(MeshPtr.ToSoftObjectPath());
                }
            }

            for (const TSoftClassPtr<UAnimInstance>& AnimPtr : PreloadRoleAnimBPs)
            {
                if (!AnimPtr.IsNull())
                {
                    PathsToLoad.Add(AnimPtr.ToSoftObjectPath());
                }
            }

            if (PathsToLoad.Num() > 0)
            {
                RoleVisualsPreloadHandle = AssetMgr->GetStreamableManager().RequestAsyncLoad(PathsToLoad);
            }
        }
    }
}