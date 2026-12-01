#include "TaskComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "HamaPlayerState.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"

UTaskComponent::UTaskComponent()
{
    PrimaryComponentTick.bCanEverTick = false;
    SetIsReplicatedByDefault(true);
}

void UTaskComponent::BeginPlay()
{
    Super::BeginPlay();

    if (GetOwner() && GetOwner()->HasAuthority())
    {
        RemainingTaskIndices.Reset();
        for (int32 i = 0; i < AvailableTasks.Num(); ++i)
        {
            RemainingTaskIndices.Add(i);
        }
        RemainingTaskCount = RemainingTaskIndices.Num();
        MARK_PROPERTY_DIRTY_FROM_NAME(UTaskComponent, RemainingTaskCount, this);
    }
}

void UTaskComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams PushParams;
    PushParams.bIsPushBased = true;
    PushParams.RepNotifyCondition = REPNOTIFY_OnChanged;

    DOREPLIFETIME_WITH_PARAMS_FAST(UTaskComponent, ActiveTask, PushParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(UTaskComponent, RemainingTaskCount, PushParams);
}

bool UTaskComponent::CanStartNewTask() const
{
    return ActiveTask.State != ETaskState::Active && RemainingTaskCount > 0;
}

bool UTaskComponent::GetTaskDefinitionByIndex(int32 Index, FTaskDefinition& OutDefinition) const
{
    if (AvailableTasks.IsValidIndex(Index))
    {
        OutDefinition = AvailableTasks[Index];
        return true;
    }
    return false;
}

bool UTaskComponent::StartRandomTask()
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !CanStartNewTask() || RemainingTaskIndices.Num() == 0)
    {
        return false;
    }

    AGameStateBase* GS = Cast<AGameStateBase>(GetOwner());
    const int32 PlayerCount = GS ? FMath::Max(1, GS->PlayerArray.Num()) : 1;

    // ڕێگری لە دووبارە هەڵبژاردنەوەی هەمان Taskـی Fail بوو ئەگەر دانەی تر هەبێت
    int32 ChosenIndex = RemainingTaskIndices[FMath::RandRange(0, RemainingTaskIndices.Num() - 1)];
    if (RemainingTaskIndices.Num() > 1 && ChosenIndex == LastFailedTaskIndex)
    {
        for (int32 Try = 0; Try < 3 && ChosenIndex == LastFailedTaskIndex; ++Try)
        {
            ChosenIndex = RemainingTaskIndices[FMath::RandRange(0, RemainingTaskIndices.Num() - 1)];
        }
    }
    LastFailedTaskIndex = INDEX_NONE;

    const FTaskDefinition& SelectedTask = AvailableTasks[ChosenIndex];
    const float ScaleMultiplier = 1.0f + 0.7f * static_cast<float>(PlayerCount - 1);
    const int32 ScaledTarget = FMath::Max(1, FMath::CeilToInt(static_cast<float>(FMath::Max(1, SelectedTask.BaseTargetAmount)) * ScaleMultiplier));

    ActiveTask.State = ETaskState::Active;
    ActiveTask.TaskIndex = ChosenIndex;
    ActiveTask.CurrentProgress = 0;
    ActiveTask.ScaledTargetAmount = ScaledTarget;

    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(TaskTimerHandle);

        if (SelectedTask.TimeLimitSeconds > 0.0f && GS)
        {
            ActiveTask.ServerEndTime = GS->GetServerWorldTimeSeconds() + SelectedTask.TimeLimitSeconds;
            World->GetTimerManager().SetTimer(
                TaskTimerHandle,
                this,
                &UTaskComponent::FailCurrentTask,
                SelectedTask.TimeLimitSeconds,
                false
            );
        }
        else
        {
            ActiveTask.ServerEndTime = 0.0f;
        }
    }

    MarkTaskDirtyAndNotify(true);
    return true;
}

float UTaskComponent::GetRemainingTime() const
{
    if (ActiveTask.State != ETaskState::Active) return 0.0f;

    FTaskDefinition Def;
    if (!GetTaskDefinitionByIndex(ActiveTask.TaskIndex, Def) || Def.TimeLimitSeconds <= 0.0f)
    {
        return 0.0f;
    }

    if (const AGameStateBase* GS = Cast<AGameStateBase>(GetOwner()))
    {
        return FMath::Max(0.0f, ActiveTask.ServerEndTime - GS->GetServerWorldTimeSeconds());
    }

    return 0.0f;
}

