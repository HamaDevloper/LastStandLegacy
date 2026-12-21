#include "HamaMainWidget.h"
#include "Hama.h"
#include "CommonActionWidget.h"
#include "LastStandLegacyGameState.h"
#include "CommonTextBlock.h"
#include "Components/Image.h"
#include "Components/Border.h"
#include "HamaPlayerState.h"
#include "HealthComponent.h"
#include "BaseWeapon.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Blueprint/WidgetTree.h"
#include "Animation/WidgetAnimation.h"
#include "Components/ProgressBar.h"
#include "ThrowableComponent.h"

#define LOCTEXT_NAMESPACE "HamaMainWidget"

// -------------------------------------------------------------------------
// Initialization & Bindings
// -------------------------------------------------------------------------

void UHamaMainWidget::NativeConstruct()
{
    Super::NativeConstruct();

    if (PowerImage)
    {
        PowerImage->SetVisibility(ESlateVisibility::Collapsed);
    }

    if (PowerUpAnim)
    {
        PowerUpAnimDelegate.BindDynamic(this, &UHamaMainWidget::OnPowerUpAnimFinished);
    }

    if (TaskContainer)
    {
        TaskContainer->SetVisibility(ESlateVisibility::Collapsed);
    }

    if (ReviveProgressBar)
    {
        CachedReviveMID = ReviveProgressBar->GetDynamicMaterial();
        if (CachedReviveMID)
        {
            CachedReviveMID->SetScalarParameterValue(TEXT("Percent"), 0.0f);
        }
    }

    if (GrenadeContainer) GrenadeContainer->ClearChildren();
    if (MonkeyContainer) MonkeyContainer->ClearChildren();
    GrenadeImagePool.Empty();
    MonkeyImagePool.Empty();

    if (PerkContainer && PerkImagePool.Num() == 0)
    {
        PerkContainer->ClearChildren();

        for (int32 i = 0; i < MaxPerkSlots; ++i)
        {
            UImage* NewPerkImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass());
            if (NewPerkImage)
            {
                NewPerkImage->SetVisibility(ESlateVisibility::Collapsed);

                if (UHorizontalBoxSlot* PerkSlot = PerkContainer->AddChildToHorizontalBox(NewPerkImage))
                {
                    PerkSlot->SetPadding(FMargin(4.0f, 0.0f, 4.0f, 0.0f));
                    PerkSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
                    PerkSlot->SetVerticalAlignment(EVerticalAlignment::VAlign_Center);
                    PerkSlot->SetHorizontalAlignment(EHorizontalAlignment::HAlign_Center);
                }

                PerkImagePool.Add(NewPerkImage);
            }
        }
    }
}

