#include "HealthComponent.h"
#include "Hama.h"
#include "HamaComponent.h"
#include "HamaPlayerController.h"
#include "HamaPlayerState.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"
#include "GameFramework/GameStateBase.h"
#include "LastStandLegacyGameMode.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "LastStandLegacyGameState.h"
#include "GobbleGumComponent.h"

UHealthComponent::UHealthComponent()
{
    PrimaryComponentTick.bCanEverTick = false;
    SetIsReplicatedByDefault(true);
}

void UHealthComponent::BeginPlay()
{
    Super::BeginPlay();

    OwnerCharacter = Cast<AHama>(GetOwner());
    if (OwnerCharacter)
    {
        OwnerComponent = OwnerCharacter->FindComponentByClass<UHamaComponent>();
    }
}

void UHealthComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(RegenerateHealthTimer);
        World->GetTimerManager().ClearTimer(DownTimerHandle);
        World->GetTimerManager().ClearTimer(QuickReviveTimerHandle);
    }

    Super::EndPlay(EndPlayReason);
}

void UHealthComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams SharedParams;
    SharedParams.bIsPushBased = true;
    SharedParams.Condition = COND_None;

    DOREPLIFETIME_WITH_PARAMS_FAST(UHealthComponent, bIsDowned, SharedParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(UHealthComponent, bIsBeingRevived, SharedParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(UHealthComponent, BleedOutEndTime, SharedParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(UHealthComponent, PausedBleedOutRemaining, SharedParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(UHealthComponent, SavedReviveProgress, SharedParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(UHealthComponent, ReviveStateChangeTime, SharedParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(UHealthComponent, ActiveReviveRate, SharedParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(UHealthComponent, BleedoutMultiplier, SharedParams);

    FDoRepLifetimeParams OwnerParams;
    OwnerParams.bIsPushBased = true;
    OwnerParams.Condition = COND_OwnerOnly;

    DOREPLIFETIME_WITH_PARAMS_FAST(UHealthComponent, CurrentHealth, OwnerParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(UHealthComponent, MaxHealth, OwnerParams);
}

float UHealthComponent::GetServerTime() const
{
    if (const UWorld* World = GetWorld())
    {
        if (const AGameStateBase* GS = World->GetGameState())
        {
            return GS->GetServerWorldTimeSeconds();
        }
        return World->GetTimeSeconds();
    }
    return 0.0f;
}

float UHealthComponent::GetBleedOutPercent() const
{
    const float EffectiveDeathTime = GetEffectiveDeathTime();
    if (!bIsDowned || EffectiveDeathTime <= 0.0f) return 0.0f;

    if (bIsBeingRevived && PausedBleedOutRemaining > 0.0f)
    {
        return FMath::Clamp(PausedBleedOutRemaining / EffectiveDeathTime, 0.0f, 1.0f);
    }

    const float Remaining = FMath::Max(0.0f, BleedOutEndTime - GetServerTime());
    return FMath::Clamp(Remaining / EffectiveDeathTime, 0.0f, 1.0f);
}

void UHealthComponent::SetBleedoutMultiplier(float NewMultiplier)
{
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;

    const float ClampedMultiplier = FMath::Max(0.1f, NewMultiplier);
    if (FMath::IsNearlyEqual(BleedoutMultiplier, ClampedMultiplier)) return;

    BleedoutMultiplier = ClampedMultiplier;
    MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, BleedoutMultiplier, this);
}

float UHealthComponent::GetActiveRevivePercent() const
{
    if (!bIsDowned) return 0.0f;

    const float Elapsed = FMath::Max(0.0f, GetServerTime() - ReviveStateChangeTime);

    if (bIsBeingRevived)
    {
        if (ActiveReviveRate <= 0.0f) return SavedReviveProgress;
        return FMath::Clamp(SavedReviveProgress + (Elapsed * ActiveReviveRate), 0.0f, 1.0f);
    }
    else if (SavedReviveProgress > 0.0f)
    {
        const float StandardDecayRate = (ReviveDecayTime > 0.0f) ? (1.0f / ReviveDecayTime) : 0.25f;
        return FMath::Clamp(SavedReviveProgress - (Elapsed * StandardDecayRate), 0.0f, 1.0f);
    }

    return 0.0f;
}

void UHealthComponent::OnRep_CurrentHealth(float OldHealth)
{
    if (CurrentHealth < OldHealth && OwnerCharacter && OwnerCharacter->IsLocallyControlled())
    {
        // OwnerCharacter->Client_ShowDamageIndicator();
    }
}

void UHealthComponent::OnRep_IsDowned()
{
    if (OwnerCharacter)
    {
        OwnerCharacter->HandleDownedStateClient(bIsDowned);
    }

    OnDownStateChanged.Broadcast(bIsDowned);
}

void UHealthComponent::OnRep_IsBeingRevived()
{
    const bool bIsRevivingOthers = OwnerCharacter ? (OwnerCharacter->ReviveTotalDuration > 0.0f && OwnerCharacter->ReviveEndTime > 0.0f) : false;
    OnReviveStateChanged.Broadcast(bIsBeingRevived, bIsRevivingOthers);
}

void UHealthComponent::SetBeingRevived(bool bState, AHama* InReviver, float InFullReviveDuration, bool bForceResetProgress)
{
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;
    if (bIsBeingRevived == bState && !bForceResetProgress) return;

    UWorld* World = GetWorld();
    const float ServerTime = GetServerTime();
    const float CurrentProgressSnapshot = bForceResetProgress ? 0.0f : GetActiveRevivePercent();

    const bool bOldBeingRevived = bIsBeingRevived;
    const float OldSavedProgress = SavedReviveProgress;
    const float OldStateChangeTime = ReviveStateChangeTime;
    const float OldReviveRate = ActiveReviveRate;

    bIsBeingRevived = bState;
    CurrentReviver = bState ? InReviver : nullptr;

    if (bForceResetProgress)
    {
        SavedReviveProgress = 0.0f;
        ReviveStateChangeTime = 0.0f;
        ActiveReviveRate = 0.0f;
    }
    else if (bState)
    {
        SavedReviveProgress = CurrentProgressSnapshot;
        ReviveStateChangeTime = ServerTime;
        ActiveReviveRate = (InFullReviveDuration > 0.0f) ? (1.0f / InFullReviveDuration) : 0.25f;

        if (World)
        {
            World->GetTimerManager().ClearTimer(DownTimerHandle);
        }

        const float NewPaused = FMath::Max(0.05f, BleedOutEndTime - ServerTime);
        if (!FMath::IsNearlyEqual(PausedBleedOutRemaining, NewPaused))
        {
            PausedBleedOutRemaining = NewPaused;
            MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, PausedBleedOutRemaining, this);
        }
    }
    else
    {
        SavedReviveProgress = CurrentProgressSnapshot;
        ReviveStateChangeTime = ServerTime;

        if (bIsDowned && OwnerCharacter && !OwnerCharacter->bIsDead && World)
        {
            const float RemainingBleedTime = (PausedBleedOutRemaining > 0.0f)
                ? PausedBleedOutRemaining
                : FMath::Max(0.0f, BleedOutEndTime - ServerTime);

            if (PausedBleedOutRemaining != 0.0f)
            {
                PausedBleedOutRemaining = 0.0f;
                MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, PausedBleedOutRemaining, this);
            }

            if (RemainingBleedTime <= 0.0f)
            {
                HandlePlayerDeath();
                return;
            }
            else
            {
                BleedOutEndTime = ServerTime + RemainingBleedTime;
                MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, BleedOutEndTime, this);
                World->GetTimerManager().SetTimer(DownTimerHandle, this, &UHealthComponent::HandlePlayerDeath, RemainingBleedTime, false);
            }
        }
    }

    if (bIsBeingRevived != bOldBeingRevived)
    {
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, bIsBeingRevived, this);
    }
    if (!FMath::IsNearlyEqual(SavedReviveProgress, OldSavedProgress))
    {
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, SavedReviveProgress, this);
    }
    if (!FMath::IsNearlyEqual(ReviveStateChangeTime, OldStateChangeTime))
    {
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, ReviveStateChangeTime, this);
    }
    if (!FMath::IsNearlyEqual(ActiveReviveRate, OldReviveRate))
    {
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, ActiveReviveRate, this);
    }

    if (OwnerCharacter && OwnerCharacter->IsLocallyControlled() && OwnerCharacter->GetNetMode() != NM_DedicatedServer)
    {
        OnRep_IsBeingRevived();
    }
}

