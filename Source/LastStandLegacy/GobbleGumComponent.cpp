#include "GobbleGumComponent.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"
#include "GameFramework/Character.h"
#include "GobbleGumData.h"
#include "GobbleGumAction.h"
#include "LastStandLegacyGameState.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Kismet/GameplayStatics.h"
#include "TimerManager.h"
#include "GobbleGumAction_HappyHour.h"

UGobbleGumComponent::UGobbleGumComponent()
{
#if !UE_BUILD_SHIPPING
        PrimaryComponentTick.bCanEverTick = false;
        PrimaryComponentTick.TickInterval = 0.1f;
#else
        PrimaryComponentTick.bCanEverTick = false;
#endif
    SetIsReplicatedByDefault(true);
}

void UGobbleGumComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

#if !UE_BUILD_SHIPPING
    if (!GEngine || !GetOwner()) return;

    const bool bIsServer = GetOwner()->HasAuthority();
    TStringBuilder<256> DebugMsg;

    DebugMsg.Appendf(TEXT("[%s | %s] "),
        bIsServer ? TEXT("SERVER") : TEXT("CLIENT"),
        *GetOwner()->GetName());

    if (IsValid(CurrentActiveGum))
    {
        const bool bActionRunning = IsValid(ActiveActionInstance) && ActiveActionInstance->IsActionActive();

        if (bIsServer)
        {
            DebugMsg.Appendf(TEXT("Active Gum: 1 (%s) | Uses: %d | Running: %s"),
                *CurrentActiveGum->GetName(),
                RemainingUses,
                bActionRunning ? TEXT("YES") : TEXT("NO"));
        }
        else
        {
            DebugMsg.Appendf(TEXT("Active Gum: 1 (%s) | Uses: %d"),
                *CurrentActiveGum->GetName(),
                RemainingUses);
        }
    }
    else
    {
        DebugMsg.Append(TEXT("Active Gum: 0 (None)"));
    }

    const FColor TextColor = IsValid(CurrentActiveGum)
        ? (bIsServer ? FColor::Green : FColor::Cyan)
        : FColor::Silver;

    GEngine->AddOnScreenDebugMessage(
        static_cast<uint64>(GetUniqueID()),
        0.15f,
        TextColor,
        DebugMsg.ToString()
    );
#endif
}

void UGobbleGumComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams PushParams;
    PushParams.bIsPushBased = true;

    DOREPLIFETIME_WITH_PARAMS_FAST(UGobbleGumComponent, CurrentActiveGum, PushParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(UGobbleGumComponent, RemainingUses, PushParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(UGobbleGumComponent, PurchasesThisRound, PushParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(UGobbleGumComponent, bIsEatingGum, PushParams);

    PushParams.Condition = COND_OwnerOnly;
    DOREPLIFETIME_WITH_PARAMS_FAST(UGobbleGumComponent, bIsOverclockedCircuitActive, PushParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(UGobbleGumComponent, DeadEyeCount, PushParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(UGobbleGumComponent, StockOptionCount, PushParams);
}

void UGobbleGumComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(TimerHandle_EatGum);
    }

    if (GetOwner() && GetOwner()->HasAuthority())
    {
        UGobbleGumAction* ActionToStop = ActiveActionInstance;
        ActiveActionInstance = nullptr;
        CurrentActiveGum = nullptr;
        PendingGumToEat = nullptr;
        RemainingUses = 0;

        if (ActiveActionInstance)
        {
            ActiveActionInstance->DeactivateAction(Cast<ACharacter>(GetOwner()));
        }
    }

    Super::EndPlay(EndPlayReason);
}

void UGobbleGumComponent::IncrementPurchasesThisRound()
{
    if (GetOwner() && GetOwner()->HasAuthority())
    {
        PurchasesThisRound++;
        MARK_PROPERTY_DIRTY_FROM_NAME(UGobbleGumComponent, PurchasesThisRound, this);
    }
}

void UGobbleGumComponent::Server_OnNewRoundStarted()
{
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;

    // ١. سفرکردنەوەی ژمارەی کڕینەکان و گەڕاندنەوەی نرخ بۆ دۆخی ئاسایی لە خولی نوێدا
    if (PurchasesThisRound != 0)
    {
        PurchasesThisRound = 0;
        MARK_PROPERTY_DIRTY_FROM_NAME(UGobbleGumComponent, PurchasesThisRound, this);
    }

    // ٢. کەمکردنەوەی خول بۆ ئەو گەمانەی بەپێی Round کار دەکەن
    if (CurrentActiveGum && CurrentActiveGum->ActivationType == EGobbleGumActivationType::RoundBased)
    {
        if (RemainingUses > 0)
        {
            RemainingUses--;
            MARK_PROPERTY_DIRTY_FROM_NAME(UGobbleGumComponent, RemainingUses, this);

            if (ACharacter* OwnerChar = Cast<ACharacter>(GetOwner()))
            {
                if (OwnerChar->IsLocallyControlled())
                {
                    OnRep_RemainingUses();
                }
            }
        }

        if (RemainingUses == 0)
        {
            Server_ClearCurrentGum();
        }
    }
}

void UGobbleGumComponent::TryActivateCurrentGum()
{
    if (!CurrentActiveGum || RemainingUses == 0) return;

    const bool bCanManualTrigger = (CurrentActiveGum->ActivationType == EGobbleGumActivationType::Activated ||
        CurrentActiveGum->ActivationType == EGobbleGumActivationType::EventTriggered);
    if (!bCanManualTrigger) return;

    UWorld* World = GetWorld();
    if (!World) return;

    const float CurrentTime = World->GetTimeSeconds();
    if (LastClientRequestTime >= 0.0f && (CurrentTime - LastClientRequestTime < ActivationCooldown))
    {
        return;
    }
    LastClientRequestTime = CurrentTime;

    Server_ActivateCurrentGum();
}

void UGobbleGumComponent::Server_ActivateCurrentGum_Implementation()
{
    ACharacter* OwnerChar = Cast<ACharacter>(GetOwner());
    if (!OwnerChar || !CurrentActiveGum || RemainingUses == 0) return;

    UWorld* World = GetWorld();
    if (!World) return;

    const float CurrentTime = World->GetTimeSeconds();
    if (LastServerActivationTime >= 0.0f && (CurrentTime - LastServerActivationTime < ActivationCooldown))
    {
        return;
    }

    if (CurrentActiveGum->ActivationType == EGobbleGumActivationType::EventTriggered)
    {
        LastServerActivationTime = CurrentTime;
        if (ActiveActionInstance)
        {
            ActiveActionInstance->TriggerManualAction();
        }
        return;
    }

    // حاڵەتی دووەم: گەمە Activatedـە ئاسایییەکان
    if (CurrentActiveGum->ActivationType != EGobbleGumActivationType::Activated) return;
    if (ActiveActionInstance && ActiveActionInstance->IsActionActive()) return;

    LastServerActivationTime = CurrentTime;

    RemainingUses--;
    MARK_PROPERTY_DIRTY_FROM_NAME(UGobbleGumComponent, RemainingUses, this);

    if (OwnerChar->IsLocallyControlled())
    {
        OnRep_RemainingUses();
    }

    if (ActiveActionInstance)
    {
        ActiveActionInstance->ActivateAction(OwnerChar);
    }

    if (RemainingUses == 0 && (!ActiveActionInstance || !ActiveActionInstance->IsActionActive()))
    {
        Server_ClearCurrentGum();
    }
}

void UGobbleGumComponent::Server_SetCurrentGum(UGobbleGumData* NewGum)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !NewGum) return;

    ACharacter* OwnerChar = Cast<ACharacter>(GetOwner());
    if (!OwnerChar) return;

    UGobbleGumData* OldGum = CurrentActiveGum;
    const uint8 OldUses = RemainingUses;

    // سەرەتا پاککردنەوەی پۆینتەرەکان پێش DeactivateAction تا دووبارە OnRep و Consume ڕوونەدەن
    UGobbleGumAction* OldAction = ActiveActionInstance;
    ActiveActionInstance = nullptr;
    CurrentActiveGum = nullptr;

    if (IsValid(OldAction) && OldAction->IsActionActive())
    {
        OldAction->DeactivateAction(OwnerChar);
    }

    CurrentActiveGum = NewGum;

    if (NewGum->ActivationType == EGobbleGumActivationType::RoundBased)
    {
        RemainingUses = FMath::Max<uint8>(1, NewGum->DurationRounds);
    }
    else if (NewGum->ActivationType == EGobbleGumActivationType::Immediate)
    {
        RemainingUses = 0;
    }
    else
    {
        uint8 FinalUses = NewGum->MaxUses;

        if (NewGum->bOverrideUsesInSolo)
        {
            if (const UWorld* World = GetWorld())
            {
                if (const ALastStandLegacyGameState* GS = World->GetGameState<ALastStandLegacyGameState>())
                {
                    if (GS->bIsSoloMatch)
                    {
                        FinalUses = NewGum->SoloMaxUses;
                    }
                }
            }
        }

        RemainingUses = FMath::Max<uint8>(1, FinalUses);
    }

    if (NewGum->ActionLogic)
    {
        ActiveActionInstance = DuplicateObject<UGobbleGumAction>(NewGum->ActionLogic, this);
    }
    else
    {
        UE_LOG(LogTemp, Warning, TEXT("GobbleGum %s has no ActionLogic assigned!"), *NewGum->GetName());
    }

    if (NewGum->ActivationType == EGobbleGumActivationType::Immediate ||
        NewGum->ActivationType == EGobbleGumActivationType::RoundBased ||
        NewGum->ActivationType == EGobbleGumActivationType::EventTriggered)
    {
        if (ActiveActionInstance)
        {
            ActiveActionInstance->ActivateAction(OwnerChar);
        }

        if (NewGum->ActivationType == EGobbleGumActivationType::Immediate &&
            (!ActiveActionInstance || !ActiveActionInstance->IsActionActive()))
        {
            CurrentActiveGum = nullptr;
            ActiveActionInstance = nullptr;
            RemainingUses = 0;
        }
    }

    // Push-Model تەنیا کاتێک dirty دەکات کە ئەنجامی کۆتایی بە ڕاستی گۆڕابێت
    const bool bGumChanged = (CurrentActiveGum != OldGum);
    const bool bUsesChanged = (RemainingUses != OldUses);

    if (bGumChanged)
    {
        MARK_PROPERTY_DIRTY_FROM_NAME(UGobbleGumComponent, CurrentActiveGum, this);
    }
    if (bUsesChanged)
    {
        MARK_PROPERTY_DIRTY_FROM_NAME(UGobbleGumComponent, RemainingUses, this);
    }

    if (OwnerChar->IsLocallyControlled())
    {
        if (bGumChanged) OnRep_CurrentActiveGum();
        if (bUsesChanged) OnRep_RemainingUses();
    }
}

