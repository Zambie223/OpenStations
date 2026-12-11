#include "OSLayoutModes.h"

#include "OpenStationsConstants.h"
#include "OpenStationsLog.h"

#include "Containers/StaticArray.h"
#include "Equipment/FGBuildGun.h"
#include "Equipment/FGBuildGunBuild.h"
#include "Hologram/FGBuildableHologram.h"
#include "Hologram/FGTrainPlatformHologram.h"
#include "Patching/NativeHookManager.h"
#include "HAL/PlatformTime.h"
#include "Hologram/FGHologram.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "TimerManager.h"

#define LOCTEXT_NAMESPACE "OpenStations"

UOSBuildMode_LoadingOnly::UOSBuildMode_LoadingOnly()
{
	mDisplayName = LOCTEXT("BuildModeLoadingOnly", "Loading Only (4 Inputs)");
}

UOSBuildMode_UnloadingOnly::UOSBuildMode_UnloadingOnly()
{
	mDisplayName = LOCTEXT("BuildModeUnloadingOnly", "Unloading Only (4 Outputs)");
}

#undef LOCTEXT_NAMESPACE

namespace
{
	struct FLayoutEntry
	{
		int32 Set;
		int32 Layout;
	};

	/** Every cargo layout class -> its set (CargoLayoutSets index) and layout; and per set its three classes. */
	TMap<const UClass*, FLayoutEntry> GLayoutByClass;
	TArray<TStaticArray<UClass*, 3>> GSetClasses;

	/** When each build gun last sampled a cargo base (FPlatformTime seconds), so a menu-pick reset doesn't undo it. */
	TMap<TWeakObjectPtr<AFGBuildGun>, double> GLastSample;

	/**
	 * The port markers on a cargo hologram (vanilla's SetupFactoryConnectionMesh / SetupPipeConnectionMesh): per port a
	 * frame and an "Arrows" mesh attached to the port's connection, in Hologram_Simple_Transparent_Input or _Output by the
	 * connection's direction. The hologram is the mixed class's, so its markers always say 2 in + 2 out; the layout modes
	 * restyle them (dev112 hologram look: loading-only and unloading-only looked like mixed). Each kind's look (material,
	 * place on its connection) is learnt from the hologram's own markers before the first restyle.
	 */
	struct FMarkerLook
	{
		TWeakObjectPtr<UMaterialInterface> Material;
		FTransform Relative;
		bool bSet = false;
	};
	struct FMarkerLooks
	{
		FMarkerLook Look[2][2];   // [0 input, 1 output][0 frame, 1 arrows]
	};
	TMap<TWeakObjectPtr<AActor>, FMarkerLooks> GMarkerLooks;

	/** 0 input, 1 output, -1 not a port marker (by its material). */
	int32 MarkerKind(const UStaticMeshComponent* Mesh)
	{
		const UMaterialInterface* Material = Mesh ? Mesh->GetMaterial(0) : nullptr;
		const FString Name = Material ? Material->GetName() : FString();
		return !Name.StartsWith(TEXT("Hologram_")) ? -1 : Name.EndsWith(TEXT("_Input")) ? 0 : Name.EndsWith(TEXT("_Output")) ? 1 : -1;
	}

	/** 0 input, 1 output, -1 unknown: the direction a connection was named for (Input0, PipeFactoryOutput1, ...). */
	int32 PortKind(const USceneComponent* Port)
	{
		const FString Name = Port ? Port->GetName() : FString();
		return Name.Contains(TEXT("Output")) ? 1 : Name.Contains(TEXT("Input")) ? 0 : -1;
	}

	int32 MarkerPart(const UStaticMeshComponent* Mesh)
	{
		return Mesh->GetStaticMesh() && Mesh->GetStaticMesh()->GetName() == TEXT("Arrows") ? 1 : 0;
	}

