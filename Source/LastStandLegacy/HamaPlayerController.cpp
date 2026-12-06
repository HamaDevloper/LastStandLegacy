#include "HamaPlayerController.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedInputSubsystemInterface.h"
#include "InputMappingContext.h"
#include "Hama.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "LastStandLegacyGameState.h"
#include "HamaPlayerState.h"
#include "HamaMainWidget.h"
#include "RecoilComponent.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "Algo/Sort.h"
#include "GameFramework/InputDeviceSubsystem.h"

#define USE_STEAM_INPUT 1

#if USE_STEAM_INPUT
#include "steam/steam_api.h"
#endif

AHamaPlayerController::AHamaPlayerController()
{
    RecoilComponent = CreateDefaultSubobject<URecoilComponent>(TEXT("RecoilComponent"));
    LastClientSwitchTime = -100.0f;
    LastServerSwitchTime = -100.0f;
}

void AHamaPlayerController::SetupInputComponent()
{
    Super::SetupInputComponent();

    if (InputComponent)
    {
        FInputKeyBinding& AnyKeyBinding = InputComponent->BindKey(EKeys::AnyKey, IE_Pressed, this, &AHamaPlayerController::HandleAnyKeyPressed);
        AnyKeyBinding.bConsumeInput = false;
        AnyKeyBinding.bExecuteWhenPaused = true;
    }

    if (UEnhancedInputComponent* EnhancedInput = CastChecked<UEnhancedInputComponent>(InputComponent))
    {
        if (SpectateNextAction)
        {
            EnhancedInput->BindAction(SpectateNextAction, ETriggerEvent::Started, this, &AHamaPlayerController::SpectateNextActionPressed);
        }

        if (SpectatePreviousAction)
        {
            EnhancedInput->BindAction(SpectatePreviousAction, ETriggerEvent::Started, this, &AHamaPlayerController::SpectatePreviousActionPressed);
        }
    }
}

void AHamaPlayerController::HandleAnyKeyPressed(FKey PressedKey)
{
    if (!PressedKey.IsValid())
    {
        return;
    }

    const bool bIsGamepad = PressedKey.IsGamepadKey();
    const bool bWasGamepad = (CurrentInputBrand != EInputDeviceBrand::KeyboardMouse);

    // تەنها کاتێک کاردەکات کە لە کیبۆردەوە بچێتە سەر کۆنترۆڵەر یان بە پێچەوانەوە
    if (bIsGamepad != bWasGamepad)
    {
        CurrentInputBrand = bIsGamepad ? DetectGamepadBrand() : EInputDeviceBrand::KeyboardMouse;
        OnInputBrandChanged.Broadcast(CurrentInputBrand);
    }
}