void UTaskComponent::NotifyZombieKilled(FName WeaponID, bool bIsMelee, bool bIsHeadshot)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || ActiveTask.State != ETaskState::Active) return;

    FTaskDefinition Def;
    if (!GetTaskDefinitionByIndex(ActiveTask.TaskIndex, Def)) return;

    switch (Def.TaskType)
    {
    case ETaskType::KillZombies:
        AdvanceProgress(1);
        break;
    case ETaskType::KillWithMelee:
        if (bIsMelee) AdvanceProgress(1);
        break;
    case ETaskType::KillHeadshots:
        if (bIsHeadshot) AdvanceProgress(1);
        break;
    case ETaskType::KillWithWeapon:
        if (!WeaponID.IsNone() && WeaponID == Def.RequiredWeaponID) AdvanceProgress(1);
        break;
    default:
        break;
    }
}

void UTaskComponent::NotifyPerkBought()
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || ActiveTask.State != ETaskState::Active) return;

    FTaskDefinition Def;
    if (GetTaskDefinitionByIndex(ActiveTask.TaskIndex, Def) && Def.TaskType == ETaskType::BuyPerks)
    {
        AdvanceProgress(1);
    }
}

void UTaskComponent::AdvanceProgress(int32 Amount)
{
    ActiveTask.CurrentProgress = FMath::Clamp(ActiveTask.CurrentProgress + Amount, 0, ActiveTask.ScaledTargetAmount);

    if (ActiveTask.CurrentProgress >= ActiveTask.ScaledTargetAmount)
    {
        CompleteCurrentTask();
    }
    else
    {
        MarkTaskDirtyAndNotify(false);
    }
}

void UTaskComponent::CompleteCurrentTask()
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(TaskTimerHandle);
    }

    const int32 CompletedIndex = ActiveTask.TaskIndex;
    ActiveTask.State = ETaskState::Completed;

    // سڕینەوەی Taskـەکە لە لیستی Runtime تا دووبارە نەبێتەوە
    RemainingTaskIndices.RemoveSingle(CompletedIndex);
    RemainingTaskCount = RemainingTaskIndices.Num();
    MARK_PROPERTY_DIRTY_FROM_NAME(UTaskComponent, RemainingTaskCount, this);

    FTaskDefinition Def;
    if (GetTaskDefinitionByIndex(CompletedIndex, Def))
    {
        if (AGameStateBase* GS = Cast<AGameStateBase>(GetOwner()))
        {
            for (APlayerState* PlayerState : GS->PlayerArray)
            {
                AHamaPlayerState* PS = Cast<AHamaPlayerState>(PlayerState);
                if (!PS) continue;

                if (Def.RewardType == ETaskRewardType::Money)
                {
                    PS->AddPoints(Def.RewardMoney);
                }
                else if (Def.RewardType == ETaskRewardType::SpawnWeapon && Def.RewardWeaponClass)
                {
                    if (APawn* PlayerPawn = PS->GetPawn())
                    {
                        if (UWorld* World = GetWorld())
                        {
                            const FVector SpawnLoc = PlayerPawn->GetActorLocation() + PlayerPawn->GetActorForwardVector() * 120.f + FVector(0.f, 0.f, 50.f);
                            FActorSpawnParameters SpawnParams;
                            SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;

                            World->SpawnActor<AActor>(Def.RewardWeaponClass, SpawnLoc, PlayerPawn->GetActorRotation(), SpawnParams);
                        }
                    }
                }
            }
        }
    }

    MarkTaskDirtyAndNotify(true);
}

void UTaskComponent::FailCurrentTask()
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || ActiveTask.State != ETaskState::Active) return;

    LastFailedTaskIndex = ActiveTask.TaskIndex;
    ActiveTask.State = ETaskState::Failed;

    MarkTaskDirtyAndNotify(true);
}

void UTaskComponent::MarkTaskDirtyAndNotify(bool bForceNetUpdate)
{
    MARK_PROPERTY_DIRTY_FROM_NAME(UTaskComponent, ActiveTask, this);
    if (bForceNetUpdate && GetOwner())
    {
        GetOwner()->ForceNetUpdate();
    }
    OnTaskUpdated.Broadcast(ActiveTask);
}

void UTaskComponent::OnRep_ActiveTask()
{
    OnTaskUpdated.Broadcast(ActiveTask);
}