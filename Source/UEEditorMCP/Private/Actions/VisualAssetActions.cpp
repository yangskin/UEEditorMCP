#include "Actions/VisualAssetActions.h"
#include "ObjectTools.h"
#include "Misc/ObjectThumbnail.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/PackageName.h"
#include "HAL/FileManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Modules/ModuleManager.h"
#include "FileHelpers.h"
#include "AssetRegistry/AssetData.h"
#include "AssetToolsModule.h"
#include "AssetImportTask.h"
#include "Factories/FbxImportUI.h"
#include "Engine/StaticMesh.h"
#include "UObject/Package.h"
#include "Containers/Ticker.h"
#include "Misc/Guid.h"

static bool EncodeThumbnail(const FObjectThumbnail& Thumbnail, const FString& Output, FString& Error)
{
    const int32 Width = Thumbnail.GetImageWidth(), Height = Thumbnail.GetImageHeight();
    const TArray<uint8>& Pixels = Thumbnail.GetUncompressedImageData();
    if (Width <= 0 || Height <= 0 || Pixels.Num() != Width * Height * 4)
    { Error = TEXT("thumbnail_empty"); return false; }
    auto& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
    auto Image = Module.CreateImageWrapper(EImageFormat::PNG);
    if (!Image.IsValid() || !Image->SetRaw(Pixels.GetData(), Pixels.Num(), Width, Height, ERGBFormat::BGRA, 8))
    { Error = TEXT("png_encode_failed"); return false; }
    // Atomic create: do not overwrite a file that appears after validation.
    if (!FFileHelper::SaveArrayToFile(Image->GetCompressed(), *Output, &IFileManager::Get(), FILEWRITE_NoReplaceExisting))
    { Error = FPaths::FileExists(Output) ? TEXT("output_exists") : TEXT("output_write_failed"); return false; }
    return true;
}

struct FVisualImportJob
{
    FString Status = TEXT("pending");
    FString AssetPath;
    FString TargetPath;
    FString ErrorType;
    FString Input;
    FString EvidenceId;
    bool Replace = false;
    int32 Triangles = 0;
};
// Accessed only by the game thread; the import itself runs on a later ticker,
// outside the MCP bridge's TaskGraph dispatch to avoid task-queue reentrancy.
static TMap<FString, FVisualImportJob> GVisualImportJobs;

