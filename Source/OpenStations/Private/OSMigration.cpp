#include "OSMigration.h"

#include "OpenStationsConstants.h"
#include "OpenStationsLog.h"

#include "Buildables/FGBuildable.h"
#include "EngineUtils.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "UObject/CoreRedirects.h"

namespace
{
	struct FOSMigrationRule
	{
		/** Modular Stations asset path below /ModularStations/Buildables/ (folder/name, no extension). */
		const TCHAR* Old;
		/** Our class path. */
		const TCHAR* New;
	};

#define OS_BASE(Name) TEXT("/OpenStations/Buildable/Base/Build_OS_" Name ".Build_OS_" Name "_C")
#define OS_PIECE(Name) TEXT("/OpenStations/Buildable/Pieces/Build_OS_" Name ".Build_OS_" Name "_C")

	// From the class-name listing of Modular Stations 2.0.6 (names only).
	// Parents: stations derive from vanilla Build_TrainStation_C; bases/cargo from FGBuildableTrainPlatformCargo;
	// Build_BasePlatformEmpty_C is a Cargo class mapped onto our Empty base (cross-class: verify in testing).
	const FOSMigrationRule GOSMigrationRules[] = {
		// 2.0 bases
		{ TEXT("BaseStations/Build_BaseStationLeft"), OS_BASE("Station") },
		{ TEXT("BaseStations/Build_BaseStationRight"), OS_BASE("StationRight") },  // deck on -Y (survey s2, convert t5)
		{ TEXT("BasePlatforms/Build_BasePlatformFreight"), OS_BASE("Freight") },
		{ TEXT("BasePlatforms/Build_BasePlatformFreight_Underfed"), OS_BASE("FreightBelow") },
		{ TEXT("BasePlatforms/Build_BasePlatformFluid"), OS_BASE("Fluid") },
		{ TEXT("BasePlatforms/Build_BasePlatformFluid_Underfed"), OS_BASE("FluidBelow") },
		{ TEXT("BasePlatforms/Build_BasePlatformEmpty"), OS_BASE("Empty") },
		// 2.0 gantries and walkways
		{ TEXT("Gantries-Standard/Build_GantryCargoRoundFluid"), OS_PIECE("Gantry_Fluid") },
		{ TEXT("Gantries-Standard/Build_GantryCargoRoundFreight"), OS_PIECE("Gantry_Fluid") },
		{ TEXT("Gantries-Standard/Build_GantryEmptyRound"), OS_PIECE("Gantry_Fluid") },
		{ TEXT("Gantries-Standard/Build_StationRoundLeft"), OS_PIECE("Gantry_Fluid") },
		{ TEXT("Gantries-Standard/Build_StationRoundRight"), OS_PIECE("Gantry_Fluid") },
		{ TEXT("Gantries-Standard/Build_GantryCargoSquareFluid"), OS_PIECE("Gantry_Freight") },
		{ TEXT("Gantries-Standard/Build_GantryCargoSquareFreight"), OS_PIECE("Gantry_Freight") },
		{ TEXT("Gantries-Standard/Build_GantryEmptySquare"), OS_PIECE("Gantry_Freight") },
		{ TEXT("Gantries-Standard/Build_StationSquareLeft"), OS_PIECE("Gantry_Freight") },
		{ TEXT("Gantries-Standard/Build_StationSquareRight"), OS_PIECE("Gantry_Freight") },
		{ TEXT("Gantries-StationStyle/Build_GantryStationLeft"), OS_PIECE("Gantry_Station") },
		{ TEXT("Gantries-StationStyle/Build_GantryStationRight"), OS_PIECE("Gantry_Station") },
		{ TEXT("Gantries-StationStyle/Build_DummyStationLeft"), OS_PIECE("Gantry_Station") },
		{ TEXT("Gantries-StationStyle/Build_DummyStationRight"), OS_PIECE("Gantry_Station") },
		{ TEXT("Walkway/Build_GantryWalkwayLeft"), OS_PIECE("Walkway") },
		{ TEXT("Walkway/Build_GantryWalkwayRight"), OS_PIECE("Walkway") },
		{ TEXT("Walkway/Build_StationWalkwayLeft"), OS_PIECE("Walkway") },
		{ TEXT("Walkway/Build_StationWalkwayRight"), OS_PIECE("Walkway") },
		// 1.x combined pieces: bases only (their gantries are part of the old model)
		{ TEXT("Station/Build_TrainStationLeft"), OS_BASE("Station") },
		{ TEXT("Station/Build_TrainStationRight"), OS_BASE("Station") },
		{ TEXT("Station/Build_TrainStationLeft_NoWalkway"), OS_BASE("Station") },
		{ TEXT("Station/Build_TrainStationRight_NoWalkway"), OS_BASE("Station") },
		{ TEXT("StationGantry/Build_TrainStationGantryLeft"), OS_BASE("Station") },
		{ TEXT("StationGantry/Build_TrainStationGantryRight"), OS_BASE("Station") },
		{ TEXT("CargoPlatform/Build_TrainPlatformDockingSide"), OS_BASE("Freight") },
		{ TEXT("CargoPlatform/Build_TrainPlatformDockingSide_Underfed"), OS_BASE("FreightBelow") },
		{ TEXT("CargoPlatform/Build_TrainPlatformDockingSideFluid"), OS_BASE("Fluid") },
		{ TEXT("CargoPlatform/Build_TrainPlatformDockingSideFluid_Underfed"), OS_BASE("FluidBelow") },
		{ TEXT("DummyStation/Build_TrainStationLeftDummy"), OS_BASE("Empty") },
		{ TEXT("DummyStation/Build_TrainStationRightDummy"), OS_BASE("Empty") },
		{ TEXT("DummyStation/Build_TrainStationLeftDummy_NoWalkway"), OS_BASE("Empty") },
		{ TEXT("DummyStation/Build_TrainStationRightDummy_NoWalkway"), OS_BASE("Empty") },
		{ TEXT("Empty/Build_TrainPlatformEmptySide"), OS_BASE("Empty") },
		// Middle pieces: Modular Stations' middle position on a base is our gantry's middle slot (both base-local
		// (0, -800, 1850), measured in a converted save). The Middle Gantry becomes a Freight span here and is replaced
		// by the span of its gantry's style once it knows its gantry (AOSStationPiece::MatchConvertedSpanStyle).
		{ TEXT("Middle/Build_TrainStationMiddle"), OS_PIECE("Span_Station") },
		{ TEXT("Middle/Build_TrainGantryMiddle"), OS_PIECE("Span_Freight") },
		{ TEXT("Middle/Build_TrainGantryMiddle_RELEASE"), OS_PIECE("Span_Freight") },
		// Not mapped (no counterpart; reported as dropped when a save has them): Gantry/Build_TrainGantrySide*
		// (1.x side gantries), Build_BasePlatformDummy (decorative). Middle/Build_TrainGantryMiddle_Cap is dropped too,
		// silently (see TakeDroppedPieces): every gantry closes its own beam end.
	};

#undef OS_BASE
#undef OS_PIECE