void UGobbleGumComponent::Server_OnActionEffectEnded(UGobbleGumAction* FinishedAction)
{
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;
    if (!IsValid(FinishedAction)) return;

    if (FinishedAction == ActiveActionInstance && RemainingUses == 0)
    {
        Server_ClearCurrentGum();
    }
}

void UGobbleGumComponent::Server_ClearCurrentGum()
{
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;

    const bool bGumChanged = (CurrentActiveGum != nullptr);
    const bool bUsesChanged = (RemainingUses != 0);

    if (!IsValid(ActiveActionInstance) && !bGumChanged && !bUsesChanged)
    {
        return;
    }

    ACharacter* OwnerChar = Cast<ACharacter>(GetOwner());

    UGobbleGumAction* ActionToStop = ActiveActionInstance;
    ActiveActionInstance = nullptr;
    CurrentActiveGum = nullptr;
    RemainingUses = 0;

    if (IsValid(ActionToStop) && ActionToStop->IsActionActive())
    {
        ActionToStop->DeactivateAction(OwnerChar);
    }

    if (bGumChanged)
    {
        MARK_PROPERTY_DIRTY_FROM_NAME(UGobbleGumComponent, CurrentActiveGum, this);
    }
    if (bUsesChanged)
    {
        MARK_PROPERTY_DIRTY_FROM_NAME(UGobbleGumComponent, RemainingUses, this);
    }

    if (OwnerChar && OwnerChar->IsLocallyControlled())
    {
        if (bGumChanged) OnRep_CurrentActiveGum();
        if (bUsesChanged) OnRep_RemainingUses();
    }
}

UGobbleGumData* UGobbleGumComponent::RollNextGumFromPack()
{
    if (EquippedGums.Num() == 0) return nullptr;

    if (RemainingDeck.Num() == 0)
    {
        for (UGobbleGumData* Gum : EquippedGums)
        {
            if (IsValid(Gum))
            {
                RemainingDeck.Add(Gum);
            }
        }
    }

    if (RemainingDeck.Num() == 0) return nullptr;

    const int32 PickIndex = FMath::RandRange(0, RemainingDeck.Num() - 1);
    UGobbleGumData* SelectedGum = RemainingDeck[PickIndex];

    RemainingDeck.RemoveAtSwap(PickIndex);

    return SelectedGum;
}