TSharedPtr<FJsonObject> FImportStaticMeshAction::ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context)
{
    FString Input, Destination, Name;
    if (!Params->TryGetStringField(TEXT("input_file"), Input) || !Params->TryGetStringField(TEXT("destination"), Destination) || !Params->TryGetStringField(TEXT("name"), Name))
        return CreateErrorResponse(TEXT("input_file, destination and name are required"), TEXT("invalid_request"));
    if (FPaths::IsRelative(Input) || !Input.EndsWith(TEXT(".fbx"), ESearchCase::IgnoreCase))
        return CreateErrorResponse(TEXT("Expected absolute FBX input"), TEXT("invalid_request"));
    const FString AssetPath = Destination / Name;
    if (!Destination.StartsWith(TEXT("/Game/")) || Name.IsEmpty() || Name.Contains(TEXT("/")) || Name.Contains(TEXT(".")) ||
        !FPackageName::IsValidLongPackageName(AssetPath))
        return CreateErrorResponse(TEXT("Invalid destination or name"), TEXT("invalid_request"));
    bool Replace = false;
    Params->TryGetBoolField(TEXT("replace"), Replace);
    FString OperationId;
    if (Params->TryGetStringField(TEXT("operation_id"), OperationId))
    {
        FGuid Parsed;
        if (!FGuid::ParseExact(OperationId, EGuidFormats::Digits, Parsed))
            return CreateErrorResponse(TEXT("operation_id must be 32 hexadecimal characters"), TEXT("invalid_request"));
        OperationId = Parsed.ToString(EGuidFormats::Digits).ToLower();
        if (const FVisualImportJob* Existing = GVisualImportJobs.Find(OperationId))
        {
            if (Existing->TargetPath != AssetPath || Existing->Input != Input || Existing->Replace != Replace)
                return CreateErrorResponse(TEXT("operation_id belongs to another import"), TEXT("operation_conflict"));
            auto Data = MakeShared<FJsonObject>();
            Data->SetStringField(TEXT("status"), Existing->Status);
            Data->SetStringField(TEXT("operation_id"), OperationId);
            Data->SetStringField(TEXT("asset_path"), Existing->AssetPath);
            if (!Existing->ErrorType.IsEmpty()) Data->SetStringField(TEXT("error_type"), Existing->ErrorType);
            if (Existing->Status == TEXT("completed")) Data->SetNumberField(TEXT("triangles"), Existing->Triangles);
            return CreateSuccessResponse(Data);
        }
    }
    else OperationId = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
    if (!FPaths::FileExists(Input))
        return CreateErrorResponse(TEXT("FBX file not found"), TEXT("input_not_found"));
    if (LoadObject<UObject>(nullptr, *AssetPath) && !Replace)
        return CreateErrorResponse(TEXT("Asset already exists"), TEXT("asset_exists"));
    if (GVisualImportJobs.Num() >= 128)
        return CreateErrorResponse(TEXT("Import operation capacity reached; inspect or restart this editor"), TEXT("operation_capacity"));
    for (const auto& Entry : GVisualImportJobs)
        if (Entry.Value.Status == TEXT("pending") && Entry.Value.AssetPath == AssetPath)
            return CreateErrorResponse(TEXT("Import already pending for this asset"), TEXT("import_pending"));
    FString EvidenceId;
    FGuid EvidenceGuid;
    if (!Params->TryGetStringField(TEXT("_evidence_id"), EvidenceId) || !FGuid::ParseExact(EvidenceId, EGuidFormats::Digits, EvidenceGuid)) EvidenceId.Reset();
    FVisualImportJob& Job = GVisualImportJobs.Add(OperationId);
    Job.AssetPath = AssetPath;
    Job.TargetPath = AssetPath;
    Job.Input = Input;
    Job.EvidenceId = EvidenceId;
    Job.Replace = Replace;
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([OperationId, Input, Destination, Name, AssetPath, Replace](float) {
        FVisualImportJob* Current = GVisualImportJobs.Find(OperationId);
        if (!Current) return false;
        // Recheck just before the write in case another operation created it.
        if (!Replace && LoadObject<UObject>(nullptr, *AssetPath))
        {
            Current->Status = TEXT("failed"); Current->ErrorType = TEXT("asset_exists");
            if (!Current->EvidenceId.IsEmpty()) UE_LOG(LogMCP, Display, TEXT("UE_EVIDENCE %s terminal import_static_mesh failed %s"), *Current->EvidenceId, *OperationId);
            return false;
        }
        if (!FPaths::FileExists(Input))
        {
            Current->Status = TEXT("failed"); Current->ErrorType = TEXT("input_not_found");
            if (!Current->EvidenceId.IsEmpty()) UE_LOG(LogMCP, Display, TEXT("UE_EVIDENCE %s terminal import_static_mesh failed %s"), *Current->EvidenceId, *OperationId);
            return false;
        }
        UAssetImportTask* Task = NewObject<UAssetImportTask>();
        Task->Filename = Input;
        Task->DestinationPath = Destination;
        Task->DestinationName = Name;
        Task->bAutomated = true;
        Task->bSave = true;
        Task->bReplaceExisting = Replace;
        UFbxImportUI* Options = NewObject<UFbxImportUI>(Task);
        Options->bAutomatedImportShouldDetectType = false;
        Options->bImportAsSkeletal = false;
        Options->MeshTypeToImport = FBXIT_StaticMesh;
        Options->bImportMaterials = false;
        Options->bImportTextures = false;
        Task->Options = Options;
        FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get().ImportAssetTasks({Task});
        // Import may pump engine tasks; look up the job again if another request
        // extended the map while the import was in progress.
        Current = GVisualImportJobs.Find(OperationId);
        if (!Current) return false;
        UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *AssetPath);
        if (!Mesh || Task->ImportedObjectPaths.IsEmpty())
        {
            Current->Status = TEXT("failed"); Current->ErrorType = TEXT("import_failed");
            if (!Current->EvidenceId.IsEmpty()) UE_LOG(LogMCP, Display, TEXT("UE_EVIDENCE %s terminal import_static_mesh failed %s"), *Current->EvidenceId, *OperationId);
            return false;
        }
        Current->Status = TEXT("completed");
        Current->AssetPath = Mesh->GetPathName();
        Current->Triangles = Mesh->GetNumTriangles(0);
        if (!Current->EvidenceId.IsEmpty()) UE_LOG(LogMCP, Display, TEXT("UE_EVIDENCE %s terminal import_static_mesh completed %s"), *Current->EvidenceId, *OperationId);
        return false;
    }), 0.0f);
    auto Data = MakeShared<FJsonObject>();
    Data->SetStringField(TEXT("status"), TEXT("pending"));
    Data->SetStringField(TEXT("operation_id"), OperationId);
    Data->SetStringField(TEXT("asset_path"), AssetPath);
    return CreateSuccessResponse(Data);
}

