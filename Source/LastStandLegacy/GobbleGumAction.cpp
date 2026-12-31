#include "GobbleGumAction.h"
#include "GameFramework/Character.h"
#include "GobbleGumComponent.h"

UGobbleGumAction::UGobbleGumAction()
{
    bIsActive = false;
}

void UGobbleGumAction::ActivateAction_Implementation(ACharacter* CharacterOwner)
{
    bIsActive = true;
}

void UGobbleGumAction::DeactivateAction_Implementation(ACharacter* CharacterOwner)
{
    bIsActive = false;
}

void UGobbleGumAction::NotifyActionFinished(ACharacter* CharacterOwner)
{
    if (!bIsActive || !CharacterOwner || !CharacterOwner->HasAuthority()) return;

    DeactivateAction(CharacterOwner);

    UGobbleGumComponent* GumComp = GetTypedOuter<UGobbleGumComponent>();
    if (!GumComp)
    {
        GumComp = CharacterOwner->FindComponentByClass<UGobbleGumComponent>();
    }

    if (GumComp)
    {
        GumComp->Server_OnActionEffectEnded(this);
    }
}