	/** Layout 0 mixed (each port as named), 1 loading-only (all inputs), 2 unloading-only (all outputs). */
	void RestylePortMarkers(AActor* Hologram, const int32 Layout)
	{
		for (auto It = GMarkerLooks.CreateIterator(); It; ++It)
		{
			if (!It.Key().IsValid())
			{
				It.RemoveCurrent();
			}
		}
		FMarkerLooks& Looks = GMarkerLooks.FindOrAdd(Hologram);
		TInlineComponentArray<UStaticMeshComponent*> Meshes(Hologram);
		for (UStaticMeshComponent* Mesh : Meshes)
		{
			const int32 Kind = MarkerKind(Mesh);
			if (Kind >= 0 && PortKind(Mesh->GetAttachParent()) == Kind)
			{
				FMarkerLook& Look = Looks.Look[Kind][MarkerPart(Mesh)];
				if (!Look.bSet)
				{
					Look.Material = Mesh->GetMaterial(0);
					Look.Relative = Mesh->GetRelativeTransform();
					Look.bSet = true;
				}
			}
		}
		for (UStaticMeshComponent* Mesh : Meshes)
		{
			const int32 Port = MarkerKind(Mesh) >= 0 ? PortKind(Mesh->GetAttachParent()) : -1;
			if (Port < 0)
			{
				continue;
			}
			const FMarkerLook& Look = Looks.Look[Layout == 1 ? 0 : Layout == 2 ? 1 : Port][MarkerPart(Mesh)];
			if (Look.bSet && Look.Material.IsValid())
			{
				Mesh->SetMaterial(0, Look.Material.Get());
				Mesh->SetRelativeTransform(Look.Relative);
			}
		}
	}

	/**
	 * Selects a layout's build mode on the gun's current hologram if that is one of our cargo bases: ours for loading-only
	 * and unloading-only, the hologram's default (mixed) otherwise. Retries a few times while a new hologram spawns.
	 */
	void SelectLayoutMode(TWeakObjectPtr<AFGBuildGun> WeakGun, const int32 Layout, const int32 TriesLeft, const TCHAR* Why)
	{
		AFGBuildGun* Gun = WeakGun.Get();
		if (!Gun)
		{
			return;
		}
		const UFGBuildGunStateBuild* Build = Cast<UFGBuildGunStateBuild>(Gun->GetCurrentState());
		AFGHologram* Hologram = Build ? Build->GetHologram() : nullptr;
		if (!Hologram || OpenStations::LayoutModes::LayoutOf(Hologram->GetBuildClass()) < 0)
		{
			if (TriesLeft > 0)
			{
				FTimerHandle Handle;
				Gun->GetWorldTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(Gun, [WeakGun, Layout, TriesLeft, Why]()
				{
					SelectLayoutMode(WeakGun, Layout, TriesLeft - 1, Why);
				}), 0.1f, false);
			}
			return;
		}
		const TSubclassOf<UFGBuildGunModeDescriptor> Mode = Layout > 0 ? TSubclassOf<UFGBuildGunModeDescriptor>(OpenStations::LayoutModes::ModeFor(Layout))
			: TSubclassOf<UFGBuildGunModeDescriptor>(Hologram->GetDefaultBuildGunMode());
		if (Mode && !Gun->IsCurrentBuildGunMode(Mode))
		{
			Gun->SetCurrentBuildGunMode(Mode);
			UE_LOG(LogOpenStations, Log, TEXT("Cargo layout (%s): build mode %s on %s"), Why, *GetNameSafe(Mode.Get()), *GetNameSafe(Hologram->GetBuildClass()));
		}
	}

	void ScheduleLayoutMode(AFGBuildGun* Gun, const int32 Layout, const float Delay, const TCHAR* Why)
	{
		TWeakObjectPtr<AFGBuildGun> WeakGun(Gun);
		FTimerHandle Handle;
		Gun->GetWorldTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(Gun, [WeakGun, Layout, Why]()
		{
			SelectLayoutMode(WeakGun, Layout, 5, Why);
		}), Delay, false);
	}

	/** Dev builds: logs each class swap (once per hologram and layout would be enough, but builds are rare). */
	void LogSwap(const AActor* Hologram, const UClass* From, const UClass* To, const AActor* Built)
	{
#if OPENSTATIONS_DEV_COMMANDS
		UE_LOG(LogOpenStations, Log, TEXT("Layout build mode: %s built %s instead of %s -> %s"), *GetNameSafe(Hologram), *GetNameSafe(To),
			*GetNameSafe(From), *GetNameSafe(Built));
#else
		(void)Hologram;
		(void)From;
		(void)To;
		(void)Built;
#endif
	}
}

