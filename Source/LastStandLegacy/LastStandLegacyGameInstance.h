#pragma once

#include "CoreMinimal.h"
#include "Engine/GameInstance.h"
#include "LastStandLegacyGameInstance.generated.h"

class USkeletalMesh;
class UAnimInstance;

UCLASS()
class LASTSTANDLEGACY_API ULastStandLegacyGameInstance : public UGameInstance
{
    GENERATED_BODY()

protected:
    virtual void Init() override;

    UPROPERTY(EditDefaultsOnly, Category = "Preload")
    TArray<TSoftObjectPtr<USkeletalMesh>> PreloadRoleMeshes;

    UPROPERTY(EditDefaultsOnly, Category = "Preload")
    TArray<TSoftClassPtr<UAnimInstance>> PreloadRoleAnimBPs;

    TSharedPtr<struct FStreamableHandle> RoleVisualsPreloadHandle;
};