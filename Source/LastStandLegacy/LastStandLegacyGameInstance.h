// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Engine/GameInstance.h"
#include "LastStandLegacyGameInstance.generated.h"

/**
 * 
 */
UCLASS()
class LASTSTANDLEGACY_API ULastStandLegacyGameInstance : public UGameInstance
{
	GENERATED_BODY()

protected:
    virtual void Init() override;
	
};
