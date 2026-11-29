// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GobbleGumAction.h"
#include "GobbleGumAction_MoneyShield.generated.h"

/**
 * 
 */
UCLASS()
class LASTSTANDLEGACY_API UGobbleGumAction_MoneyShield : public UGobbleGumAction
{
	GENERATED_BODY()

public:
    UGobbleGumAction_MoneyShield();

    virtual void ActivateAction_Implementation(ACharacter* CharacterOwner) override;
    virtual void DeactivateAction_Implementation(ACharacter* CharacterOwner) override;

private:
    TWeakObjectPtr<UGobbleGumComponent> CachedGumComp;
    FTimerHandle MoneyShieldTimer;
	
};