EInputDeviceBrand AHamaPlayerController::DetectGamepadBrand() const
{
    if (bForcePlayStationPrompts)
    {
        return EInputDeviceBrand::PlayStation;
    }

#if USE_STEAM_INPUT
    // ١. پشکنینی Steam Input (کاتێک یارییەکە لەسەر Steam کراوەتەوە)
    // تێبینی: لە GameInstance::Init() پێویستە جارێک SteamInput()->Init(false) بانگ بکەیت
    if (SteamInput())
    {
        // سەرەتا کۆنترۆڵەری سەرەکی یاریزانی یەکەم دەهێنێت
        InputHandle_t ActiveHandle = SteamInput()->GetControllerForGamepadIndex(0);
        if (ActiveHandle == 0)
        {
            InputHandle_t Handles[STEAM_INPUT_MAX_COUNT];
            if (SteamInput()->GetConnectedControllers(Handles) > 0)
            {
                ActiveHandle = Handles[0];
            }
        }

        if (ActiveHandle != 0)
        {
            const ESteamInputType InputType = SteamInput()->GetInputTypeForHandle(ActiveHandle);

            switch (InputType)
            {
                // PlayStation (PS3, PS4, PS5 / DualSense)
            case k_ESteamInputType_PS3Controller: // ئەگەر لە وەشانی کۆنی UE ئیرۆری دا ئەم دێڕە بسڕەوە
            case k_ESteamInputType_PS4Controller:
            case k_ESteamInputType_PS5Controller:
                return EInputDeviceBrand::PlayStation;

                // Steam Deck & Steam Controller
            case k_ESteamInputType_SteamDeckController:
            case k_ESteamInputType_SteamController:
                return EInputDeviceBrand::SteamDeck;

                // Nintendo Switch (Pro Controller & Joy-Cons)
            case k_ESteamInputType_SwitchProController:
            case k_ESteamInputType_SwitchJoyConPair:
            case k_ESteamInputType_SwitchJoyConSingle:
                return EInputDeviceBrand::Switch;

                // Xbox (360, One, Series X|S) & Generic Gamepads
            case k_ESteamInputType_XBox360Controller:
            case k_ESteamInputType_XBoxOneController:
            case k_ESteamInputType_GenericGamepad:
            case k_ESteamInputType_AppleMFiController:
            case k_ESteamInputType_AndroidController:
            case k_ESteamInputType_Unknown:
            default:
                return EInputDeviceBrand::Xbox;
            }
        }
    }
#endif

    // ٢. بۆ Epic Games و Windows (ئەگەر Steam چالاک نەبوو)
    if (UInputDeviceSubsystem* InputSub = UInputDeviceSubsystem::Get())
    {
        const FHardwareDeviceIdentifier Device = InputSub->GetMostRecentlyUsedHardwareDevice(GetPlatformUserId());
        const FString DeviceStr = Device.HardwareDeviceIdentifier.ToString();

        // PlayStation
        if (DeviceStr.Contains(TEXT("DualSense")) || DeviceStr.Contains(TEXT("DualShock")) ||
            DeviceStr.Contains(TEXT("PS4")) || DeviceStr.Contains(TEXT("PS5")) || DeviceStr.Contains(TEXT("Sony")))
        {
            return EInputDeviceBrand::PlayStation;
        }

        // Nintendo Switch
        if (DeviceStr.Contains(TEXT("Switch")) || DeviceStr.Contains(TEXT("Joy-Con")) ||
            DeviceStr.Contains(TEXT("Pro Controller")) || DeviceStr.Contains(TEXT("Nintendo")))
        {
            return EInputDeviceBrand::Switch;
        }

        // Steam Deck / Valve
        if (DeviceStr.Contains(TEXT("Steam")) || DeviceStr.Contains(TEXT("Valve")))
        {
            return EInputDeviceBrand::SteamDeck;
        }
    }

    // بە شێوەی بنەڕەتی Xbox (360 / One / Series X|S)
    return EInputDeviceBrand::Xbox;
}

FText AHamaPlayerController::GetInteractKeyText() const
{
    switch (CurrentInputBrand)
    {
    case EInputDeviceBrand::Xbox:        return FText::FromString(TEXT("X"));
    case EInputDeviceBrand::PlayStation: return FText::FromString(TEXT("□")); 
    case EInputDeviceBrand::SteamDeck:   return FText::FromString(TEXT("X"));
    case EInputDeviceBrand::Switch:      return FText::FromString(TEXT("Y"));
    default:                             return FText::FromString(TEXT("F"));
    }
}

void AHamaPlayerController::BeginPlay()
{
    Super::BeginPlay();

    if (IsLocalController())
    {
        if (UWorld* World = GetWorld())
        {
            World->GameStateSetEvent.AddUObject(this, &AHamaPlayerController::HandleGameStateSet);
        }
        CheckAndBindUI();
    }
}

void AHamaPlayerController::ReceivedPlayer()
{
    Super::ReceivedPlayer();

    if (IsLocalController())
    {
        if (APawn* CurrentPawn = GetPawn())
        {
            InitializeLocalPawn(CurrentPawn);
        }
        else if (IsInState(NAME_Spectating))
        {
            SafeAddMappingContext(SpectatorMappingContext, 10);
        }

        CheckAndBindUI();
    }
}

void AHamaPlayerController::OnRep_PlayerState()
{
    Super::OnRep_PlayerState();

    if (IsLocalController())
    {
        CheckAndBindUI();
    }
}

void AHamaPlayerController::OnRep_Pawn()
{
    Super::OnRep_Pawn();

    if (IsLocalController())
    {
        if (!GetPawn())
        {
            bAutoManageActiveCameraTarget = false;
        }
        else
        {
            CheckAndBindUI();
        }
    }
}

void AHamaPlayerController::OnPossess(APawn* InPawn)
{
    if (HasAuthority())
    {
        GetWorldTimerManager().ClearTimer(SpectateValidationTimerHandle);

        if (PlayerState)
        {
            PlayerState->SetIsSpectator(false);
        }

        bAutoManageActiveCameraTarget = true;
        CurrentSpectateTarget = nullptr;
        ChangeState(NAME_Playing);

        ResetIgnoreMoveInput();
        ResetIgnoreLookInput();
        bBlockInput = false;
        EnableInput(this);
    }

    Super::OnPossess(InPawn);
}

