// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GobbleGumAction.h"
#include "GobbleGumAction_StockOption.generated.h"

class UGobbleGumComponent;
/**
 * 
 */
UCLASS()
class LASTSTANDLEGACY_API UGobbleGumAction_StockOption : public UGobbleGumAction
{
	GENERATED_BODY()

public:

    UGobbleGumAction_StockOption();
    virtual void ActivateAction_Implementation(ACharacter* CharacterOwner) override;
    virtual void DeactivateAction_Implementation(ACharacter* CharacterOwner) override;

private:
    TWeakObjectPtr<UGobbleGumComponent> CachedGumComp;
    FTimerHandle StockOptionTimer;
};
