#pragma once
#include "Actions/EditorAction.h"

class FSendPIEKeyAction : public FEditorAction
{
protected:
    virtual FString GetActionName() const override { return TEXT("send_pie_key"); }
    virtual bool RequiresSave() const override { return false; }
    virtual bool Validate(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext&, FString&) override { return Params.IsValid(); }
    virtual TSharedPtr<FJsonObject> ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext&) override;
};
