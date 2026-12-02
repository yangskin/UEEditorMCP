#include "Actions/ProjectIdentityAction.h"
#include "Misc/Paths.h"
#include "Misc/EngineVersion.h"
#include "HAL/PlatformProcess.h"
#include "Editor.h"
#include "Engine/World.h"
#include "UObject/Package.h"

TSharedPtr<FJsonObject> FGetProjectIdentityAction::ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context)
{
    TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
    Data->SetStringField(TEXT("project_file"), FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath()));
    Data->SetStringField(TEXT("engine_version"), FEngineVersion::Current().ToString());
    Data->SetNumberField(TEXT("pid"), FPlatformProcess::GetCurrentProcessId());
    if (GEditor)
    {
        if (UWorld* World = GEditor->GetEditorWorldContext().World())
            Data->SetStringField(TEXT("editor_map"), World->GetOutermost()->GetName());
    }
    return CreateSuccessResponse(Data);
}