void OpenStations::LayoutModes::ResolveClasses()
{
	if (GSetClasses.Num() == UE_ARRAY_COUNT(CargoLayoutSets))
	{
		return;
	}
	GLayoutByClass.Reset();
	GSetClasses.Reset();
	for (int32 Set = 0; Set < UE_ARRAY_COUNT(CargoLayoutSets); ++Set)
	{
		TStaticArray<UClass*, 3>& Classes = GSetClasses.AddDefaulted_GetRef();
		for (int32 Layout = 0; Layout < 3; ++Layout)
		{
			const TCHAR* Name = CargoLayoutSets[Set].Layouts[Layout];
			const FString Path = FString::Printf(TEXT("/OpenStations/Buildable/Base/Build_OS_%s.Build_OS_%s_C"), Name, Name);
			Classes[Layout] = TSoftClassPtr<UObject>(FSoftObjectPath(Path)).LoadSynchronous();
			if (Classes[Layout])
			{
				// Rooted: no recipe references the loading/unloading classes, so the garbage collector would purge them and
				// leave these pointers dangling (dev28 crash). ApplyBaseFootprints roots them as well.
				Classes[Layout]->AddToRoot();
				GLayoutByClass.Add(Classes[Layout], { Set, Layout });
			}
			else
			{
				UE_LOG(LogOpenStations, Error, TEXT("Could not load %s; its layout build mode won't work"), *Path);
			}
		}
	}
	UE_LOG(LogOpenStations, Log, TEXT("Cargo layout build modes: %d classes in %d sets"), GLayoutByClass.Num(), GSetClasses.Num());
}

int32 OpenStations::LayoutModes::LayoutOf(const UClass* Class)
{
	const FLayoutEntry* Entry = Class ? GLayoutByClass.Find(Class) : nullptr;
	return Entry ? Entry->Layout : -1;
}

UClass* OpenStations::LayoutModes::SiblingClass(const UClass* Class, const int32 Layout)
{
	const FLayoutEntry* Entry = Class ? GLayoutByClass.Find(Class) : nullptr;
	return Entry && Layout >= 0 && Layout < 3 ? GSetClasses[Entry->Set][Layout] : nullptr;
}

TSubclassOf<UFGHologramBuildModeDescriptor> OpenStations::LayoutModes::ModeFor(const int32 Layout)
{
	return Layout == 1 ? UOSBuildMode_LoadingOnly::StaticClass() : Layout == 2 ? UOSBuildMode_UnloadingOnly::StaticClass() : nullptr;
}