void UHealthComponent::UpgradeHealth(float Amount)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || Amount <= 0.0f || (OwnerCharacter && OwnerCharacter->bIsDead))
    {
        return;
    }

    MaxHealth += Amount;
    MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, MaxHealth, this);

    if (!bIsDowned)
    {
        const float OldHealth = CurrentHealth;
        const float NewHealth = FMath::Clamp(CurrentHealth + Amount, 0.0f, MaxHealth);

        if (!FMath::IsNearlyEqual(OldHealth, NewHealth))
        {
            CurrentHealth = NewHealth;
            MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, CurrentHealth, this);

            if (CurrentHealth >= MaxHealth)
            {
                if (UWorld* World = GetWorld())
                {
                    World->GetTimerManager().ClearTimer(RegenerateHealthTimer);
                }
            }

            if (OwnerCharacter && OwnerCharacter->IsLocallyControlled() && OwnerCharacter->GetNetMode() != NM_DedicatedServer)
            {
                OnRep_CurrentHealth(OldHealth);
            }
        }
    }
}

void UHealthComponent::ApplyDamage(float Amount, AActor* DamageCauser)
{
    if (Amount <= 0.0f || !GetOwner() || !GetOwner()->HasAuthority() || bIsDowned || (OwnerCharacter && OwnerCharacter->bIsDead))
    {
        return;
    }

    if (NoDamageEndTime > 0.0f && GetServerTime() < NoDamageEndTime)
    {
        return;
    }

    UWorld* World = GetWorld();
    if (!World) return;

    World->GetTimerManager().ClearTimer(RegenerateHealthTimer);

    const float OldHealth = CurrentHealth;
    const float NewHealth = FMath::Clamp(CurrentHealth - Amount, 0.0f, MaxHealth);

    if (!FMath::IsNearlyEqual(OldHealth, NewHealth))
    {
        CurrentHealth = NewHealth;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, CurrentHealth, this);

        if (OwnerCharacter && OwnerCharacter->IsLocallyControlled() && OwnerCharacter->GetNetMode() != NM_DedicatedServer)
        {
            OnRep_CurrentHealth(OldHealth);
        }
    }

    if (CurrentHealth <= 0.0f)
    {
        if (OnPrePlayerDowned.IsBound() && OnPrePlayerDowned.Execute())
        {
            return;
        }

        DownPlayer();
    }
    else
    {
        World->GetTimerManager().SetTimer(
            RegenerateHealthTimer,
            this,
            &UHealthComponent::RegenerateHealth,
            HealthTickGenerate,
            true,
            HealthGenerateDelay
        );
    }
}

