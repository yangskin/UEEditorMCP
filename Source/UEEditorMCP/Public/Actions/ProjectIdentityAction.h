#pragma once
#include "Actions/EditorAction.h"

class FGetProjectIdentityAction : public FEditorAction
{
public:
    virtual TSharedPtr<FJsonObject> ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context) override;
protected:
    virtual bool Validate(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context, FString& OutError) override { return true; }
    virtual FString GetActionName() const override { return TEXT("get_project_identity"); }
    virtual bool RequiresSave() const override { return false; }
};