void AHamaPlayerController::InitializeLocalPawn(APawn* InPawn)
{
    if (!IsLocalController()) return;

    AHama* HamaPawn = Cast<AHama>(InPawn);
    if (!IsValid(HamaPawn)) return;

    ULocalPlayer* LocalPlayer = GetLocalPlayer();
    if (!LocalPlayer || !PlayerInput) return;

    if (IsValid(CurrentSpectateTarget) && CurrentSpectateTarget != HamaPawn)
    {
        AHama* OldTarget = CurrentSpectateTarget;
        CurrentSpectateTarget = nullptr;
        OldTarget->UpdateCameraAndMeshVisibility();
    }
    CurrentSpectateTarget = nullptr;

    EnableInput(this);
    HamaPawn->bBlockInput = false;

    SafeRemoveMappingContext(SpectatorMappingContext);

    if (ActiveGameplayContext)
    {
        SafeRemoveMappingContext(ActiveGameplayContext);
        ActiveGameplayContext = nullptr;
    }

    if (HamaPawn->DefaultMappingContext)
    {
        ActiveGameplayContext = HamaPawn->DefaultMappingContext;
        SafeAddMappingContext(ActiveGameplayContext, 0);
    }

    if (GetViewTarget() != HamaPawn)
    {
        SetViewTarget(HamaPawn);
    }

    HamaPawn->UpdateCameraAndMeshVisibility();

    bShowMouseCursor = false;
    FInputModeGameOnly InputMode;
    InputMode.SetConsumeCaptureMouseDown(false);
    SetInputMode(InputMode);

    CheckAndBindUI();
}

void AHamaPlayerController::ClientRestart_Implementation(APawn* NewPawn)
{
    APawn* TargetPawn = NewPawn;
    if (!TargetPawn)
    {
        TargetPawn = GetPawn();
    }

    if (!TargetPawn) return;

    if (IsLocalController())
    {
        if (PlayerInput)
        {
            PlayerInput->FlushPressedKeys();
        }

        bAutoManageActiveCameraTarget = true;
        bBlockInput = false;
        ResetIgnoreMoveInput();
        ResetIgnoreLookInput();

        if (!IsInState(NAME_Playing))
        {
            ChangeState(NAME_Playing);
        }
    }

    Super::ClientRestart_Implementation(TargetPawn);

    if (IsLocalController())
    {
        SetControlRotation(TargetPawn->GetActorRotation());
        InitializeLocalPawn(TargetPawn);
    }
}

void AHamaPlayerController::OnOwnerDied()
{
    if (!HasAuthority()) return;

    bAutoManageActiveCameraTarget = false;

    UnPossess();
    ChangeState(NAME_Spectating);

    if (PlayerState)
    {
        PlayerState->SetIsSpectator(true);
    }

    AHama* TargetCandidate = GetCycledSpectatorTarget(nullptr, 1);
    CurrentSpectateTarget = TargetCandidate;

    if (TargetCandidate)
    {
        SetViewTarget(TargetCandidate);
    }

    ClientEnterSpectating(TargetCandidate);

    GetWorldTimerManager().SetTimer(
        SpectateValidationTimerHandle,
        this,
        &AHamaPlayerController::ValidateSpectateTarget,
        0.5f,
        true
    );
}

void AHamaPlayerController::SpectateNextActionPressed(const FInputActionValue& Value)
{
    RequestSpectateCycle(1);
}

void AHamaPlayerController::SpectatePreviousActionPressed(const FInputActionValue& Value)
{
    RequestSpectateCycle(-1);
}

void AHamaPlayerController::RequestSpectateCycle(int32 Direction)
{
    if (!IsInState(NAME_Spectating) || Direction == 0) return;

    UWorld* World = GetWorld();
    if (!World) return;

    const float CurrentTime = World->GetTimeSeconds();
    if (CurrentTime - LastClientSwitchTime < SpectateSwitchCooldown)
    {
        return;
    }

    AHama* PredictedTarget = GetCycledSpectatorTarget(CurrentSpectateTarget, Direction);
    if (!PredictedTarget || PredictedTarget == CurrentSpectateTarget)
    {
        return;
    }

    LastClientSwitchTime = CurrentTime;

    if (IsLocalController() && !HasAuthority())
    {
        ApplyLocalSpectateViewTarget(PredictedTarget);
    }

    Server_CycleSpectateTarget(Direction > 0 ? 1 : -1);
}

