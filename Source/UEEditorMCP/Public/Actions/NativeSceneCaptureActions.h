#pragma once
#include "Actions/EditorAction.h"

class FNativeCaptureSchemaAction : public FEditorAction
{
public:
    virtual TSharedPtr<FJsonObject> ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context) override;
protected:
    virtual bool Validate(const TSharedPtr<FJsonObject>&, FMCPEditorContext&, FString&) override { return true; }
    virtual FString GetActionName() const override { return TEXT("native_capture_schema"); }
    virtual bool RequiresSave() const override { return false; }
};

class FNativeCaptureSubmitAction : public FEditorAction
{
public:
    explicit FNativeCaptureSubmitAction(FString InTool) : Tool(MoveTemp(InTool)) {}
    virtual TSharedPtr<FJsonObject> ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context) override;
protected:
    virtual bool Validate(const TSharedPtr<FJsonObject>&, FMCPEditorContext&, FString&) override { return true; }
    virtual FString GetActionName() const override { return TEXT("native_capture_submit"); }
    virtual bool RequiresSave() const override { return false; }
private:
    FString Tool;
};

class FNativeCapturePollAction : public FEditorAction
{
public:
    virtual TSharedPtr<FJsonObject> ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context) override;
protected:
    virtual bool Validate(const TSharedPtr<FJsonObject>&, FMCPEditorContext&, FString&) override { return true; }
    virtual FString GetActionName() const override { return TEXT("native_capture_poll"); }
    virtual bool RequiresSave() const override { return false; }
};

class FNativeCaptureReleaseAction : public FEditorAction
{
public:
    virtual TSharedPtr<FJsonObject> ExecuteInternal(const TSharedPtr<FJsonObject>& Params, FMCPEditorContext& Context) override;
protected:
    virtual bool Validate(const TSharedPtr<FJsonObject>&, FMCPEditorContext&, FString&) override { return true; }
    virtual FString GetActionName() const override { return TEXT("native_capture_release"); }
    virtual bool RequiresSave() const override { return false; }
};