void UHamaMainWidget::BindCharacter(AHama* InHama)
{
    if (CachedHamaChar.Get() == InHama) return;

    if (CachedHamaChar.IsValid())
    {
        if (UThrowableComponent* OldThrowableComp = CachedHamaChar->FindComponentByClass<UThrowableComponent>())
        {
            OldThrowableComp->OnThrowableCountChanged.Unbind();
        }

        if (UHealthComponent* OldHealthComp = CachedHamaChar->FindComponentByClass<UHealthComponent>())
        {
            OldHealthComp->OnReviveStateChanged.RemoveAll(this);
            OldHealthComp->OnDownStateChanged.RemoveAll(this);
        }

        CachedHamaChar->OnAmmoUpdateEvent.Unbind();
        CachedHamaChar->OnInteractUpdateEvent.Unbind();
        CachedHamaChar->OnCrosshairUpdateEvent.Unbind();
        CachedHamaChar->OnPerksChangedEvent.Unbind();
        CachedHamaChar->OnPersonalPowerUpAcquiredDelegate.RemoveAll(this);
    }

    ResetReviveUI();
    CachedHamaChar = InHama;

    if (!CachedHamaChar.IsValid()) return;

    CachedHamaChar->OnAmmoUpdateEvent.BindUObject(this, &UHamaMainWidget::HandleAmmoUpdate);
    CachedHamaChar->OnInteractUpdateEvent.BindUObject(this, &UHamaMainWidget::HandleInteractUpdate);
    CachedHamaChar->OnCrosshairUpdateEvent.BindUObject(this, &UHamaMainWidget::HandleCrosshairUpdate);
    CachedHamaChar->OnPerksChangedEvent.BindUObject(this, &UHamaMainWidget::HandlePerksUpdate);
    CachedHamaChar->OnPersonalPowerUpAcquiredDelegate.AddUObject(this, &UHamaMainWidget::ShowPowerMessage);

    if (UThrowableComponent* ThrowableComp = CachedHamaChar->FindComponentByClass<UThrowableComponent>())
    {
        ThrowableComp->OnThrowableCountChanged.BindUObject(this, &UHamaMainWidget::HandleThrowableCountUpdate);

        EnsureThrowablePoolSize(GrenadeContainer, GrenadeImagePool, GrenadeIconTexture, ThrowableComp->GetMaxGrenadeCount());
        EnsureThrowablePoolSize(MonkeyContainer, MonkeyImagePool, MonkeyIconTexture, ThrowableComp->GetMaxMonkeyCount());

        HandleThrowableCountUpdate(ThrowableComp->GetCurrentMonkeyCount(), ThrowableComp->GetCurrentGrenadeCount());
    }

    if (UHealthComponent* HealthComp = CachedHamaChar->FindComponentByClass<UHealthComponent>())
    {
        HealthComp->OnDownStateChanged.AddUObject(this, &UHamaMainWidget::HandleDownStateChanged);
        HealthComp->OnReviveStateChanged.AddUObject(this, &UHamaMainWidget::HandleReviveStateChanged);
    }

    HandlePerksUpdate(CachedHamaChar->GetOwnedPerks());

    ABaseWeapon* CurrentWep = CachedHamaChar->GetCurrentWeapon();
    if (CurrentWep)
    {
        CurrentWep->OnAmmoChanged.BindUObject(this, &UHamaMainWidget::HandleAmmoUpdate);
        HandleAmmoUpdate(CurrentWep->GetCurrentAmmo(), CurrentWep->GetReserveAmmo());
    }
    else
    {
        HandleAmmoUpdate(0, 0);
    }
}

void UHamaMainWidget::BindPlayerState(AHamaPlayerState* InPlayerState)
{
    if (CachedHamaPS.Get() == InPlayerState) return;

    if (CachedHamaPS.IsValid())
    {
        CachedHamaPS->OnPointsChanged.Unbind();
        CachedHamaPS->OnKillsChanged.Unbind();
        CachedHamaPS->OnDownsChanged.Unbind();
        CachedHamaPS->OnRevivesChanged.Unbind();
    }

    CachedHamaPS = InPlayerState;

    if (!CachedHamaPS.IsValid()) return;

    CachedHamaPS->OnPointsChanged.BindUObject(this, &UHamaMainWidget::HandlePointsUpdate);
    CachedHamaPS->OnKillsChanged.BindUObject(this, &UHamaMainWidget::HandleKillsUpdate);
    CachedHamaPS->OnDownsChanged.BindUObject(this, &UHamaMainWidget::HandleDownsUpdate);
    CachedHamaPS->OnRevivesChanged.BindUObject(this, &UHamaMainWidget::HandleRevivedUpdate);

    HandlePointsUpdate(CachedHamaPS->GetPoints());
    HandleKillsUpdate(CachedHamaPS->GetKills());

    if (PingText && GetWorld() && !GetWorld()->GetTimerManager().IsTimerActive(PingUpdateTimer))
    {
        GetWorld()->GetTimerManager().SetTimer(PingUpdateTimer, this, &UHamaMainWidget::UpdatePingDisplay, 1.0f, true);
        UpdatePingDisplay();
    }
}

void UHamaMainWidget::BindGameState(ALastStandLegacyGameState* InGameState)
{
    if (CachedGameState.Get() == InGameState) return;

    if (CachedGameState.IsValid())
    {
        CachedGameState->OnRoundChangedDelegate.RemoveAll(this);
        CachedGameState->OnPowerUpAnnouncedDelegate.RemoveAll(this);

        if (UTaskComponent* OldTaskComp = CachedGameState->GetTaskComponent())
        {
            OldTaskComp->OnTaskUpdated.RemoveDynamic(this, &UHamaMainWidget::HandleTaskUpdated);
        }
    }

    CachedGameState = InGameState;

    if (!CachedGameState.IsValid()) return;

    CachedGameState->OnRoundChangedDelegate.AddUObject(this, &UHamaMainWidget::HandleRoundUpdate);
    CachedGameState->OnPowerUpAnnouncedDelegate.AddUObject(this, &UHamaMainWidget::ShowPowerMessage);

    if (UTaskComponent* TaskComp = CachedGameState->GetTaskComponent())
    {
        TaskComp->OnTaskUpdated.AddDynamic(this, &UHamaMainWidget::HandleTaskUpdated);
        HandleTaskUpdated(TaskComp->GetActiveTask());
    }

    HandleRoundUpdate(CachedGameState->GetCurrentRound());
}