void AHamaPlayerController::Server_CycleSpectateTarget_Implementation(int32 Direction)
{
    if (!HasAuthority() || !IsInState(NAME_Spectating) || Direction == 0) return;

    UWorld* World = GetWorld();
    if (!World) return;

    const float CurrentTime = World->GetTimeSeconds();
    if (CurrentTime - LastServerSwitchTime < (SpectateSwitchCooldown * 0.8f))
    {
        return;
    }

    const int32 Step = (Direction > 0) ? 1 : -1;
    AHama* Target = GetCycledSpectatorTarget(CurrentSpectateTarget, Step);

    if (Target && Target != CurrentSpectateTarget)
    {
        LastServerSwitchTime = CurrentTime;
        CurrentSpectateTarget = Target;
        SetViewTarget(Target);
        Client_SetSpectateTarget(Target);
    }
}

void AHamaPlayerController::ValidateSpectateTarget()
{
    if (!HasAuthority() || !IsInState(NAME_Spectating))
    {
        GetWorldTimerManager().ClearTimer(SpectateValidationTimerHandle);
        return;
    }

    AHama* Current = CurrentSpectateTarget;
    if (!IsValid(Current) || Current->bIsDead || Current->IsDowned())
    {
        AHama* NextTarget = GetCycledSpectatorTarget(Current, 1);
        if (NextTarget != CurrentSpectateTarget)
        {
            CurrentSpectateTarget = NextTarget;

            if (NextTarget)
            {
                SetViewTarget(NextTarget);
                Client_SetSpectateTarget(NextTarget);
            }
        }
    }
}

AHama* AHamaPlayerController::GetCycledSpectatorTarget(AHama* CurrentTarget, int32 Direction) const
{
    UWorld* World = GetWorld();
    if (!World) return nullptr;

    AGameStateBase* GS = World->GetGameState();
    if (!GS) return nullptr;

    TArray<AHama*, TInlineAllocator<4>> ValidTargets;

    for (APlayerState* PS : GS->PlayerArray)
    {
        if (!IsValid(PS) || PS == PlayerState) continue;

        AHama* Candidate = Cast<AHama>(PS->GetPawn());
        if (!IsValid(Candidate) || Candidate == GetPawn()) continue;
        if (Candidate->bIsDead || Candidate->IsDowned()) continue;
        if (!IsValid(Candidate->GetPlayerState())) continue;

        ValidTargets.Add(Candidate);
    }

    const int32 NumTargets = ValidTargets.Num();
    if (NumTargets == 0) return nullptr;

    Algo::Sort(ValidTargets, [](const AHama* A, const AHama* B)
        {
            const APlayerState* PSA = A->GetPlayerState();
            const APlayerState* PSB = B->GetPlayerState();
            if (!PSA || !PSB) return PSA != nullptr;
            return PSA->GetPlayerId() < PSB->GetPlayerId();
        });

    if (!IsValid(CurrentTarget))
    {
        return ValidTargets[0];
    }

    const int32 CurrentIndex = ValidTargets.Find(CurrentTarget);
    if (CurrentIndex == INDEX_NONE)
    {
        return ValidTargets[0];
    }

    const int32 Step = (Direction >= 0) ? 1 : -1;
    const int32 NextIndex = (CurrentIndex + Step + NumTargets) % NumTargets;

    return ValidTargets[NextIndex];
}

void AHamaPlayerController::ApplyLocalSpectateViewTarget(AHama* NewTarget)
{
    if (!IsValid(NewTarget)) return;

    AHama* PreviousTarget = CurrentSpectateTarget;
    CurrentSpectateTarget = NewTarget;

    if (GetViewTarget() != NewTarget)
    {
        SetViewTarget(NewTarget);
    }

    if (IsValid(PreviousTarget) && PreviousTarget != NewTarget)
    {
        PreviousTarget->UpdateCameraAndMeshVisibility();
    }

    NewTarget->UpdateCameraAndMeshVisibility();
}