TSharedPtr<FJsonObject> FGetAssetImportStatusAction::ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context)
{
    FString OperationId;
    if (!Params->TryGetStringField(TEXT("operation_id"), OperationId))
        return CreateErrorResponse(TEXT("operation_id is required"), TEXT("invalid_request"));
    FGuid Parsed;
    if (!FGuid::ParseExact(OperationId, EGuidFormats::Digits, Parsed))
        return CreateErrorResponse(TEXT("operation_id must be 32 hexadecimal characters"), TEXT("invalid_request"));
    OperationId = Parsed.ToString(EGuidFormats::Digits).ToLower();
    const FVisualImportJob* Job = GVisualImportJobs.Find(OperationId);
    if (!Job) return CreateErrorResponse(TEXT("Import operation not found in this editor"), TEXT("operation_not_found"));
    auto Data = MakeShared<FJsonObject>();
    Data->SetStringField(TEXT("operation_id"), OperationId);
    Data->SetStringField(TEXT("status"), Job->Status);
    Data->SetStringField(TEXT("asset_path"), Job->AssetPath);
    if (!Job->ErrorType.IsEmpty()) Data->SetStringField(TEXT("error_type"), Job->ErrorType);
    if (Job->Status == TEXT("completed")) Data->SetNumberField(TEXT("triangles"), Job->Triangles);
    return CreateSuccessResponse(Data);
}

TSharedPtr<FJsonObject> FRenderAssetPreviewAction::ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context)
{
    FString AssetPath, Output;
    if (!Params->TryGetStringField(TEXT("asset_path"), AssetPath) || !Params->TryGetStringField(TEXT("output_file"), Output))
        return CreateErrorResponse(TEXT("asset_path and output_file are required"), TEXT("invalid_request"));
    const bool ValidAsset = AssetPath.Contains(TEXT(".")) ? FPackageName::IsValidObjectPath(AssetPath) : FPackageName::IsValidLongPackageName(AssetPath, true);
    if (!ValidAsset || FPaths::IsRelative(Output) || !Output.EndsWith(TEXT(".png"), ESearchCase::IgnoreCase))
        return CreateErrorResponse(TEXT("Expected a valid asset path and absolute PNG output"), TEXT("invalid_request"));
    UObject* Asset = LoadObject<UObject>(nullptr, *AssetPath);
    if (!Asset) return CreateErrorResponse(TEXT("Asset not found"), TEXT("asset_not_found"));
    if (FPaths::FileExists(Output)) return CreateErrorResponse(TEXT("Output already exists"), TEXT("output_exists"));
    const int32 Size = static_cast<int32>(GetOptionalNumber(Params, TEXT("size"), 256));
    if (Size < 16 || Size > 2048) return CreateErrorResponse(TEXT("Size outside 16..2048"), TEXT("invalid_request"));
    FObjectThumbnail Thumbnail;
    ThumbnailTools::RenderThumbnail(Asset, Size, Size, ThumbnailTools::EThumbnailTextureFlushMode::NeverFlush, nullptr, &Thumbnail);
    FString Error;
    if (!EncodeThumbnail(Thumbnail, Output, Error)) return CreateErrorResponse(Error, Error);
    auto Data = MakeShared<FJsonObject>();
    Data->SetStringField(TEXT("asset_path"), Asset->GetPathName());
    Data->SetStringField(TEXT("output_file"), Output);
    Data->SetNumberField(TEXT("width"), Thumbnail.GetImageWidth());
    Data->SetNumberField(TEXT("height"), Thumbnail.GetImageHeight());
    return CreateSuccessResponse(Data);
}