void UHealthComponent::RegenerateHealth()
{
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;

    if (bIsDowned || (OwnerCharacter && OwnerCharacter->bIsDead) || MaxHealth <= 0.0f)
    {
        if (UWorld* World = GetWorld())
        {
            World->GetTimerManager().ClearTimer(RegenerateHealthTimer);
        }
        return;
    }

    const float OldHealth = CurrentHealth;
    const float HealAmountPerTick = MaxHealth / 20.0f;
    float NewHealth = FMath::Min(CurrentHealth + HealAmountPerTick, MaxHealth);

    if (NewHealth >= MaxHealth)
    {
        NewHealth = MaxHealth;
        if (UWorld* World = GetWorld())
        {
            World->GetTimerManager().ClearTimer(RegenerateHealthTimer);
        }
    }

    if (!FMath::IsNearlyEqual(OldHealth, NewHealth))
    {
        CurrentHealth = NewHealth;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, CurrentHealth, this);

        if (OwnerCharacter && OwnerCharacter->IsLocallyControlled() && OwnerCharacter->GetNetMode() != NM_DedicatedServer)
        {
            OnRep_CurrentHealth(OldHealth);
        }
    }
}

void UHealthComponent::GrantNoDamage(float Duration)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || Duration <= 0.0f || (OwnerCharacter && OwnerCharacter->bIsDead))
    {
        return;
    }

    NoDamageEndTime = FMath::Max(NoDamageEndTime, GetServerTime() + Duration);
}

