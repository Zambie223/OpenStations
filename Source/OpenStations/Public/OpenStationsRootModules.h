#pragma once

#include "CoreMinimal.h"
#include "Module/GameInstanceModule.h"
#include "Module/GameWorldModule.h"
#include "OpenStationsRootModules.generated.h"

/**
 * Root game instance module: registers the Mod Options and keeps the Modular Stations conversion in step with them
 * (checked at startup and before every map load, so a change in the main menu applies to the next save loaded).
 */
UCLASS()
class OPENSTATIONS_API UOpenStationsGameInstanceModule : public UGameInstanceModule
{
	GENERATED_BODY()

public:
	UOpenStationsGameInstanceModule();
	virtual void DispatchLifecycleEvent(ELifecyclePhase Phase) override;
	virtual void BeginDestroy() override;

private:
	void SyncConversion(const TCHAR* When);
	FDelegateHandle PreLoadMapHandle;
};

/** Root game world module (SML discovers native root modules): registers the schematics and spawns the server subsystem. */
UCLASS()
class OPENSTATIONS_API UOpenStationsGameWorldModule : public UGameWorldModule
{
	GENERATED_BODY()

public:
	UOpenStationsGameWorldModule();
	virtual void DispatchLifecycleEvent(ELifecyclePhase Phase) override;
};