void AHamaPlayerController::ClientEnterSpectating_Implementation(AHama* Target)
{
    if (!IsLocalController()) return;

    bAutoManageActiveCameraTarget = false;

    // ١. سەرەتا کۆنتێکستی یاریکردن لاببە و سفری بکەرەوە (لە دەرەوەی مەرجی SpectatorMappingContext!)
    if (ActiveGameplayContext)
    {
        SafeRemoveMappingContext(ActiveGameplayContext);
        ActiveGameplayContext = nullptr;
    }

    // ٢. ئینجا FlushPressedKeys بکە بۆ ئەوەی هیچ ئینپوتێکی کۆن نەمێنێتەوە
    if (PlayerInput)
    {
        PlayerInput->FlushPressedKeys();
    }

    ChangeState(NAME_Spectating);

    if (SpectatorMappingContext)
    {
        SafeAddMappingContext(SpectatorMappingContext, 10);
    }

    if (MainWidgetRef)
    {
        MainWidgetRef->RemoveFromParent();
        MainWidgetRef = nullptr;
    }

    BoundCharacter.Reset();
    BoundPlayerState.Reset();
    BoundGameState.Reset();

    AHama* FinalTarget = IsValid(Target) ? Target : GetCycledSpectatorTarget(nullptr, 1);
    if (FinalTarget)
    {
        ApplyLocalSpectateViewTarget(FinalTarget);
    }

    bShowMouseCursor = false;
    SetInputMode(FInputModeGameOnly());
}

void AHamaPlayerController::Client_SetSpectateTarget_Implementation(AHama* Target)
{
    if (!IsLocalController()) return;

    AHama* FinalTarget = IsValid(Target) ? Target : GetCycledSpectatorTarget(nullptr, 1);
    if (FinalTarget)
    {
        ApplyLocalSpectateViewTarget(FinalTarget);
    }
}

void AHamaPlayerController::SafeAddMappingContext(UInputMappingContext* Context, int32 Priority)
{
    if (!Context || !IsLocalController()) return;

    ULocalPlayer* LocalPlayer = GetLocalPlayer();
    if (!LocalPlayer) return;

    if (UEnhancedInputLocalPlayerSubsystem* Subsystem = LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
    {
        FModifyContextOptions Options;
        Options.bIgnoreAllPressedKeysUntilRelease = true;
        Options.bForceImmediately = true;

        Subsystem->AddMappingContext(Context, Priority, Options);
    }
}

void AHamaPlayerController::SafeRemoveMappingContext(UInputMappingContext* Context)
{
    if (!Context || !IsLocalController()) return;

    if (ULocalPlayer* LocalPlayer = GetLocalPlayer())
    {
        if (UEnhancedInputLocalPlayerSubsystem* Subsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(LocalPlayer))
        {
            FModifyContextOptions Options;
            Options.bForceImmediately = true;

            Subsystem->RemoveMappingContext(Context, Options);
        }
    }
}

void AHamaPlayerController::HandleGameStateSet(AGameStateBase* NewGameState)
{
    CheckAndBindUI();
}

void AHamaPlayerController::CheckAndBindUI()
{
    if (!IsLocalController() || !GetLocalPlayer()) return;

    bool bWidgetJustCreated = false;

    if (!MainWidgetRef && MainWidgetClass)
    {
        MainWidgetRef = CreateWidget<UHamaMainWidget>(this, MainWidgetClass);
        if (MainWidgetRef)
        {
            MainWidgetRef->AddToViewport();
            bWidgetJustCreated = true; 
        }
    }

    if (!MainWidgetRef) return;

    if (UWorld* World = GetWorld())
    {
        if (ALastStandLegacyGameState* LSLGameState = World->GetGameState<ALastStandLegacyGameState>())
        {
            if (bWidgetJustCreated || BoundGameState.Get() != LSLGameState)
            {
                BoundGameState = LSLGameState;
                MainWidgetRef->BindGameState(LSLGameState);
            }
        }
    }

    if (AHamaPlayerState* PS = GetPlayerState<AHamaPlayerState>())
    {
        if (bWidgetJustCreated || BoundPlayerState.Get() != PS)
        {
            BoundPlayerState = PS;
            MainWidgetRef->BindPlayerState(PS);
        }
    }

    if (AHama* HamaChar = Cast<AHama>(GetPawn()))
    {
        if (bWidgetJustCreated || BoundCharacter.Get() != HamaChar)
        {
            BoundCharacter = HamaChar;
            MainWidgetRef->BindCharacter(HamaChar);
        }
    }
}