void UHealthComponent::SetMaxHealth(float NewMaxHealth, bool bUpdateCurrentHealth)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || (OwnerCharacter && OwnerCharacter->bIsDead))
    {
        return;
    }

    const float ClampedMax = FMath::Max(1.0f, NewMaxHealth);
    if (!FMath::IsNearlyEqual(MaxHealth, ClampedMax))
    {
        MaxHealth = ClampedMax;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, MaxHealth, this);
    }

    if (bIsDowned) return;

    const float OldHealth = CurrentHealth;
    const float TargetHealth = bUpdateCurrentHealth ? MaxHealth : FMath::Min(CurrentHealth, MaxHealth);

    if (TargetHealth >= MaxHealth)
    {
        if (UWorld* World = GetWorld())
        {
            World->GetTimerManager().ClearTimer(RegenerateHealthTimer);
        }
    }

    if (!FMath::IsNearlyEqual(OldHealth, TargetHealth))
    {
        CurrentHealth = TargetHealth;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, CurrentHealth, this);

        if (OwnerCharacter && OwnerCharacter->IsLocallyControlled() && OwnerCharacter->GetNetMode() != NM_DedicatedServer)
        {
            OnRep_CurrentHealth(OldHealth);
        }
    }
}

void UHealthComponent::RestoreFullHealth()
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || bIsDowned || (OwnerCharacter && OwnerCharacter->bIsDead))
    {
        return;
    }

    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(RegenerateHealthTimer);
    }

    const float OldHealth = CurrentHealth;
    if (FMath::IsNearlyEqual(OldHealth, MaxHealth)) return;

    CurrentHealth = MaxHealth;
    MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, CurrentHealth, this);

    if (OwnerCharacter && OwnerCharacter->IsLocallyControlled() && OwnerCharacter->GetNetMode() != NM_DedicatedServer)
    {
        OnRep_CurrentHealth(OldHealth);
    }
}

void UHealthComponent::RestoreHealthFromRewind(float TargetHealth)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || bIsDowned || (OwnerCharacter && OwnerCharacter->bIsDead))
    {
        return;
    }

    const float OldHealth = CurrentHealth;
    const float NewHealth = FMath::Clamp(FMath::Max(CurrentHealth, TargetHealth), 1.0f, MaxHealth);

    if (UWorld* World = GetWorld())
    {
        if (NewHealth >= MaxHealth)
        {
            World->GetTimerManager().ClearTimer(RegenerateHealthTimer);
        }
        else if (!World->GetTimerManager().IsTimerActive(RegenerateHealthTimer))
        {
            World->GetTimerManager().SetTimer(
                RegenerateHealthTimer,
                this,
                &UHealthComponent::RegenerateHealth,
                HealthTickGenerate,
                true,
                HealthGenerateDelay
            );
        }
    }

    if (FMath::IsNearlyEqual(OldHealth, NewHealth))
    {
        return;
    }

    CurrentHealth = NewHealth;
    MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, CurrentHealth, this);

    if (OwnerCharacter && OwnerCharacter->IsLocallyControlled() && OwnerCharacter->GetNetMode() != NM_DedicatedServer)
    {
        OnRep_CurrentHealth(OldHealth);
    }
}