// -------------------------------------------------------------------------
// Event Handlers
// -------------------------------------------------------------------------

static const FNumberFormattingOptions NoGroupingOptions = FNumberFormattingOptions().SetUseGrouping(false);

void UHamaMainWidget::HandlePointsUpdate(int32 NewPoints)
{
    if (Points)
    {
        static const FText PointsFormatPattern = LOCTEXT("PointsFormat", "${0}");
        const FText FormattedNumber = FText::AsNumber(NewPoints, &NoGroupingOptions);
        Points->SetText(FText::Format(PointsFormatPattern, FormattedNumber));
    }

    const int32 Delta = NewPoints - LastKnownPoints;
    LastKnownPoints = NewPoints;

    if (Delta != 0 && PointsDeltaText)
    {
        const bool bIsGain = (Delta > 0);
        const int32 AbsDelta = FMath::Abs(Delta);

        static const FText GainFormat = LOCTEXT("PointsGainFormat", "+{0}");
        static const FText LoseFormat = LOCTEXT("PointsLoseFormat", "-{0}");

        const FText FormattedDelta = FText::AsNumber(AbsDelta, &NoGroupingOptions);
        PointsDeltaText->SetText(FText::Format(bIsGain ? GainFormat : LoseFormat, FormattedDelta));
        PointsDeltaText->SetColorAndOpacity(FSlateColor(bIsGain ? GainPointsColor : LosePointsColor));
        PointsDeltaText->SetVisibility(ESlateVisibility::HitTestInvisible);

        if (PointsDeltaAnim)
        {
            PlayAnimation(PointsDeltaAnim, 0.0f, 1, EUMGSequencePlayMode::Forward, 1.0f);
        }
    }
}

void UHamaMainWidget::HandleKillsUpdate(int32 NewKills)
{
    if (Kills)
    {
        Kills->SetText(FText::AsNumber(NewKills, &NoGroupingOptions));
    }
}

void UHamaMainWidget::HandleDownsUpdate(int32 NewPoints)
{
    if (DownText)
    {
        DownText->SetText(FText::AsNumber(NewPoints, &NoGroupingOptions));
    }
}

void UHamaMainWidget::HandleRevivedUpdate(int32 NewRevived)
{
    if (RevivesText)
    {
        RevivesText->SetText(FText::AsNumber(NewRevived, &NoGroupingOptions));
    }
}

void UHamaMainWidget::HandleRoundUpdate(int32 NewRound)
{
    if (Round)
    {
        Round->SetText(FText::AsNumber(NewRound, &NoGroupingOptions));
    }
}

