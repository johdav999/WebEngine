#pragma once
#include "Commandlets/Commandlet.h"
#include "WebEngineGroomExportCommandlet.generated.h"

UCLASS()
class UWebEngineGroomExportCommandlet : public UCommandlet
{
    GENERATED_BODY()
public:
    UWebEngineGroomExportCommandlet();
    virtual int32 Main(const FString& Params) override;
};