	bool GOSRedirectsActive = false;
	const TCHAR* const GOSRedirectSource = TEXT("OpenStations: Modular Stations save conversion");

	/**
	 * While conversion is active: counts the Modular Stations pieces the save loader drops because nothing maps them
	 * (it logs "Got object [...] of deleted class [<class path>]" under LogSave for each). Mapped pieces never show up
	 * here: the redirects turn them into our classes before that check.
	 */
	class FOSDroppedPieceLog final : public FOutputDevice
	{
	public:
		using FOutputDevice::Serialize;
		virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			// (Not named LogSave: that is the engine's log category, and shadowing it is an error here.)
			static const FName SaveCategory(TEXT("LogSave"));
			static const TCHAR* const Marker = TEXT("of deleted class [/ModularStations/Buildables/");
			const TCHAR* Found = Text && Category == SaveCategory ? FCString::Strstr(Text, Marker) : nullptr;
			if (!Found)
			{
				return;
			}
			FString ClassPath(Found + FCString::Strlen(TEXT("of deleted class [")));
			int32 Close = INDEX_NONE;
			if (ClassPath.FindChar(TEXT(']'), Close))
			{
				ClassPath.LeftInline(Close);
			}
			FString ShortName = FPaths::GetExtension(ClassPath);  // the object name after the last '.'
			ShortName.RemoveFromEnd(TEXT("_C"));
			FScopeLock Lock(&Mutex);
			Counts.FindOrAdd(ShortName.IsEmpty() ? ClassPath : ShortName)++;
		}
		virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
		virtual bool CanBeUsedOnAnyThread() const override { return true; }