void UHamaMainWidget::HandleAmmoUpdate(int32 CurrentAmmo, int32 ReserveAmmo)
{
    if (!Ammo) return;

    if (!CachedHamaChar.IsValid() || !CachedHamaChar->GetCurrentWeapon())
    {
        Ammo->SetText(FText::GetEmpty());
        if (AmmoWarningText)
        {
            Ammo->SetVisibility(ESlateVisibility::Collapsed);
            AmmoWarningText->SetVisibility(ESlateVisibility::Collapsed);
        }
        return;
    }

    Ammo->SetVisibility(ESlateVisibility::HitTestInvisible);

    if (CachedHamaChar->GetDeathMachine())
    {
        static const FText InfinityText = LOCTEXT("InfinityAmmo", "\u221E / \u221E");
        Ammo->SetText(InfinityText);

        if (AmmoWarningText) AmmoWarningText->SetVisibility(ESlateVisibility::Collapsed);
        return;
    }

    ABaseWeapon* CurrentWeapon = CachedHamaChar->GetCurrentWeapon();

    const FText CurrentText = FText::AsNumber(CurrentAmmo, &NoGroupingOptions);
    const FText ReserveText = FText::AsNumber(ReserveAmmo, &NoGroupingOptions);

    if (CurrentWeapon->IsAkimbo())
    {
        const FText LeftText = FText::AsNumber(CurrentWeapon->GetLeftCurrentAmmo(), &NoGroupingOptions);
        static const FText AkimboAmmoPattern = LOCTEXT("AkimboAmmoFormat", "{0} | {1} / {2}");
        Ammo->SetText(FText::Format(AkimboAmmoPattern, LeftText, CurrentText, ReserveText));
    }
    else
    {
        static const FText AmmoFormatPattern = LOCTEXT("AmmoFormat", "{0} / {1}");
        Ammo->SetText(FText::Format(AmmoFormatPattern, CurrentText, ReserveText));
    }

    if (AmmoWarningText)
    {
        const bool bIsAkimbo = CurrentWeapon->IsAkimbo();
        const int32 TotalInClips = bIsAkimbo ? (CurrentAmmo + CurrentWeapon->GetLeftCurrentAmmo()) : CurrentAmmo;
        const int32 MaxClipSize = bIsAkimbo ? (CurrentWeapon->GetMaxClipAmmo() * 2) : CurrentWeapon->GetMaxClipAmmo();
        const int32 LowAmmoThreshold = FMath::RoundToInt(MaxClipSize * 0.25f);

        if (TotalInClips == 0 && ReserveAmmo <= 0)
        {
            static const FText NoAmmoText = LOCTEXT("NoAmmo", "NO AMMO");
            AmmoWarningText->SetText(NoAmmoText);
            AmmoWarningText->SetVisibility(ESlateVisibility::HitTestInvisible);
        }
        else if (TotalInClips == 0 && ReserveAmmo > 0)
        {
            static const FText ReloadText = LOCTEXT("ReloadAmmo", "RELOAD");
            AmmoWarningText->SetText(ReloadText);
            AmmoWarningText->SetVisibility(ESlateVisibility::HitTestInvisible);
        }
        else if (TotalInClips <= LowAmmoThreshold)
        {
            static const FText LowAmmoText = LOCTEXT("LowAmmo", "LOW AMMO!");
            AmmoWarningText->SetText(LowAmmoText);
            AmmoWarningText->SetVisibility(ESlateVisibility::HitTestInvisible);
        }
        else
        {
            AmmoWarningText->SetVisibility(ESlateVisibility::Collapsed);
        }
    }
}

void UHamaMainWidget::HandleInteractUpdate(const FText& Message)
{
    UE_LOG(LogTemp, Warning, TEXT("Interact Msg: %s"), *Message.ToString());
    if (!InteractText) return;

    if (Message.IsEmpty())
    {
        if (InteractText->GetVisibility() != ESlateVisibility::Collapsed)
        {
            if (InteractBorder) InteractBorder->SetVisibility(ESlateVisibility::Collapsed);
            InteractText->SetVisibility(ESlateVisibility::Collapsed);
        }
    }
    else
    {
        if (!InteractText->GetText().EqualTo(Message))
        {
            InteractText->SetText(Message);
        }

        if (InteractText->GetVisibility() != ESlateVisibility::HitTestInvisible)
        {
            if (InteractBorder) InteractBorder->SetVisibility(ESlateVisibility::HitTestInvisible);
            InteractText->SetVisibility(ESlateVisibility::HitTestInvisible);
        }
    }
}

void UHamaMainWidget::HandleCrosshairUpdate(bool bIsAimingAtEnemy)
{
    if (CrosshairImage)
    {
        CrosshairImage->SetColorAndOpacity(bIsAimingAtEnemy ? FLinearColor::Red : FLinearColor::White);
    }
}

void UHamaMainWidget::UpdatePingDisplay()
{
    if (!CachedHamaPS.IsValid() || !PingText) return;

    const int32 PingValue = FMath::RoundToInt(CachedHamaPS->GetPingInMilliseconds());
    if (PingValue == LastDisplayedPing)
    {
        return;
    }
    LastDisplayedPing = PingValue;

    const FText FormattedPing = FText::AsNumber(PingValue, &NoGroupingOptions);
    PingText->SetText(FText::Format(LOCTEXT("PingFormat", "{0} ms"), FormattedPing));

    const int32 CurrentTier = (PingValue > 150) ? 2 : (PingValue > 80 ? 1 : 0);
    if (CurrentTier != LastPingTier)
    {
        LastPingTier = CurrentTier;
        const FLinearColor Color = (CurrentTier == 2) ? FLinearColor::Red
            : (CurrentTier == 1) ? FLinearColor::Yellow
            : FLinearColor::Green;
        PingText->SetColorAndOpacity(Color);
    }
}

