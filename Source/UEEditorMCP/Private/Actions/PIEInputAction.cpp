#include "Actions/PIEInputAction.h"
#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"

TSharedPtr<FJsonObject> FSendPIEKeyAction::ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext&)
{
    FString KeyName, Event;
    if (!Params->TryGetStringField(TEXT("key"), KeyName) || !Params->TryGetStringField(TEXT("event"), Event))
        return CreateErrorResponse(TEXT("Supply a key and press or release."), TEXT("invalid_input"));
    const FKey Key{FName(*KeyName)};
    const bool bPress = Event == TEXT("press");
    if (!Key.IsValid() || (!bPress && Event != TEXT("release")))
        return CreateErrorResponse(TEXT("Unknown key or event."), TEXT("invalid_input"));
    if (!GEditor || !GEditor->PlayWorld)
        return CreateErrorResponse(TEXT("Start PIE in the bound editor first."), TEXT("pie_not_running"));
    UWorld* World = GEditor->PlayWorld;
    APlayerController* Player = World->GetFirstPlayerController();
    if (!Player || !Player->IsLocalController())
        return CreateErrorResponse(TEXT("This PIE world has no local player controller."), TEXT("pie_player_unavailable"));
    const bool bHandled = Player->InputKey(FInputKeyEventArgs::CreateSimulated(Key, bPress ? IE_Pressed : IE_Released,
                                                                               bPress ? 1.f : 0.f));
    auto Result = MakeShared<FJsonObject>();
    Result->SetStringField(TEXT("world"), World->GetPathName());
    Result->SetStringField(TEXT("key"), KeyName);
    Result->SetStringField(TEXT("event"), Event);
    Result->SetBoolField(TEXT("handled"), bHandled);
    return CreateSuccessResponse(Result);
}
