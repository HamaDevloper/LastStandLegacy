#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "TaskComponent.generated.h"

UENUM(BlueprintType)
enum class ETaskType : uint8
{
    None            UMETA(DisplayName = "None"),
    KillZombies     UMETA(DisplayName = "Kill Zombies"),
    KillWithMelee   UMETA(DisplayName = "Kill With Melee"),
    KillWithWeapon  UMETA(DisplayName = "Kill With Specific Weapon"),
    KillHeadshots   UMETA(DisplayName = "Kill With Headshots"),
    BuyPerks        UMETA(DisplayName = "Buy Perks")
};

UENUM(BlueprintType)
enum class ETaskRewardType : uint8
{
    Money           UMETA(DisplayName = "Money"),
    SpawnWeapon     UMETA(DisplayName = "Spawn Weapon")
};

UENUM(BlueprintType)
enum class ETaskState : uint8
{
    Idle            UMETA(DisplayName = "Idle"),
    Active          UMETA(DisplayName = "Active"),
    Completed       UMETA(DisplayName = "Completed"),
    Failed          UMETA(DisplayName = "Failed")
};

USTRUCT(BlueprintType)
struct FTaskDefinition
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Task")
    FText TaskDescription;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Task")
    ETaskType TaskType = ETaskType::KillZombies;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Task")
    int32 BaseTargetAmount = 10;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Task")
    float TimeLimitSeconds = 90.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Task", meta = (EditCondition = "TaskType == ETaskType::KillWithWeapon"))
    FName RequiredWeaponID = NAME_None;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Reward")
    ETaskRewardType RewardType = ETaskRewardType::Money;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Reward", meta = (EditCondition = "RewardType == ETaskRewardType::Money"))
    int32 RewardMoney = 1500;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Reward", meta = (EditCondition = "RewardType == ETaskRewardType::SpawnWeapon"))
    TSubclassOf<AActor> RewardWeaponClass;
};

USTRUCT(BlueprintType)
struct FActiveTaskState
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly)
    ETaskState State = ETaskState::Idle;

    UPROPERTY(BlueprintReadOnly)
    int32 TaskIndex = INDEX_NONE;

    UPROPERTY(BlueprintReadOnly)
    int32 CurrentProgress = 0;

    UPROPERTY(BlueprintReadOnly)
    int32 ScaledTargetAmount = 0;

    UPROPERTY(BlueprintReadOnly)
    float ServerEndTime = 0.0f;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnTaskUpdatedSignature, const FActiveTaskState&, NewTaskState);

UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class LASTSTANDLEGACY_API UTaskComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UTaskComponent();

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Task System")
    TArray<FTaskDefinition> AvailableTasks;

    UPROPERTY(BlueprintAssignable, Category = "Task System")
    FOnTaskUpdatedSignature OnTaskUpdated;

    UFUNCTION(BlueprintCallable, Category = "Task System")
    bool StartRandomTask();

    UFUNCTION(BlueprintPure, Category = "Task System")
    bool CanStartNewTask() const;

    UFUNCTION(BlueprintPure, Category = "Task System")
    bool HasRemainingTasks() const { return RemainingTaskCount > 0; }

    UFUNCTION(BlueprintPure, Category = "Task System")
    bool IsTaskActive() const { return ActiveTask.State == ETaskState::Active; }

    UFUNCTION(BlueprintPure, Category = "Task System")
    float GetRemainingTime() const;

    UFUNCTION(BlueprintPure, Category = "Task System")
    const FActiveTaskState& GetActiveTask() const { return ActiveTask; }

    // بۆ وەرگرتنی زانیاری Task لە UI بەبێ replicate کردنی FText
    UFUNCTION(BlueprintPure, Category = "Task System")
    bool GetTaskDefinitionByIndex(int32 Index, FTaskDefinition& OutDefinition) const;

    void NotifyZombieKilled(FName WeaponID, bool bIsMelee, bool bIsHeadshot);
    void NotifyPerkBought();

protected:
    virtual void BeginPlay() override;

    UPROPERTY(ReplicatedUsing = OnRep_ActiveTask)
    FActiveTaskState ActiveTask;

    UPROPERTY(Replicated)
    int32 RemainingTaskCount = 0;

    UFUNCTION()
    void OnRep_ActiveTask();

private:
    TArray<int32> RemainingTaskIndices; // تەنها لەسەر سێرڤەر
    int32 LastFailedTaskIndex = INDEX_NONE;
    FTimerHandle TaskTimerHandle;

    void AdvanceProgress(int32 Amount);
    void CompleteCurrentTask();
    void FailCurrentTask();
    void MarkTaskDirtyAndNotify(bool bForceNetUpdate);
};