void UGobbleGumComponent::Server_StartEatingGum(UGobbleGumData* GumToEat)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !GumToEat) return;
    if (bIsEatingGum) return;

    Server_ClearCurrentGum();

    PendingGumToEat = GumToEat;
    bIsEatingGum = true;
    MARK_PROPERTY_DIRTY_FROM_NAME(UGobbleGumComponent, bIsEatingGum, this);

    if (ACharacter* OwnerChar = Cast<ACharacter>(GetOwner()))
    {
        if (OwnerChar->IsLocallyControlled())
        {
            OnRep_IsEatingGum();
        }
    }

    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(TimerHandle_EatGum);
        World->GetTimerManager().SetTimer(
            TimerHandle_EatGum,
            this,
            &UGobbleGumComponent::Server_FinishEatingGum,
            EatDuration,
            false
        );
    }
}

void UGobbleGumComponent::Server_FinishEatingGum()
{
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;

    bIsEatingGum = false;
    MARK_PROPERTY_DIRTY_FROM_NAME(UGobbleGumComponent, bIsEatingGum, this);

    if (ACharacter* OwnerChar = Cast<ACharacter>(GetOwner()))
    {
        if (OwnerChar->IsLocallyControlled())
        {
            OnRep_IsEatingGum();
        }
    }

    UGobbleGumData* EatenGum = PendingGumToEat;
    PendingGumToEat = nullptr;

    if (EatenGum)
    {
        Server_SetCurrentGum(EatenGum);
    }
}

void UGobbleGumComponent::Server_CancelEatingGum()
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !bIsEatingGum) return;

    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(TimerHandle_EatGum);
    }

    PendingGumToEat = nullptr;
    bIsEatingGum = false;
    MARK_PROPERTY_DIRTY_FROM_NAME(UGobbleGumComponent, bIsEatingGum, this);

    if (ACharacter* OwnerChar = Cast<ACharacter>(GetOwner()))
    {
        if (OwnerChar->IsLocallyControlled())
        {
            OnRep_IsEatingGum();
        }
    }
}

void UGobbleGumComponent::OnRep_IsEatingGum()
{
    ACharacter* OwnerChar = Cast<ACharacter>(GetOwner());
    if (!OwnerChar) return;

    USkeletalMeshComponent* CharMesh = OwnerChar->GetMesh();
    UAnimInstance* AnimInst = CharMesh ? CharMesh->GetAnimInstance() : nullptr;

    if (bIsEatingGum)
    {
        if (AnimInst && EatGumMontage)
        {
            AnimInst->Montage_Play(EatGumMontage);
        }

        if (EatGumSound)
        {
            UGameplayStatics::PlaySoundAtLocation(this, EatGumSound, OwnerChar->GetActorLocation());
        }
    }
    else
    {
        if (AnimInst && EatGumMontage && AnimInst->Montage_IsPlaying(EatGumMontage))
        {
            AnimInst->Montage_Stop(0.15f, EatGumMontage);
        }
    }
}

void UGobbleGumComponent::ModifyPointsMultiplier(float Factor)
{
    if (Factor <= 0.0f) return;
    PointsMultiplier = FMath::Max(1.0f, PointsMultiplier * Factor);
}

void UGobbleGumComponent::ModifyPreservePerksCount(int32 Delta)
{
    const int32 NewValue = FMath::Max(0, static_cast<int32>(PreservePerksCount) + Delta);
    PreservePerksCount = static_cast<uint8>(NewValue);
}

void UGobbleGumComponent::ModifyAutoUpgradeWallBuyCount(int32 Delta)
{
    const int32 NewValue = FMath::Max(0, static_cast<int32>(AutoUpgradeWallBuyCount) + Delta);
    AutoUpgradeWallBuyCount = static_cast<uint8>(NewValue);
}

void UGobbleGumComponent::ModifyAutoUpgradeBoxWeaponCount(int32 Delta)
{
    const int32 NewValue = FMath::Max(0, static_cast<int32>(AutoUpgradeBoxWeaponCount) + Delta);
    AutoUpgradeBoxWeaponCount = static_cast<uint8>(NewValue);
}