void UHamaMainWidget::ShowPowerMessage(EPowerUpType PowerUpType)
{
    if (!PowerImage || !PowerUpAnim) return;

    const TObjectPtr<UTexture2D>* FoundIcon = PowerUpIcons.Find(PowerUpType);
    if (!FoundIcon || !(*FoundIcon)) return;

    UWorld* World = GetWorld();
    if (!World) return;

    World->GetTimerManager().ClearTimer(PowerImageHideTimer);

    StopAnimation(PowerUpAnim);

    PowerImage->SetBrushFromTexture(*FoundIcon);
    PowerImage->SetRenderOpacity(1.0f);
    PowerImage->SetVisibility(ESlateVisibility::HitTestInvisible);

    PlayAnimation(PowerUpAnim, 0.0f, 1, EUMGSequencePlayMode::Forward, 1.0f, false);

    const float Duration = FMath::Max(PowerUpAnim->GetEndTime() - PowerUpAnim->GetStartTime(), 0.05f);
    World->GetTimerManager().SetTimer(PowerImageHideTimer, this, &UHamaMainWidget::OnPowerUpAnimFinished, Duration, false);
}

void UHamaMainWidget::OnPowerUpAnimFinished()
{
    if (PowerImage)
    {
        PowerImage->SetVisibility(ESlateVisibility::Collapsed);
    }
}

void UHamaMainWidget::HandlePerksUpdate(const TArray<FName>& CurrentPerks)
{
    if (!PerkContainer || PerkImagePool.Num() == 0) return;

    const FVector2D DesiredPerkSize(Perksize, Perksize);
    const int32 NumOwnedPerks = CurrentPerks.Num();

    for (int32 i = 0; i < PerkImagePool.Num(); ++i)
    {
        UImage* PerkSlotImage = PerkImagePool[i];
        if (!PerkSlotImage) continue;

        if (i < NumOwnedPerks)
        {
            const FName& PerkID = CurrentPerks[NumOwnedPerks - 1 - i];

            if (const TObjectPtr<UTexture2D>* FoundTexture = PerkIcons.Find(PerkID))
            {
                if (*FoundTexture)
                {
                    FSlateBrush PerkBrush;
                    PerkBrush.SetResourceObject(*FoundTexture);
                    PerkBrush.ImageSize = DesiredPerkSize;

                    PerkSlotImage->SetBrush(PerkBrush);
                    PerkSlotImage->SetDesiredSizeOverride(DesiredPerkSize);
                    PerkSlotImage->SetVisibility(ESlateVisibility::HitTestInvisible);
                    continue;
                }
            }
        }

        PerkSlotImage->SetVisibility(ESlateVisibility::Collapsed);
    }
}

void UHamaMainWidget::EnsureThrowablePoolSize(UHorizontalBox* Container, TArray<TObjectPtr<UImage>>& Pool, UTexture2D* IconTexture, int32 TargetSize)
{
    if (!Container || TargetSize <= 0) return;

    if (Pool.Num() == 0)
    {
        Container->ClearChildren();
    }

    while (Pool.Num() < TargetSize)
    {
        UImage* NewImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass());
        if (!NewImage) break;

        NewImage->SetVisibility(ESlateVisibility::Collapsed);

        if (IconTexture)
        {
            FSlateBrush Brush;
            Brush.SetResourceObject(IconTexture);
            Brush.ImageSize = ThrowableIconSize;
            NewImage->SetBrush(Brush);
        }

        if (UHorizontalBoxSlot* NewSlot = Container->AddChildToHorizontalBox(NewImage))
        {
            NewSlot->SetPadding(FMargin(2.0f, 0.0f, 2.0f, 0.0f));
            NewSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
            NewSlot->SetVerticalAlignment(EVerticalAlignment::VAlign_Center);
        }

        Pool.Add(NewImage);
    }
}

void UHamaMainWidget::HandleThrowableCountUpdate(int32 MonkeyCount, int32 GrenadeCount)
{
    UE_LOG(LogTemp, Warning, TEXT("UI Update -> Monkey: %d | Grenade: %d"), MonkeyCount, GrenadeCount);

    const int32 TotalGrenades = GrenadeImagePool.Num();
    for (int32 i = 0; i < TotalGrenades; ++i)
    {
        if (UImage* GrenadeImg = GrenadeImagePool[i])
        {
            const bool bShouldShow = (i >= (TotalGrenades - GrenadeCount));
            GrenadeImg->SetVisibility(bShouldShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Hidden);
        }
    }

    const int32 TotalMonkeys = MonkeyImagePool.Num();
    for (int32 i = 0; i < TotalMonkeys; ++i)
    {
        if (UImage* MonkeyImg = MonkeyImagePool[i])
        {
            const bool bShouldShow = (i >= (TotalMonkeys - MonkeyCount));
            MonkeyImg->SetVisibility(bShouldShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Hidden);
        }
    }
}

