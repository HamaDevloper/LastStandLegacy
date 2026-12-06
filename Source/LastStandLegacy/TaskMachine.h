#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InteractInterface.h"
#include "HamaPlayerController.h"
#include "TaskMachine.generated.h"

class UBoxComponent;
class UStaticMeshComponent;
class UPointLightComponent;
class AHama;
class USoundBase;
class ALastStandLegacyGameState;
class UTaskComponent;

UCLASS()
class LASTSTANDLEGACY_API ATaskMachine : public AActor, public IInteractInterface
{
    GENERATED_BODY()

public:
    ATaskMachine();

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
    TObjectPtr<UBoxComponent> TriggerBox;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
    TObjectPtr<UStaticMeshComponent> MachineMesh;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
    TObjectPtr<UPointLightComponent> MachineLight;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Task Machine")
    bool bIsFree = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Task Machine", meta = (EditCondition = "!bIsFree"))
    int32 TaskCost = 500;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Task Machine")
    bool bRequirePower = false;

    UPROPERTY(EditDefaultsOnly, Category = "Task Machine|Audio")
    TObjectPtr<USoundBase> AcceptSound;

    UPROPERTY(EditDefaultsOnly, Category = "Task Machine|Audio")
    TObjectPtr<USoundBase> RejectSound;

    virtual void Interact(AHama* InteractingPlayer) override;
    virtual FText GetInteractMessage(AHama* InteractingPlayer) override;
    virtual bool CanInteract(AHama* InteractingPlayer) override;
    virtual bool Client_PreInteract(AHama* InteractingPlayer) override;

protected:
    virtual void BeginPlay() override;

    UPROPERTY(EditDefaultsOnly, Category = "Task Machine")
    float MaxInteractDistanceSq = 62500.f;

private:
    UPROPERTY(Transient)
    TWeakObjectPtr<ALastStandLegacyGameState> CachedGameState;

    UPROPERTY(Transient)
    TWeakObjectPtr<UTaskComponent> CachedTaskComp;

    UTaskComponent* GetCachedTaskComp();

    FText CachedInteractMessage;
    bool bCachedNeedsPower = false;
    bool bCachedTaskActive = false;
    bool bCachedHasRemaining = true;
    bool bCachedIsFree = false;
    int32 CachedTaskCost = -1;
    EInputDeviceBrand CachedInputBrand = EInputDeviceBrand::KeyboardMouse;
    bool bHasCachedMessage = false;

    TWeakObjectPtr<AHamaPlayerController> CachedPC;
};