void UHealthComponent::DownPlayer()
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || bIsDowned || (OwnerCharacter && OwnerCharacter->bIsDead))
    {
        return;
    }

    UWorld* World = GetWorld();
    if (!World) return;

    bIsDowned = true;
    MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, bIsDowned, this);

    if (OwnerCharacter)
    {
        OwnerCharacter->CancelReviveInternal();
    }

    if (OwnerComponent)
    {
        OwnerComponent->SetDowned(true);
    }

    SetBeingRevived(false, nullptr, 0.0f, true);

    if (CurrentHealth != 0.0f)
    {
        const float OldHealth = CurrentHealth;
        CurrentHealth = 0.0f;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, CurrentHealth, this);

        if (OwnerCharacter && OwnerCharacter->IsLocallyControlled() && OwnerCharacter->GetNetMode() != NM_DedicatedServer)
        {
            OnRep_CurrentHealth(OldHealth);
        }
    }

    bool bCanSoloRevive = false;
    bool bIsSoloMatch = false;

    if (ALastStandLegacyGameState* GS = World->GetGameState<ALastStandLegacyGameState>())
    {
        bIsSoloMatch = GS->bIsSoloMatch;
        if (bIsSoloMatch && OwnerCharacter && OwnerCharacter->HasQuickRevive())
        {
            bCanSoloRevive = true;
        }
    }

    if (OwnerCharacter)
    {
        OwnerCharacter->OnPlayerDowned();
    }

    FTimerManager& TM = World->GetTimerManager();
    TM.ClearTimer(RegenerateHealthTimer);
    TM.ClearTimer(DownTimerHandle);
    TM.ClearTimer(QuickReviveTimerHandle);

    // لە سۆڵۆی بێ QuickRevive ڕاستەوخۆ دەمرێت تا EquipDownedWeapon بە بێ‌سوود کار نەکات
    if (bIsSoloMatch && !bCanSoloRevive)
    {
        HandlePlayerDeath();
        return;
    }

    // پێش Broadcast(true) تا لەسەر Host/Solo لەسەر چەکە کۆنەکە کار بکات نەک چەکی Downed
    if (OwnerCharacter && OwnerCharacter->IsLocallyControlled() && OwnerCharacter->GetNetMode() != NM_DedicatedServer)
    {
        OwnerCharacter->HandleDownedStateClient(true);
    }

    OnDownStateChanged.Broadcast(true);

    if (bIsSoloMatch && bCanSoloRevive)
    {
        const float SafeSoloReviveTime = FMath::Max(0.1f, SoloReviveTime);
        BleedOutEndTime = GetServerTime() + SafeSoloReviveTime;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, BleedOutEndTime, this);

        SetBeingRevived(true, OwnerCharacter, SafeSoloReviveTime, false);
        TM.SetTimer(QuickReviveTimerHandle, this, &UHealthComponent::Revive, SafeSoloReviveTime, false);
        return;
    }

    const float EffectiveDeathTime = FMath::Max(0.1f, GetEffectiveDeathTime());
    BleedOutEndTime = GetServerTime() + EffectiveDeathTime;
    MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, BleedOutEndTime, this);

    if (PausedBleedOutRemaining != 0.0f)
    {
        PausedBleedOutRemaining = 0.0f;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, PausedBleedOutRemaining, this);
    }

    TM.SetTimer(DownTimerHandle, this, &UHealthComponent::HandlePlayerDeath, EffectiveDeathTime, false);

    if (ALastStandLegacyGameMode* GM = World->GetAuthGameMode<ALastStandLegacyGameMode>())
    {
        GM->CheckGameOverCondition();
    }
}

void UHealthComponent::Revive()
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !bIsDowned || (OwnerCharacter && OwnerCharacter->bIsDead))
    {
        return;
    }

    if (UWorld* World = GetWorld())
    {
        FTimerManager& TM = World->GetTimerManager();
        TM.ClearTimer(DownTimerHandle);
        TM.ClearTimer(QuickReviveTimerHandle);
        TM.ClearTimer(RegenerateHealthTimer);
    }

    bIsDowned = false;
    MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, bIsDowned, this);

    if (BleedOutEndTime != 0.0f)
    {
        BleedOutEndTime = 0.0f;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, BleedOutEndTime, this);
    }
    if (PausedBleedOutRemaining != 0.0f)
    {
        PausedBleedOutRemaining = 0.0f;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, PausedBleedOutRemaining, this);
    }

    SetBeingRevived(false, nullptr, 0.0f, true);

    if (OwnerComponent)
    {
        OwnerComponent->SetDowned(false);
    }

    OnDownStateChanged.Broadcast(false);

    if (OwnerCharacter)
    {
        OwnerCharacter->OnPlayerRevived();
    }

    const float OldHealth = CurrentHealth;
    if (!FMath::IsNearlyEqual(OldHealth, MaxHealth))
    {
        CurrentHealth = MaxHealth;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, CurrentHealth, this);
    }

    if (OwnerCharacter && OwnerCharacter->IsLocallyControlled() && OwnerCharacter->GetNetMode() != NM_DedicatedServer)
    {
        OwnerCharacter->HandleDownedStateClient(false);
        OnRep_CurrentHealth(OldHealth);
    }
}