void UHamaMainWidget::HandleReviveProgressUpdate(float Percent)
{
    if (CachedReviveMID)
    {
        CachedReviveMID->SetScalarParameterValue(TEXT("Percent"), Percent);
    }

    if (ReviveProgressBar && ReviveProgressBar->GetVisibility() != ESlateVisibility::HitTestInvisible)
    {
        ReviveProgressBar->SetVisibility(ESlateVisibility::HitTestInvisible);
    }

    if (ReviveText && ReviveText->GetVisibility() != ESlateVisibility::HitTestInvisible)
    {
        const bool bIsBeingRevived = (CachedHamaChar.IsValid() && CachedHamaChar->HealthComponent)
            ? CachedHamaChar->HealthComponent->IsBeingRevived()
            : false;

        ReviveText->SetText(bIsBeingRevived
            ? NSLOCTEXT("ReviveUI", "BeingRevived", "BEING REVIVED...")
            : NSLOCTEXT("ReviveUI", "Reviving", "REVIVING..."));
        ReviveText->SetVisibility(ESlateVisibility::HitTestInvisible);
    }
}

void UHamaMainWidget::HandleReviveStateChanged(bool bIsBeingRevived, bool bIsRevivingOthers)
{
    UWorld* World = GetWorld();
    if (!CachedHamaChar.IsValid() || !CachedHamaChar->HealthComponent || !World)
    {
        ResetReviveUI();
        return;
    }

    UHealthComponent* HealthComp = CachedHamaChar->HealthComponent;
    const float CurrentDownedProgress = HealthComp->GetActiveRevivePercent();
    const bool bHasActiveDecay = (!bIsBeingRevived && CurrentDownedProgress > 0.0f);
    const bool bShouldShowUI = bIsRevivingOthers || bIsBeingRevived || bHasActiveDecay;

    if (bShouldShowUI)
    {
        if (ReviveText)
        {
            if (bIsRevivingOthers)
            {
                ReviveText->SetText(NSLOCTEXT("ReviveUI", "RevivingText", "REVIVING..."));
                ReviveText->SetVisibility(ESlateVisibility::HitTestInvisible);
            }
            else if (bIsBeingRevived)
            {
                ReviveText->SetText(NSLOCTEXT("ReviveUI", "BeingRevivedText", "BEING REVIVED..."));
                ReviveText->SetVisibility(ESlateVisibility::HitTestInvisible);
            }
            else
            {
                ReviveText->SetVisibility(ESlateVisibility::Collapsed);
            }
        }

        if (ReviveProgressBar)
        {
            ReviveProgressBar->SetVisibility(ESlateVisibility::HitTestInvisible);
        }

        if (ReviveCenterIcon)
        {
            ReviveCenterIcon->SetVisibility(ESlateVisibility::HitTestInvisible);
        }

        NativeUpdateReviveProgress();

        if (!World->GetTimerManager().IsTimerActive(UIUpdateTimerHandle))
        {
            World->GetTimerManager().SetTimer(
                UIUpdateTimerHandle,
                this,
                &UHamaMainWidget::NativeUpdateReviveProgress,
                0.02f,
                true
            );
        }
    }
    else
    {
        ResetReviveUI();
    }
}

void UHamaMainWidget::NativeUpdateReviveProgress()
{
    UWorld* World = GetWorld();
    if (!CachedHamaChar.IsValid() || !CachedHamaChar->HealthComponent || !World)
    {
        ResetReviveUI();
        return;
    }

    UHealthComponent* HealthComp = CachedHamaChar->HealthComponent;

    const bool bIsRevivingOthers = (CachedHamaChar->ReviveTotalDuration > 0.0f && CachedHamaChar->ReviveEndTime > 0.0f);
    const bool bIsBeingRevived = HealthComp->IsBeingRevived();
    const float DownedProgress = HealthComp->GetActiveRevivePercent();

    float CurrentPercent = 0.0f;

    const float ServerTime = CachedGameState.IsValid()
        ? CachedGameState->GetServerWorldTimeSeconds()
        : World->GetTimeSeconds();

    if (bIsRevivingOthers)
    {
        const float Remaining = FMath::Max(0.0f, CachedHamaChar->ReviveEndTime - ServerTime);
        CurrentPercent = 1.0f - FMath::Clamp(Remaining / CachedHamaChar->ReviveTotalDuration, 0.0f, 1.0f);
    }
    else if (bIsBeingRevived || DownedProgress > 0.0f)
    {
        CurrentPercent = DownedProgress;
    }
    else
    {
        ResetReviveUI();
        return;
    }

    if (CachedReviveMID)
    {
        CachedReviveMID->SetScalarParameterValue(TEXT("Percent"), CurrentPercent);
    }
}