void OpenStations::LayoutModes::Install()
{
#if !WITH_EDITOR
	// The two modes on our cargo holograms. The vanilla train platform holograms (Holo_TrainPlatformCargo has no
	// Blueprint graph) don't override this; AFGBuildableHologram's own implementation is a real function of its own
	// (unlike AFGHologram's OnBuildModeChanged, whose empty body several functions share). Mixed is the default mode.
	SUBSCRIBE_METHOD_VIRTUAL_AFTER(AFGBuildableHologram::GetSupportedBuildModes_Implementation, GetMutableDefault<AFGBuildableHologram>(),
		[](const AFGBuildableHologram* Self, TArray<TSubclassOf<UFGBuildGunModeDescriptor>>& OutModes)
		{
			if (LayoutOf(Self->GetBuildClass()) >= 0)
			{
				OutModes.AddUnique(UOSBuildMode_LoadingOnly::StaticClass());
				OutModes.AddUnique(UOSBuildMode_UnloadingOnly::StaticClass());
			}
		});

	// Building in one of those modes places the sibling class. ConstructInstance reads the hologram's build class at this
	// point (mBuildClass, +0x428 in CL 520140) and SetBuildClass only stores it, so the swap holds for this build only and
	// is undone straight after. The mode is the owning build gun's, which the client sets on the server (reliable RPC)
	// before it asks for the build, so dedicated servers see it too. A hologram already holding a loading/unloading class
	// (a blueprint's) is left alone unless one of our modes is selected, which a blueprint's holograms never have.
	SUBSCRIBE_METHOD_VIRTUAL(AFGTrainPlatformHologram::Construct, GetMutableDefault<AFGTrainPlatformHologram>(),
		[](TCallScope<AActor*(*)(AFGTrainPlatformHologram*, TArray<AActor*>&, FNetConstructionID)>& Scope,
			AFGTrainPlatformHologram* Self, TArray<AActor*>& OutChildren, FNetConstructionID ConstructionID)
		{
			UClass* Original = Self->GetBuildClass();
			if (LayoutOf(Original) < 0)
			{
				return;
			}
			const int32 Wanted = Self->IsCurrentBuildMode(UOSBuildMode_LoadingOnly::StaticClass()) ? 1
				: Self->IsCurrentBuildMode(UOSBuildMode_UnloadingOnly::StaticClass()) ? 2 : -1;
			UClass* Sibling = Wanted >= 0 ? SiblingClass(Original, Wanted) : nullptr;
			if (!Sibling || Sibling == Original)
			{
				return;
			}
			// ConstructInstance asserts on a build class that isn't an actor class; never hand it anything doubtful.
			if (!IsValid(Sibling) || !Sibling->IsChildOf(AActor::StaticClass()))
			{
				UE_LOG(LogOpenStations, Error, TEXT("Layout build mode: %s is not a usable class; built the menu base instead"), *GetNameSafe(Sibling));
				return;
			}
			Self->SetBuildClass(Sibling);
			AActor* Built = Scope(Self, OutChildren, ConstructionID);
			Self->SetBuildClass(Original);
			LogSwap(Self, Original, Sibling, Built);
		});

	// The hologram's port markers follow the layout mode (RestylePortMarkers). Our train platform holograms use this
	// implementation (neither AFGTrainPlatformHologram nor Holo_TrainPlatformCargo overrides it). Only the mixed class's
	// holograms: a blueprint's loading/unloading class already shows its own markers.
	SUBSCRIBE_METHOD_VIRTUAL_AFTER(AFGBuildableHologram::OnBuildModeChanged, GetMutableDefault<AFGBuildableHologram>(),
		[](AFGBuildableHologram* Self, TSubclassOf<UFGHologramBuildModeDescriptor> Mode)
		{
			if (Self && LayoutOf(Self->GetBuildClass()) == 0)
			{
				RestylePortMarkers(Self, Mode == UOSBuildMode_LoadingOnly::StaticClass() ? 1 : Mode == UOSBuildMode_UnloadingOnly::StaticClass() ? 2 : 0);
			}
		});

	// Picking a cargo base from the build menu (or anything else that goes through GotoBuildState) starts in the mixed
	// layout, whatever mode the gun was left in (dev29: an unloading-only build left the gun in
	// that mode, and the next menu pick, even after a station in between, built unloading-only). The menu's Blueprint
	// calls GotoBuildState through its exec thunk (a real call, CL 520140). Skipped right after a sample, which selects
	// the sampled base's layout instead.
	SUBSCRIBE_METHOD_AFTER(AFGBuildGun::GotoBuildState, [](AFGBuildGun* Self, TSubclassOf<UFGRecipe> Recipe)
	{
		const double* Sampled = Self ? GLastSample.Find(Self) : nullptr;
		if (!Self || (Sampled && FPlatformTime::Seconds() - *Sampled < 1.0))
		{
			return;
		}
		ScheduleLayoutMode(Self, 0, 0.1f, TEXT("menu pick"));
	});

	// Sampling a cargo base (middle click) equips its menu recipe, which vanilla takes from the base's built-with recipe;
	// select the sampled base's layout too (mixed included). Later than the menu-pick reset, and after the new hologram
	// has spawned and taken its remembered mode.
	SUBSCRIBE_METHOD_VIRTUAL_AFTER(UFGBuildGunStateBuild::OnActorSampled_Implementation, GetMutableDefault<UFGBuildGunStateBuild>(),
		[](UFGBuildGunStateBuild* Self, AActor* Actor)
		{
			const int32 Layout = Actor ? LayoutOf(Actor->GetClass()) : -1;
			AFGBuildGun* Gun = Self ? Self->GetBuildGun() : nullptr;
			if (Layout < 0 || !Gun)
			{
				return;
			}
			GLastSample.Add(Gun, FPlatformTime::Seconds());
			ScheduleLayoutMode(Gun, Layout, 0.2f, TEXT("sample"));
		});
	UE_LOG(LogOpenStations, Log, TEXT("Installed the cargo layout build mode hooks (modes, port markers, construct swap, menu-pick reset, sampling)"));
#endif
}
