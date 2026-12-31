#pragma once

#include "CoreMinimal.h"
#include "GobbleGumAction.h"
#include "TimerManager.h"
#include "GobbleGumAction_ChronoRewind.generated.h"

class UHealthComponent;
class UGobbleGumComponent;
class ABaseWeapon;
class AHama;

USTRUCT()
struct FChronoSnapshot
{
    GENERATED_BODY()

    FVector Location = FVector::ZeroVector;
    FRotator ControlRotation = FRotator::ZeroRotator;
    float Health = 100.0f;

    TWeakObjectPtr<ABaseWeapon> WeaponActor;
    int32 ClipAmmo = 0;
    int32 ReserveAmmo = 0;
};

/**
 * Chrono Rewind: شوێن، خوێن و فیشەکی یاریزان دەگەڕێنێتەوە بۆ ٤ چرکە پێش ئێستا،
 * پاراستنی کاتی دەداتێ و زۆمبییە نزیکەکان لە شوێنی خۆیان Stun دەکات.
 */
UCLASS(Blueprintable, meta = (DisplayName = "GobbleGum Action: Chrono Rewind"))
class LASTSTANDLEGACY_API UGobbleGumAction_ChronoRewind : public UGobbleGumAction
{
    GENERATED_BODY()

public:
    UGobbleGumAction_ChronoRewind();

    virtual void ActivateAction_Implementation(ACharacter* CharacterOwner) override;
    virtual void DeactivateAction_Implementation(ACharacter* CharacterOwner) override;
    virtual void TriggerManualAction() override;

    UFUNCTION(BlueprintCallable, Category = "GobbleGum|ChronoRewind")
    void TriggerRewind();

protected:
    // هەر چەند چرکە جارێک دۆخی یاریزان تۆمار بکرێت
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GobbleGum|ChronoRewind", meta = (ClampMin = "0.25"))
    float RecordInterval = 0.5f;

    // ٩ خانە بە ماوەی ٠.٥ چرکە = گەڕانەوە بۆ ٤ چرکە پێش ئێستا
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GobbleGum|ChronoRewind", meta = (ClampMin = "2", ClampMax = "25"))
    int32 MaxSnapshots = 9;

    // بازنەی Stunکردنی زۆمبییەکان لە شوێنی دەرچوون و شوێنی گەڕانەوە
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GobbleGum|ChronoRewind", meta = (ClampMin = "50.0"))
    float StunRadius = 450.0f;

    // ماوەی Stunکردنی زۆمبییەکان لە شوێنی خۆیاندا
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GobbleGum|ChronoRewind", meta = (ClampMin = "0.2"))
    float StunDuration = 1.5f;

    // ماوەی پاراستنی یاریزان لە دامیج دوای تێلیپۆرت
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GobbleGum|ChronoRewind", meta = (ClampMin = "0.0"))
    float PostRewindInvulnerabilityDuration = 1.5f;

private:
    TWeakObjectPtr<ACharacter> CachedOwner;
    TWeakObjectPtr<AHama> CachedHama;
    TWeakObjectPtr<UHealthComponent> CachedHealthComponent;
    TWeakObjectPtr<UGobbleGumComponent> CachedGumComponent;

    TArray<FChronoSnapshot> Snapshots;
    FTimerHandle TimerHandle_Record;

    void RecordSnapshot();
    void StunNearbyZombies(UWorld* World, const FVector& Origin);
};