		void Take(TMap<FString, int32>& Out)
		{
			FScopeLock Lock(&Mutex);
			Out = MoveTemp(Counts);
			Counts.Reset();
		}
		void Reset()
		{
			FScopeLock Lock(&Mutex);
			Counts.Reset();
		}

	private:
		FCriticalSection Mutex;
		TMap<FString, int32> Counts;
	};

	FOSDroppedPieceLog& OSDroppedPieceLog()
	{
		// Never destroyed: GLog may still hold it while statics are torn down at exit.
		static FOSDroppedPieceLog* Device = new FOSDroppedPieceLog();
		return *Device;
	}

	FString OSShortClassName(const TCHAR* OldPath)
	{
		return FPaths::GetBaseFilename(OldPath) + TEXT("_C");
	}

	/**
	 * Four redirects per class. The save loader first loads the class's PACKAGE by path; without a package redirect that
	 * fails ("SkipPackage", convert test t3) and the class redirect is never consulted. The short-name class redirect is
	 * the form a working Engine.ini redirect used in the Dimensional Sinking Depot tests. The fourth covers the path the
	 * package redirect produces (our package, their class name): looking that up failed once per converted piece
	 * ("Failed to find object 'Class /OpenStations/...Build_OS_FreightBelow.Build_BasePlatformFreight_Underfed_C'",
	 * 562 warnings in convert test t10) before a later step resolved the class.
	 */
	const TArray<FCoreRedirect>& OSRedirects()
	{
		static const TArray<FCoreRedirect> Redirects = []()
		{
			TArray<FCoreRedirect> List;
			for (const FOSMigrationRule& Rule : GOSMigrationRules)
			{
				const FString Name = FPaths::GetBaseFilename(Rule.Old);
				const FString OldPackage = FString::Printf(TEXT("/ModularStations/Buildables/%s"), Rule.Old);
				const FString NewClass(Rule.New);
				FString NewPackage, NewObject;
				NewClass.Split(TEXT("."), &NewPackage, &NewObject);
				List.Emplace(ECoreRedirectFlags::Type_Package, OldPackage, NewPackage);
				List.Emplace(ECoreRedirectFlags::Type_Class, FString::Printf(TEXT("%s.%s_C"), *OldPackage, *Name), NewClass);
				List.Emplace(ECoreRedirectFlags::Type_Class, Name + TEXT("_C"), NewClass);
				List.Emplace(ECoreRedirectFlags::Type_Class, FString::Printf(TEXT("%s.%s_C"), *NewPackage, *Name), NewClass);
			}
			return List;
		}();
		return Redirects;
	}
}