void UHealthComponent::HandlePlayerDeath()
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !OwnerCharacter || OwnerCharacter->bIsDead)
    {
        return;
    }

    if (bIsBeingRevived && CurrentReviver.IsValid() && !CurrentReviver->bIsDead)
    {
        return;
    }

    const bool bWasBeingRevived = bIsBeingRevived;
    const bool bWasDowned = bIsDowned;

    // ڕاستەوخۆ دۆخی ڕیڤایڤ، بلیدئاوت و داون پاک دەکەینەوە بێ بانگکردنی SetBeingRevived (ڕێگری لە recursion و تایمەری بێ‌سوود)
    if (bIsBeingRevived)
    {
        bIsBeingRevived = false;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, bIsBeingRevived, this);
    }
    CurrentReviver = nullptr;

    if (SavedReviveProgress != 0.0f)
    {
        SavedReviveProgress = 0.0f;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, SavedReviveProgress, this);
    }
    if (ReviveStateChangeTime != 0.0f)
    {
        ReviveStateChangeTime = 0.0f;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, ReviveStateChangeTime, this);
    }
    if (ActiveReviveRate != 0.0f)
    {
        ActiveReviveRate = 0.0f;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, ActiveReviveRate, this);
    }
    if (BleedOutEndTime != 0.0f)
    {
        BleedOutEndTime = 0.0f;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, BleedOutEndTime, this);
    }
    if (PausedBleedOutRemaining != 0.0f)
    {
        PausedBleedOutRemaining = 0.0f;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, PausedBleedOutRemaining, this);
    }
    if (bIsDowned)
    {
        bIsDowned = false;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, bIsDowned, this);
    }

    if (OwnerComponent)
    {
        OwnerComponent->SetDowned(false);
    }

    if (AHamaPlayerState* PS = OwnerCharacter->GetPlayerState<AHamaPlayerState>())
    {
        if (PS->IsLegacyKeeperArmed())
        {
            PS->SaveLoadoutForLegacyKeeper(OwnerCharacter->GetWeaponsForLegacyKeeper());

            if (UGobbleGumComponent* GumComp = OwnerCharacter->GetGobbleGumComponent())
            {
                GumComp->ConsumeEventTriggeredGum();
            }
        }
    }

    if (CurrentHealth != 0.0f)
    {
        const float OldHealth = CurrentHealth;
        CurrentHealth = 0.0f;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHealthComponent, CurrentHealth, this);

        if (OwnerCharacter->IsLocallyControlled() && OwnerCharacter->GetNetMode() != NM_DedicatedServer)
        {
            OnRep_CurrentHealth(OldHealth);
        }
    }

    // دەبێت پێش OnDownStateChanged.Broadcast(false) بێت تا RestorePreDownWeapon لە مردندا کار نەکات
    OwnerCharacter->SetIsDead(true);

    if (bWasBeingRevived && OwnerCharacter->IsLocallyControlled() && OwnerCharacter->GetNetMode() != NM_DedicatedServer)
    {
        OnRep_IsBeingRevived();
    }

    if (bWasDowned)
    {
        OnDownStateChanged.Broadcast(false);
    }

    UWorld* World = GetWorld();
    if (World)
    {
        FTimerManager& TM = World->GetTimerManager();
        TM.ClearTimer(QuickReviveTimerHandle);
        TM.ClearTimer(DownTimerHandle);
        TM.ClearTimer(RegenerateHealthTimer);
    }

    OwnerCharacter->SetActorEnableCollision(false);
    if (UCharacterMovementComponent* MoveComp = OwnerCharacter->GetCharacterMovement())
    {
        MoveComp->StopMovementImmediately();
        MoveComp->DisableMovement();
    }

    OnDeath.Broadcast();

    AHamaPlayerController* HamaPC = Cast<AHamaPlayerController>(OwnerCharacter->GetController());

    OwnerCharacter->SetLifeSpan(3.0f);

    if (HamaPC)
    {
        HamaPC->OnOwnerDied();
    }

    if (World)
    {
        if (ALastStandLegacyGameMode* GM = World->GetAuthGameMode<ALastStandLegacyGameMode>())
        {
            GM->CheckGameOverCondition();
        }
    }
}