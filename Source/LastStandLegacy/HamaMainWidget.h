#pragma once

#include "CoreMinimal.h"
#include "CommonUserWidget.h" 
#include "LastStandLegacyTypes.h"
#include "TaskComponent.h"
#include "HamaMainWidget.generated.h"

class UCommonTextBlock;
class UCommonActionWidget;
class UImage;
class UHorizontalBox;
class UWidgetAnimation;
class UMaterialInstanceDynamic;
class AHama;
class AHamaPlayerState;
class ALastStandLegacyGameState;
class UBorder;

UCLASS(Abstract, BlueprintType, Blueprintable)
class LASTSTANDLEGACY_API UHamaMainWidget : public UCommonUserWidget
{
    GENERATED_BODY()

public:
    void BindCharacter(AHama* InHama);
    void BindPlayerState(AHamaPlayerState* InPlayerState);
    void BindGameState(ALastStandLegacyGameState* InGameState);
    void UnbindAllEvents();

protected:
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> Points;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> Kills;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> Round;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> Ammo;

    UPROPERTY(meta = (BindWidget)) 
    TObjectPtr<UBorder> InteractBorder;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> InteractText;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> AmmoWarningText;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> PingText;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> ReviveText;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> DownText;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UCommonTextBlock> RevivesText;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCommonActionWidget> InteractActionWidget;

    // --- Images & Visuals ---
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UImage> CrosshairImage;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UImage> ReviveProgressBar;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UImage> ReviveCenterIcon;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UImage> PowerImage;

    // --- Containers ---
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UHorizontalBox> PerkContainer;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UHorizontalBox> GrenadeContainer;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UHorizontalBox> MonkeyContainer;

    // --- Animations ---
    UPROPERTY(Transient, meta = (BindWidgetAnimOptional))
    TObjectPtr<UWidgetAnimation> ReviveAnim;

    UPROPERTY(Transient, meta = (BindWidgetAnimOptional))
    TObjectPtr<UWidgetAnimation> PowerUpAnim;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UWidget> TaskContainer;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> TaskDescriptionText;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> TaskProgressText;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> TaskTimerText;

    // --- Configuration Data ---
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "UI | PowerUps")
    TMap<EPowerUpType, TObjectPtr<UTexture2D>> PowerUpIcons;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "UI | Perks")
    TMap<FName, TObjectPtr<UTexture2D>> PerkIcons;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "UI | Perks")
    float Perksize = 128.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "UI | Perks")
    int32 MaxPerkSlots = 8;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "UI | Throwables")
    TObjectPtr<UTexture2D> GrenadeIconTexture;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "UI | Throwables")
    TObjectPtr<UTexture2D> MonkeyIconTexture;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "UI | Throwables")
    FVector2D ThrowableIconSize = FVector2D(32.0f, 32.0f);

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> PointsDeltaText;

    // لە بەشی Animations زیادی بکە
    UPROPERTY(Transient, meta = (BindWidgetAnimOptional))
    TObjectPtr<UWidgetAnimation> PointsDeltaAnim;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "UI | Points")
    FLinearColor GainPointsColor = FLinearColor(1.0f, 0.85f, 0.0f, 1.0f); // زەرد/ئاڵتوونی وەک CoD

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "UI | Points")
    FLinearColor LosePointsColor = FLinearColor(0.9f, 0.1f, 0.1f, 1.0f);

private:
    int32 LastKnownPoints = 0;

public:
    // --- Event Handlers ---
    UFUNCTION()
    void HandleAmmoUpdate(int32 CurrentAmmo, int32 LeftCurrentAmmo, int32 ReserveAmmo);

    UFUNCTION()
    void HandleInteractUpdate(const FText& Message);

    UFUNCTION()
    void HandleCrosshairUpdate(bool bIsAimingAtEnemy);

    UFUNCTION()
    void HandlePointsUpdate(int32 NewPoints);

    UFUNCTION()
    void HandleKillsUpdate(int32 NewKills);

    UFUNCTION()
    void HandleDownsUpdate(int32 NewPoints);

    UFUNCTION()
    void HandleRevivedUpdate(int32 NewRevived);

    UFUNCTION()
    void HandleRoundUpdate(int32 NewRound);

    UFUNCTION()
    void ShowPowerMessage(EPowerUpType PowerUpType);

    UFUNCTION()
    void UpdatePingDisplay();

    UFUNCTION()
    void OnPowerUpAnimFinished();

    UFUNCTION()
    void HandlePerksUpdate(const TArray<FName>& CurrentPerks);

    UFUNCTION()
    void NativeUpdateReviveProgress();

    UFUNCTION()
    void HandleDownStateChanged(bool bIsDowned);

    UFUNCTION()
    void ResetReviveUI();

    UFUNCTION()
    void HandleThrowableCountUpdate(int32 NewMonkeyCount, int32 NewGrenadeCount);

    UFUNCTION()
    void HandleTaskUpdated(const FActiveTaskState& NewTaskState);

private:
    void EnsureThrowablePoolSize(UHorizontalBox* Container, TArray<TObjectPtr<UImage>>& Pool, UTexture2D* IconTexture, int32 TargetSize);

    UPROPERTY()
    TWeakObjectPtr<AHama> CachedHamaChar;

    UPROPERTY()
    TWeakObjectPtr<AHamaPlayerState> CachedHamaPS;

    UPROPERTY()
    TWeakObjectPtr<ALastStandLegacyGameState> CachedGameState;

    UPROPERTY()
    TObjectPtr<UMaterialInstanceDynamic> CachedReviveMID = nullptr;

    UPROPERTY()
    TArray<TObjectPtr<UImage>> PerkImagePool;

    UPROPERTY()
    TArray<TObjectPtr<UImage>> GrenadeImagePool;

    UPROPERTY()
    TArray<TObjectPtr<UImage>> MonkeyImagePool;

    FTimerHandle PingUpdateTimer;
    FTimerHandle PowerImageHideTimer;
    FTimerHandle UIUpdateTimerHandle;

    FWidgetAnimationDynamicEvent PowerUpAnimDelegate;

    UFUNCTION()
    void HandleReviveProgressUpdate(float Percent);

    UFUNCTION()
    void HandleReviveStateChanged(bool bIsBeingRevived, bool bIsRevivingOthers);

    FTimerHandle TaskCountdownTimer;
    FTimerHandle TaskHideTimer;

    void UpdateTaskTimerDisplay();
    void HideTaskBox();

private:
    int32 LastDisplayedPing = -1;
    int32 LastPingTier = -1;
};