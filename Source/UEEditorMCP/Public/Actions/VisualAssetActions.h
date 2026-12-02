#pragma once
#include "Actions/EditorAction.h"

#define DECLARE_VISUAL_ACTION(ClassName, CommandName) \
class ClassName : public FEditorAction { \
public: virtual TSharedPtr<FJsonObject> ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context) override; \
protected: virtual bool Validate(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context, FString& OutError) override { return true; } \
virtual FString GetActionName() const override { return TEXT(CommandName); } \
virtual bool RequiresSave() const override { return false; } };

DECLARE_VISUAL_ACTION(FImportStaticMeshAction, "import_static_mesh")
DECLARE_VISUAL_ACTION(FGetAssetImportStatusAction, "get_asset_import_status")
DECLARE_VISUAL_ACTION(FRenderAssetPreviewAction, "render_asset_preview")
DECLARE_VISUAL_ACTION(FSetAssetThumbnailAction, "set_asset_thumbnail")
DECLARE_VISUAL_ACTION(FExportAssetThumbnailAction, "export_asset_thumbnail")
#undef DECLARE_VISUAL_ACTION
