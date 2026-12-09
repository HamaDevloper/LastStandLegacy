#include "GobbleGumAction_WealthSharin.h"
#include "GobbleGumComponent.h"

UGobbleGumAction_WealthSharin::UGobbleGumAction_WealthSharin()
{
}

void UGobbleGumAction_WealthSharin::ActivateAction_Implementation(ACharacter* CharacterOwner)
{
    if (!CharacterOwner || !CharacterOwner->HasAuthority()) return;

    UWorld* World = GetWorld();
    UGobbleGumComponent* Gum = CharacterOwner->FindComponentByClass<UGobbleGumComponent>();
    if (!World || !Gum) return;

    CachedGumComp = Gum;

    const bool bWasActive = bIsActive;
    Super::ActivateAction_Implementation(CharacterOwner);
    if (!bWasActive) Gum->ModifyWealthSharin(1);

    World->GetTimerManager().ClearTimer(WealthSharinTimer);

    TWeakObjectPtr<ACharacter> WeakCharacter(CharacterOwner);
    const float GumDuration = 120.0f;
    World->GetTimerManager().SetTimer(
        WealthSharinTimer,
        FTimerDelegate::CreateWeakLambda(this, [this, WeakCharacter]()
            {
                if (ACharacter* Char = WeakCharacter.Get())
                {
                    NotifyActionFinished(Char);
                }
            }),
        GumDuration,
        false
    );
}

void UGobbleGumAction_WealthSharin::DeactivateAction_Implementation(ACharacter* CharacterOwner)
{
    if (!bIsActive || !CharacterOwner) return;

    Super::DeactivateAction_Implementation(CharacterOwner);

    if (CharacterOwner->HasAuthority())
    {
        if (UWorld* World = CharacterOwner->GetWorld())
        {
            World->GetTimerManager().ClearTimer(WealthSharinTimer);
        }

        UGobbleGumComponent* GumComp = CachedGumComp.Get();
        if (!GumComp)
        {
            GumComp = CharacterOwner->FindComponentByClass<UGobbleGumComponent>();
        }

        if (IsValid(GumComp))
        {
            GumComp->ModifyWealthSharin(-1);
            GumComp->ConsumeEventTriggeredGum();
        }
    }
}