TSharedPtr<FJsonObject> FSetAssetThumbnailAction::ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context)
{
    FString AssetPath, Input;
    if (!Params->TryGetStringField(TEXT("asset_path"), AssetPath) || !Params->TryGetStringField(TEXT("input_file"), Input))
        return CreateErrorResponse(TEXT("asset_path and input_file are required"), TEXT("invalid_request"));
    const bool ValidAsset = AssetPath.Contains(TEXT(".")) ? FPackageName::IsValidObjectPath(AssetPath) : FPackageName::IsValidLongPackageName(AssetPath, true);
    if (!ValidAsset || FPaths::IsRelative(Input) || !Input.EndsWith(TEXT(".png"), ESearchCase::IgnoreCase))
        return CreateErrorResponse(TEXT("Expected a valid asset path and absolute PNG input"), TEXT("invalid_request"));
    UObject* Asset = LoadObject<UObject>(nullptr, *AssetPath);
    if (!Asset) return CreateErrorResponse(TEXT("Asset not found"), TEXT("asset_not_found"));
    TArray<uint8> Encoded;
    if (!FFileHelper::LoadFileToArray(Encoded, *Input)) return CreateErrorResponse(TEXT("Input PNG not found"), TEXT("input_not_found"));
    auto& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
    auto Image = Module.CreateImageWrapper(EImageFormat::PNG);
    if (!Image.IsValid() || !Image->SetCompressed(Encoded.GetData(), Encoded.Num()) || Image->GetWidth() <= 0 || Image->GetHeight() <= 0 || Image->GetWidth() > 2048 || Image->GetHeight() > 2048)
        return CreateErrorResponse(TEXT("Invalid PNG"), TEXT("invalid_image"));
    TArray<uint8> Pixels;
    if (!Image->GetRaw(ERGBFormat::BGRA, 8, Pixels)) return CreateErrorResponse(TEXT("Cannot decode PNG"), TEXT("invalid_image"));
    FObjectThumbnail Thumbnail;
    Thumbnail.SetImageSize(Image->GetWidth(), Image->GetHeight());
    Thumbnail.AccessImageData() = MoveTemp(Pixels);
    Thumbnail.SetCreatedAfterCustomThumbsEnabled();
    UPackage* Package = Asset->GetOutermost();
    if (!ThumbnailTools::CacheThumbnail(Asset->GetFullName(), &Thumbnail, Package)) return CreateErrorResponse(TEXT("Cannot cache thumbnail"), TEXT("thumbnail_set_failed"));
    Package->MarkPackageDirty();
    if (!UEditorLoadingAndSavingUtils::SavePackages({Package}, false)) return CreateErrorResponse(TEXT("Package could not be saved"), TEXT("save_failed"));
    auto Data = MakeShared<FJsonObject>();
    Data->SetStringField(TEXT("asset_path"), Asset->GetPathName());
    Data->SetNumberField(TEXT("width"), Image->GetWidth());
    Data->SetNumberField(TEXT("height"), Image->GetHeight());
    Data->SetBoolField(TEXT("saved"), true);
    return CreateSuccessResponse(Data);
}

TSharedPtr<FJsonObject> FExportAssetThumbnailAction::ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context)
{
    FString AssetPath, Output;
    if (!Params->TryGetStringField(TEXT("asset_path"), AssetPath) || !Params->TryGetStringField(TEXT("output_file"), Output))
        return CreateErrorResponse(TEXT("asset_path and output_file are required"), TEXT("invalid_request"));
    const bool ValidAsset = AssetPath.Contains(TEXT(".")) ? FPackageName::IsValidObjectPath(AssetPath) : FPackageName::IsValidLongPackageName(AssetPath, true);
    if (!ValidAsset || FPaths::IsRelative(Output) || !Output.EndsWith(TEXT(".png"), ESearchCase::IgnoreCase))
        return CreateErrorResponse(TEXT("Expected a valid asset path and absolute PNG output"), TEXT("invalid_request"));
    UObject* Asset = LoadObject<UObject>(nullptr, *AssetPath);
    if (!Asset) return CreateErrorResponse(TEXT("Asset not found"), TEXT("asset_not_found"));
    if (FPaths::FileExists(Output)) return CreateErrorResponse(TEXT("Output already exists"), TEXT("output_exists"));
    FObjectThumbnail Thumbnail;
    if (!ThumbnailTools::LoadThumbnailFromPackage(FAssetData(Asset), Thumbnail)) return CreateErrorResponse(TEXT("Saved thumbnail not found"), TEXT("thumbnail_not_found"));
    FString Error;
    if (!EncodeThumbnail(Thumbnail, Output, Error)) return CreateErrorResponse(Error, Error);
    auto Data = MakeShared<FJsonObject>();
    Data->SetStringField(TEXT("asset_path"), Asset->GetPathName());
    Data->SetStringField(TEXT("output_file"), Output);
    Data->SetNumberField(TEXT("width"), Thumbnail.GetImageWidth());
    Data->SetNumberField(TEXT("height"), Thumbnail.GetImageHeight());
    return CreateSuccessResponse(Data);
}