void UHamaMainWidget::HandleDownStateChanged(bool bIsDowned)
{
    if (!CachedHamaChar.IsValid() || !CachedHamaChar->HealthComponent)
    {
        ResetReviveUI();
        return;
    }

    const bool bIsRevivingOthers = (CachedHamaChar->ReviveTotalDuration > 0.0f && CachedHamaChar->ReviveEndTime > 0.0f);
    HandleReviveStateChanged(CachedHamaChar->HealthComponent->IsBeingRevived(), bIsRevivingOthers);
}

void UHamaMainWidget::ResetReviveUI()
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(UIUpdateTimerHandle);
    }

    if (CachedReviveMID)
    {
        CachedReviveMID->SetScalarParameterValue(TEXT("Percent"), 0.0f);
    }

    if (ReviveProgressBar)
    {
        ReviveProgressBar->SetVisibility(ESlateVisibility::Collapsed);
    }

    if (ReviveCenterIcon)
    {
        ReviveCenterIcon->SetVisibility(ESlateVisibility::Collapsed);
    }

    if (ReviveText)
    {
        ReviveText->SetVisibility(ESlateVisibility::Collapsed);
    }
}

void UHamaMainWidget::HandleTaskUpdated(const FActiveTaskState& NewTaskState)
{
    if (!TaskContainer) return;

    UWorld* World = GetWorld();
    if (World)
    {
        World->GetTimerManager().ClearTimer(TaskHideTimer);
    }

    switch (NewTaskState.State)
    {
    case ETaskState::Idle:
        if (World) World->GetTimerManager().ClearTimer(TaskCountdownTimer);
        TaskContainer->SetVisibility(ESlateVisibility::Collapsed);
        break;

    case ETaskState::Active:
    {
        TaskContainer->SetVisibility(ESlateVisibility::HitTestInvisible);

        UTaskComponent* TaskComp = CachedGameState.IsValid() ? CachedGameState->GetTaskComponent() : nullptr;
        FTaskDefinition Def;
        const bool bHasDef = TaskComp && TaskComp->GetTaskDefinitionByIndex(NewTaskState.TaskIndex, Def);

        if (TaskDescriptionText && bHasDef)
        {
            TaskDescriptionText->SetText(Def.TaskDescription);
        }

        if (TaskProgressText)
        {
            static const FText ProgressFormat = LOCTEXT("TaskProgressFormat", "{0} / {1}");
            TaskProgressText->SetText(FText::Format(
                ProgressFormat,
                FText::AsNumber(NewTaskState.CurrentProgress, &NoGroupingOptions),
                FText::AsNumber(NewTaskState.ScaledTargetAmount, &NoGroupingOptions)
            ));
        }

        if (bHasDef && Def.TimeLimitSeconds > 0.0f && World)
        {
            if (TaskTimerText) TaskTimerText->SetVisibility(ESlateVisibility::HitTestInvisible);
            UpdateTaskTimerDisplay();

            if (!World->GetTimerManager().IsTimerActive(TaskCountdownTimer))
            {
                World->GetTimerManager().SetTimer(TaskCountdownTimer, this, &UHamaMainWidget::UpdateTaskTimerDisplay, 0.25f, true);
            }
        }
        else
        {
            if (World) World->GetTimerManager().ClearTimer(TaskCountdownTimer);
            if (TaskTimerText) TaskTimerText->SetVisibility(ESlateVisibility::Collapsed);
        }
        break;
    }

    case ETaskState::Completed:
        if (World) World->GetTimerManager().ClearTimer(TaskCountdownTimer);
        if (TaskTimerText) TaskTimerText->SetVisibility(ESlateVisibility::Collapsed);
        if (TaskProgressText) TaskProgressText->SetText(FText::GetEmpty());
        if (TaskDescriptionText) TaskDescriptionText->SetText(LOCTEXT("TaskCompletedMsg", "TASK COMPLETED!"));

        TaskContainer->SetVisibility(ESlateVisibility::HitTestInvisible);
        if (World) World->GetTimerManager().SetTimer(TaskHideTimer, this, &UHamaMainWidget::HideTaskBox, 3.0f, false);
        break;

    case ETaskState::Failed:
        if (World) World->GetTimerManager().ClearTimer(TaskCountdownTimer);
        if (TaskTimerText) TaskTimerText->SetVisibility(ESlateVisibility::Collapsed);
        if (TaskProgressText) TaskProgressText->SetText(FText::GetEmpty());
        if (TaskDescriptionText) TaskDescriptionText->SetText(LOCTEXT("TaskFailedMsg", "TASK FAILED!"));

        TaskContainer->SetVisibility(ESlateVisibility::HitTestInvisible);
        if (World) World->GetTimerManager().SetTimer(TaskHideTimer, this, &UHamaMainWidget::HideTaskBox, 3.0f, false);
        break;
    }
}