void OpenStations::Migration::SetConversionWanted(bool bWanted, const TCHAR* When)
{
	// Never while Modular Stations is loaded: the redirects would turn its own pieces into ours.
	const bool bModularStations = IPluginManager::Get().FindEnabledPlugin(TEXT("ModularStations")).IsValid();
	const bool bActivate = bWanted && !bModularStations;
	// Called before every map load: drops counted for an earlier load don't belong to the next one.
	OSDroppedPieceLog().Reset();
	if (bActivate == GOSRedirectsActive)
	{
		return;
	}
	if (bActivate)
	{
		GOSRedirectsActive = FCoreRedirects::AddRedirectList(OSRedirects(), GOSRedirectSource);
		if (GOSRedirectsActive && GLog)
		{
			GLog->AddOutputDevice(&OSDroppedPieceLog());
		}
		UE_LOG(LogOpenStations, Log, TEXT("Modular Stations save conversion ON (%s): %d redirects %s"), When, OSRedirects().Num(),
			GOSRedirectsActive ? TEXT("registered") : TEXT("FAILED to register"));
	}
	else
	{
		const bool bRemoved = FCoreRedirects::RemoveRedirectList(OSRedirects(), GOSRedirectSource);
		GOSRedirectsActive = !bRemoved;
		if (bRemoved && GLog)
		{
			GLog->RemoveOutputDevice(&OSDroppedPieceLog());
		}
		UE_LOG(LogOpenStations, Log, TEXT("Modular Stations save conversion OFF (%s): redirects %s"), When,
			bRemoved ? TEXT("removed") : TEXT("could NOT be removed (restart the game to turn it off)"));
	}
}

int32 OpenStations::Migration::TakeDroppedPieces(FString& OutSummary)
{
	if (GLog)
	{
		GLog->FlushThreadedLogs();
	}
	TMap<FString, int32> Counts;
	OSDroppedPieceLog().Take(Counts);
	int32 Total = 0;
	TArray<FString> Parts;
	for (const TPair<FString, int32>& Pair : Counts)
	{
		if (Pair.Key == TEXT("Build_TrainGantryMiddle_Cap"))
		{
			// Not a loss: every gantry closes its own beam end.
			UE_LOG(LogOpenStations, Log, TEXT("Converted save: %d Modular Stations gantry caps dropped (gantries close their own beam ends)"), Pair.Value);
			continue;
		}
		Parts.Add(FString::Printf(TEXT("%d x %s"), Pair.Value, *Pair.Key));
		Total += Pair.Value;
	}
	OutSummary = FString::Join(Parts, TEXT(", "));
	return Total;
}

void OpenStations::Migration::LogStartupState(bool bWanted)
{
	const bool bModularStations = IPluginManager::Get().FindEnabledPlugin(TEXT("ModularStations")).IsValid();
	UE_LOG(LogOpenStations, Log, TEXT("Modular Stations save conversion: option %s, Modular Stations %s -> %s"),
		bWanted ? TEXT("on") : TEXT("off"), bModularStations ? TEXT("installed") : TEXT("not installed"),
		GOSRedirectsActive ? TEXT("active") : TEXT("inactive"));
}

bool OpenStations::Migration::AreRedirectsActive()
{
	return GOSRedirectsActive;
}

int32 OpenStations::Migration::CountConverted(UWorld* World, const TSet<FName>& AlreadyConverted, TArray<FName>& OutNewNames, FString& OutSummary)
{
	TMap<FString, int32> PerClass;
	int32 Total = 0;
	for (TActorIterator<AFGBuildable> It(World); It; ++It)
	{
		// A converted piece keeps its Modular Stations object name in every later save; only new ones count.
		if (!OpenStations::IsOurs(*It) || AlreadyConverted.Contains(It->GetFName()))
		{
			continue;
		}
		const FString ActorName = It->GetName();
		for (const FOSMigrationRule& Rule : GOSMigrationRules)
		{
			if (ActorName.StartsWith(OSShortClassName(Rule.Old) + TEXT("_")))
			{
				FString Label = It->GetClass()->GetName();
				Label.RemoveFromStart(TEXT("Build_OS_"));
				Label.RemoveFromEnd(TEXT("_C"));
				PerClass.FindOrAdd(Label)++;
				OutNewNames.Add(It->GetFName());
				++Total;
				break;
			}
		}
	}
	TArray<FString> Parts;
	for (const TPair<FString, int32>& Pair : PerClass)
	{
		Parts.Add(FString::Printf(TEXT("%d x %s"), Pair.Value, *Pair.Key));
	}
	OutSummary = FString::Join(Parts, TEXT(", "));
	return Total;
}
