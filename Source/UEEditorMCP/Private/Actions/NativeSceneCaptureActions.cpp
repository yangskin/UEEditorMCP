#include "Actions/NativeSceneCaptureActions.h"
#include "ToolsetRegistry/Toolset.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "Misc/Guid.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
const FString ToolsetName(TEXT("SceneCaptureToolset.SceneCaptureToolset"));
using FNativeFuture = TFuture<TValueOrError<FString, FString>>;
struct FJob
{
    TSharedPtr<FNativeFuture> Future;
    TSharedPtr<FJsonObject> Completed;
};
TMap<FString, FJob> Jobs;
const TSet<FString> Allowed = {
    TEXT("ListWorlds"), TEXT("CaptureGameViewport"), TEXT("StartViewportRecording"),
    TEXT("StopViewportRecording"), TEXT("ListViewportRecordings"),
    TEXT("ListEditorViewports"), TEXT("CaptureEditorViewport")
};

TSharedPtr<UE::ToolsetRegistry::FToolset> FindToolset()
{
    auto* Registry = UE::ToolsetRegistry::FToolsetRegistry::Get();
    return Registry ? Registry->Find(ToolsetName) : nullptr;
}
}

TSharedPtr<FJsonObject> FNativeCaptureSchemaAction::ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context)
{
    auto Toolset = FindToolset();
    if (!Toolset.IsValid())
        return CreateErrorResponse(TEXT("Epic SceneCaptureToolset is unavailable or disabled. Enable it in this UE 5.9 project and restart the editor."), TEXT("capture_source_unavailable"));
    const auto Schema = Toolset->GetJsonSchema();
    if (Schema.IsEmpty())
        return CreateErrorResponse(TEXT("Epic SceneCaptureToolset returned no enabled schema."), TEXT("capture_source_unavailable"));
    TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
    Data->SetObjectField(TEXT("schema"), Schema.GetJsonObject());
    return CreateSuccessResponse(Data);
}

TSharedPtr<FJsonObject> FNativeCaptureSubmitAction::ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context)
{
    if (!Allowed.Contains(Tool))
        return CreateErrorResponse(TEXT("Unsupported native capture action."), TEXT("invalid_input"));
    auto Toolset = FindToolset();
    if (!Toolset.IsValid())
        return CreateErrorResponse(TEXT("Epic SceneCaptureToolset is unavailable or disabled. Enable it in this UE 5.9 project and restart the editor."), TEXT("capture_source_unavailable"));
    const TSharedPtr<FJsonObject>* ArgsPtr = nullptr;
    TSharedPtr<FJsonObject> Args = MakeShared<FJsonObject>();
    if (Params.IsValid() && Params->TryGetObjectField(TEXT("arguments"), ArgsPtr) && ArgsPtr && ArgsPtr->IsValid())
        Args = *ArgsPtr;
    if (Tool == TEXT("StartViewportRecording"))
    {
        const TSharedPtr<FJsonObject>* Options = nullptr;
        FString Source;
        const TSharedPtr<FJsonObject>* World = nullptr;
        if (!Args->TryGetObjectField(TEXT("options"), Options) || !Options || !Options->IsValid() ||
            !(*Options)->TryGetStringField(TEXT("source"), Source) || Source != TEXT("GameViewport") ||
            !(*Options)->TryGetObjectField(TEXT("world"), World) || !World || !World->IsValid())
            return CreateErrorResponse(TEXT("Choose GameViewport and a PIE/Game world returned by ListWorlds."), TEXT("invalid_input"));
    }
    if (Jobs.Num() >= 64)
        return CreateErrorResponse(TEXT("Native capture job limit reached; poll and release completed jobs."), TEXT("job_limit"));
    FString Input;
    TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Input);
    if (!FJsonSerializer::Serialize(Args.ToSharedRef(), Writer))
        return CreateErrorResponse(TEXT("Could not serialize native arguments."), TEXT("invalid_input"));
    const FString JobId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
    FJob Job;
    Job.Future = MakeShared<FNativeFuture>(Toolset->ExecuteTool(Tool, Input));
    Jobs.Add(JobId, MoveTemp(Job));
    TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
    Data->SetStringField(TEXT("jobId"), JobId);
    Data->SetStringField(TEXT("state"), TEXT("pending"));
    Data->SetStringField(TEXT("nativeTool"), ToolsetName + TEXT(".") + Tool);
    return CreateSuccessResponse(Data);
}

TSharedPtr<FJsonObject> FNativeCapturePollAction::ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context)
{
    FString JobId;
    if (!Params.IsValid() || !Params->TryGetStringField(TEXT("jobId"), JobId))
        return CreateErrorResponse(TEXT("Supply jobId from a native capture submission."), TEXT("invalid_input"));
    FJob* Job = Jobs.Find(JobId);
    if (!Job)
        return CreateErrorResponse(TEXT("Unknown native capture job; jobs belong to the current editor session."), TEXT("job_not_found"));
    if (!Job->Completed.IsValid() && Job->Future.IsValid() && Job->Future->IsReady())
    {
        auto Result = Job->Future->Get();
        Job->Completed = MakeShared<FJsonObject>();
        if (Result.HasError())
        {
            Job->Completed->SetStringField(TEXT("state"), TEXT("failed"));
            Job->Completed->SetStringField(TEXT("nativeError"), Result.GetError());
        }
        else
        {
            Job->Completed->SetStringField(TEXT("state"), TEXT("completed"));
            TSharedPtr<FJsonObject> Parsed;
            const FString& Json = Result.GetValue();
            TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
            if (FJsonSerializer::Deserialize(Reader, Parsed) && Parsed.IsValid())
                Job->Completed->SetObjectField(TEXT("nativeResult"), Parsed);
            else
                Job->Completed->SetStringField(TEXT("nativeResultText"), Json);
        }
        Job->Future.Reset();
    }
    TSharedPtr<FJsonObject> Data = Job->Completed.IsValid() ? MakeShared<FJsonObject>(*Job->Completed) : MakeShared<FJsonObject>();
    Data->SetStringField(TEXT("jobId"), JobId);
    if (!Job->Completed.IsValid())
        Data->SetStringField(TEXT("state"), TEXT("pending"));
    return CreateSuccessResponse(Data);
}

TSharedPtr<FJsonObject> FNativeCaptureReleaseAction::ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context)
{
    FString JobId;
    if (!Params.IsValid() || !Params->TryGetStringField(TEXT("jobId"), JobId))
        return CreateErrorResponse(TEXT("Supply jobId from a completed job."), TEXT("invalid_input"));
    FJob* Job = Jobs.Find(JobId);
    if (!Job)
        return CreateErrorResponse(TEXT("Unknown native capture job in this editor session."), TEXT("job_not_found"));
    if (!Job->Completed.IsValid())
        return CreateErrorResponse(TEXT("Poll the job to completion before releasing it."), TEXT("job_pending"));
    Jobs.Remove(JobId);
    TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
    Data->SetStringField(TEXT("jobId"), JobId);
    Data->SetBoolField(TEXT("released"), true);
    return CreateSuccessResponse(Data);
}