void UGobbleGumComponent::ModifyMeleeInstaKillCount(int32 Delta)
{
    const int32 NewValue = FMath::Max(0, static_cast<int32>(MeleeInstaKillCount) + Delta);
    MeleeInstaKillCount = static_cast<uint8>(NewValue);
}

void UGobbleGumComponent::ConsumeEventTriggeredGum()
{
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;
    if (!CurrentActiveGum || CurrentActiveGum->ActivationType != EGobbleGumActivationType::EventTriggered) return;

    if (RemainingUses > 0)
    {
        RemainingUses--;
        MARK_PROPERTY_DIRTY_FROM_NAME(UGobbleGumComponent, RemainingUses, this);

        if (ACharacter* OwnerChar = Cast<ACharacter>(GetOwner()))
        {
            if (OwnerChar->IsLocallyControlled())
            {
                OnRep_RemainingUses();
            }
        }
    }

    if (RemainingUses == 0)
    {
        Server_ClearCurrentGum();
    }
}

void UGobbleGumComponent::SetActiveHappyHourAction(UGobbleGumAction_HappyHour* NewAction)
{
    if (GetOwner() && GetOwner()->HasAuthority())
    {
        ActiveHappyHourAction = NewAction;
    }
}

void UGobbleGumComponent::ClearActiveHappyHourAction(UGobbleGumAction_HappyHour* ActionToClear)
{
    if (GetOwner() && GetOwner()->HasAuthority() && ActiveHappyHourAction.Get() == ActionToClear)
    {
        ActiveHappyHourAction.Reset();
    }
}

bool UGobbleGumComponent::TryTriggerHappyHourBonusPerk(FName PurchasedPerkID)
{
    if (!GetOwner() || !GetOwner()->HasAuthority()) return false;

    UGobbleGumAction_HappyHour* HappyHour = ActiveHappyHourAction.Get();
    if (!HappyHour) return false;

    AHama* OwnerPlayer = Cast<AHama>(GetOwner());
    if (!OwnerPlayer) return false;

    if (HappyHour->TryGrantRandomBonusPerk(OwnerPlayer, PurchasedPerkID))
    {
        ConsumeEventTriggeredGum();
        return true;
    }

    return false;
}

void UGobbleGumComponent::SetOverclockedCircuit(bool IsActive)
{
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;
    if (IsActive == bIsOverclockedCircuitActive) return;

    bIsOverclockedCircuitActive = IsActive;
    MARK_PROPERTY_DIRTY_FROM_NAME(UGobbleGumComponent, bIsOverclockedCircuitActive, this);
}

void UGobbleGumComponent::SetPointsMultiplier(float NewMultiplier)
{
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;
    PointsMultiplier = FMath::Max(0.1f, NewMultiplier);
}

void UGobbleGumComponent::ModifyDeadEyeCount(int32 Delta)
{
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;

    const int32 NewValue = FMath::Clamp(static_cast<int32>(DeadEyeCount) + Delta, 0, MAX_uint8);
    const uint8 NewByte = static_cast<uint8>(NewValue);

    if (DeadEyeCount != NewByte)
    {
        DeadEyeCount = NewByte;
        MARK_PROPERTY_DIRTY_FROM_NAME(UGobbleGumComponent, DeadEyeCount, this);
    }
}

void UGobbleGumComponent::ModifyStockOption(int32 Delta)
{
    const int32 NewValue = FMath::Max(0, static_cast<int32>(StockOptionCount) + Delta);
    StockOptionCount = static_cast<uint8>(NewValue);
    MARK_PROPERTY_DIRTY_FROM_NAME(UGobbleGumComponent, StockOptionCount, this);
}

void UGobbleGumComponent::ModifyWealthSharin(int32 Delta)
{
    const int32 NewValue = FMath::Max(0, static_cast<int32>(WealthSharinCount) + Delta);
    WealthSharinCount = static_cast<uint8>(NewValue);
}

void UGobbleGumComponent::ModifyMoneyShield(int32 Delta)
{
    const int32 NewValue = FMath::Max(0, static_cast<int32>(MoneyShieldCount) + Delta);
    MoneyShieldCount = static_cast<uint8>(NewValue);
}

void UGobbleGumComponent::OnRep_CurrentActiveGum()
{
    OnCurrentGumChanged.Broadcast(CurrentActiveGum);
}

void UGobbleGumComponent::OnRep_RemainingUses()
{
    OnUsesRemainingChanged.Broadcast(RemainingUses);
}