void UHamaMainWidget::UpdateTaskTimerDisplay()
{
    if (!TaskTimerText || !CachedGameState.IsValid()) return;

    if (UTaskComponent* TaskComp = CachedGameState->GetTaskComponent())
    {
        const int32 TotalSeconds = FMath::CeilToInt(TaskComp->GetRemainingTime());
        const int32 Minutes = TotalSeconds / 60;
        const int32 Seconds = TotalSeconds % 60;

        TaskTimerText->SetText(FText::FromString(FString::Printf(TEXT("%02d:%02d"), Minutes, Seconds)));
    }
}

void UHamaMainWidget::HideTaskBox()
{
    if (TaskContainer)
    {
        TaskContainer->SetVisibility(ESlateVisibility::Collapsed);
    }
}

void UHamaMainWidget::UnbindAllEvents()
{
    ResetReviveUI();

    LastKnownPoints = 0;

    if (CachedHamaChar.IsValid())
    {
        if (UThrowableComponent* ThrowableComp = CachedHamaChar->FindComponentByClass<UThrowableComponent>())
        {
            ThrowableComp->OnThrowableCountChanged.Unbind();
        }

        if (UHealthComponent* HealthComp = CachedHamaChar->FindComponentByClass<UHealthComponent>())
        {
            HealthComp->OnReviveStateChanged.RemoveAll(this);
            HealthComp->OnDownStateChanged.RemoveAll(this);
        }

        CachedHamaChar->OnAmmoUpdateEvent.Unbind();
        CachedHamaChar->OnInteractUpdateEvent.Unbind();
        CachedHamaChar->OnCrosshairUpdateEvent.Unbind();
        CachedHamaChar->OnPerksChangedEvent.Unbind();
        CachedHamaChar->OnPersonalPowerUpAcquiredDelegate.RemoveAll(this);
    }
    CachedHamaChar.Reset();

    if (CachedHamaPS.IsValid())
    {
        CachedHamaPS->OnPointsChanged.Unbind();
        CachedHamaPS->OnKillsChanged.Unbind();
        CachedHamaPS->OnDownsChanged.Unbind();
        CachedHamaPS->OnRevivesChanged.Unbind();
    }
    CachedHamaPS.Reset();

    if (CachedGameState.IsValid())
    {
        CachedGameState->OnRoundChangedDelegate.RemoveAll(this);
        CachedGameState->OnPowerUpAnnouncedDelegate.RemoveAll(this);
    }

    if (UTaskComponent* TaskComp = CachedGameState->GetTaskComponent())
    {
        TaskComp->OnTaskUpdated.RemoveDynamic(this, &UHamaMainWidget::HandleTaskUpdated);
    }

    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(TaskCountdownTimer);
        World->GetTimerManager().ClearTimer(TaskHideTimer);
    }

    CachedGameState.Reset();
}

void UHamaMainWidget::NativeDestruct()
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(PingUpdateTimer);
        World->GetTimerManager().ClearTimer(PowerImageHideTimer);
        World->GetTimerManager().ClearTimer(UIUpdateTimerHandle);
        World->GetTimerManager().ClearTimer(TaskCountdownTimer);
        World->GetTimerManager().ClearTimer(TaskHideTimer);
    }

    UnbindAllEvents();

    Super::NativeDestruct();
}

#undef LOCTEXT_NAMESPACE