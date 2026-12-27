#include "OSLoaderSounds.h"

#include "OpenStationsLog.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

// Named, not anonymous: unity builds put this file together with others (dev157: ReadFloat and Slots clashed).
namespace OSLoaderSoundsImpl
{
	using OpenStations::LoaderSounds::ECue;

	/** Vanilla's truck station arm (LoadingStation_Truck); one event per cue, in ECue's order. */
	const TCHAR* const EventFolder = TEXT("/Game/WwiseAudio/Events/Buildable/Factory/LoadStation/LoadingStation_Truck/");
	const TCHAR* const EventNames[] = {
		TEXT("Door_Open"),            // HatchOpen
		TEXT("Door_Close"),           // HatchClose
		TEXT("Arm_Grip_Box"),         // Grip
		TEXT("Arm_Unload_Box"),       // Release
		TEXT("Arm_Pickup_Box"),       // Pickup
		TEXT("Drop_Box_Impact"),      // SetDown
		TEXT("Traverse_Backwards"),   // TraverseIn: toward the base
		TEXT("Traverse_Forward"),     // TraverseOut: toward the car
		TEXT("Arm_Impact_Back"),      // EndStop
	};
	static_assert(UE_ARRAY_COUNT(EventNames) == static_cast<int32>(ECue::Count), "one event per cue");

	/** Every sound is stopped this long after it starts at the latest, so a looping event can't play on. */
	constexpr float MaxSoundSeconds = 4.0f;

	struct FEventSlot
	{
		TWeakObjectPtr<UObject> Event;   // the game may unload it, e.g. on the way to the main menu: then it's loaded again
		bool bMissing = false;           // looked for and not there: not tried again
	};
	FEventSlot EventSlots[static_cast<int32>(ECue::Count)];

	/**
	 * The game's Wwise calls, checked against the parameters this file sets; null if anything differs. The game's Wwise
	 * (CSS-modified) has no PostEventAtLocation (it's in an #if 0; dev158 found it missing): PostAkEventAtLocation spawns
	 * an AkComponent at the spot that posts the event and destroys itself when the event ends; its Stop ends it early.
	 */
	struct FWwise
	{
		UObject* Statics = nullptr;
		UFunction* PostAtLocation = nullptr;
		UFunction* Stop = nullptr;
		bool bTried = false;
	};
	FWwise Wwise;

	bool HasParam(const UFunction* Function, const TCHAR* Name, const FFieldClass* Type, const UScriptStruct* Struct = nullptr)
	{
		const FProperty* Property = Function->FindPropertyByName(Name);
		if (!Property || !Property->HasAnyPropertyFlags(CPF_Parm) || !Property->IsA(Type))
		{
			return false;
		}
		const FStructProperty* AsStruct = CastField<FStructProperty>(Property);
		return !Struct || (AsStruct && AsStruct->Struct == Struct);
	}

	/** Every parameter of Function, for the log when the check fails. */
	FString DescribeParams(const UFunction* Function)
	{
		if (!Function)
		{
			return TEXT("missing");
		}
		TArray<FString> Parts;
		for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
		{
			Parts.Add(FString::Printf(TEXT("%s %s"), *It->GetClass()->GetName(), *It->GetName()));
		}
		return FString::Join(Parts, TEXT(", "));
	}

	const FWwise& GetWwise()
	{
		if (Wwise.bTried)
		{
			return Wwise;
		}
		Wwise.bTried = true;
		UClass* StaticsClass = FindObject<UClass>(nullptr, TEXT("/Script/AkAudio.AkGameplayStatics"));
		UClass* ComponentClass = FindObject<UClass>(nullptr, TEXT("/Script/AkAudio.AkComponent"));
		UFunction* Post = StaticsClass ? StaticsClass->FindFunctionByName(TEXT("PostAkEventAtLocation")) : nullptr;
		UFunction* Stop = ComponentClass ? ComponentClass->FindFunctionByName(TEXT("Stop")) : nullptr;
		const bool bPostOk = Post && HasParam(Post, TEXT("WorldContextObject"), FObjectPropertyBase::StaticClass())
			&& HasParam(Post, TEXT("AkEvent"), FObjectPropertyBase::StaticClass())
			&& HasParam(Post, TEXT("Location"), FStructProperty::StaticClass(), TBaseStructure<FVector>::Get())
			&& HasParam(Post, TEXT("Orientation"), FStructProperty::StaticClass(), TBaseStructure<FRotator>::Get())
			&& CastField<FObjectPropertyBase>(Post->GetReturnProperty());
		const bool bStopOk = Stop && Stop->ParmsSize == 0;
		if (!bPostOk || !bStopOk)
		{
			UE_LOG(LogOpenStations, Warning, TEXT("LOADER SOUND: Wwise functions not as expected (post: %s; stop: %s): the loaders stay silent"),
				*DescribeParams(Post), *DescribeParams(Stop));
			return Wwise;
		}
		Wwise.Statics = StaticsClass->GetDefaultObject();
		Wwise.PostAtLocation = Post;
		Wwise.Stop = Stop;
		return Wwise;
	}

	/** Calls Function on Object: every parameter initialized, Set fills them in; Read reads them back before they go. */
	template <typename TSet, typename TRead>
	void Call(UObject* Object, UFunction* Function, TSet&& Set, TRead&& Read)
	{
		uint8* Parms = static_cast<uint8*>(FMemory_Alloca_Aligned(FMath::Max<int32>(Function->ParmsSize, 1), Function->GetMinAlignment()));
		FMemory::Memzero(Parms, Function->ParmsSize);
		for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
		{
			It->InitializeValue_InContainer(Parms);
		}
		Set(Parms);
		Object->ProcessEvent(Function, Parms);
		Read(Parms);
		for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
		{
			It->DestroyValue_InContainer(Parms);
		}
	}

	template <typename T>
	void SetValue(UFunction* Function, uint8* Parms, const TCHAR* Name, const T& Value)
	{
		*Function->FindPropertyByName(Name)->ContainerPtrToValuePtr<T>(Parms) = Value;
	}

	void SetObject(UFunction* Function, uint8* Parms, const TCHAR* Name, UObject* Value)
	{
		CastField<FObjectPropertyBase>(Function->FindPropertyByName(Name))->SetObjectPropertyValue_InContainer(Parms, Value);
	}

	float ReadFloat(const UObject* Object, const TCHAR* Name)
	{
		const FFloatProperty* Property = CastField<FFloatProperty>(Object->GetClass()->FindPropertyByName(Name));
		return Property ? Property->GetPropertyValue_InContainer(Object) : -1.0f;
	}

	UObject* Resolve(ECue Cue)
	{
		FEventSlot& Slot = EventSlots[static_cast<int32>(Cue)];
		if (UObject* Loaded = Slot.Event.Get())
		{
			return Loaded;
		}
		if (Slot.bMissing)
		{
			return nullptr;
		}
		const FString Name = FString(TEXT("Play_F_LoadingStation_Truck_")) + EventNames[static_cast<int32>(Cue)];
		const FString Path = FString(EventFolder) + Name + TEXT(".") + Name;
		UObject* Event = LoadObject<UObject>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Event)
		{
			Slot.bMissing = true;
			UE_LOG(LogOpenStations, Warning, TEXT("LOADER SOUND: %s not found, that step stays silent"), *Name);
			return nullptr;
		}
		const FBoolProperty* Infinite = CastField<FBoolProperty>(Event->GetClass()->FindPropertyByName(TEXT("IsInfinite")));
		UE_LOG(LogOpenStations, Log, TEXT("LOADER SOUND %s: %.2f..%.2f s%s"), *Name, ReadFloat(Event, TEXT("MinimumDuration")),
			ReadFloat(Event, TEXT("MaximumDuration")), Infinite && Infinite->GetPropertyValue_InContainer(Event) ? TEXT(", loops (stopped after its step)") : TEXT(""));
		Slot.Event = Event;
		return Event;
	}
}

bool OpenStations::LoaderSounds::Play(const UObject* WorldContext, ECue Cue, const FVector& Location, float StopAfter)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (!World || !World->IsGameWorld() || World->IsNetMode(NM_DedicatedServer) || Cue >= ECue::Count)
	{
		return false;
	}
	const OSLoaderSoundsImpl::FWwise& Api = OSLoaderSoundsImpl::GetWwise();
	UObject* Event = Api.PostAtLocation ? OSLoaderSoundsImpl::Resolve(Cue) : nullptr;
	if (!Event)
	{
		return false;
	}
	UFunction* Post = Api.PostAtLocation;
	UObject* Source = nullptr;
	OSLoaderSoundsImpl::Call(Api.Statics, Post, [Post, Event, &Location, World](uint8* Parms)
	{
		OSLoaderSoundsImpl::SetObject(Post, Parms, TEXT("WorldContextObject"), World);
		OSLoaderSoundsImpl::SetObject(Post, Parms, TEXT("AkEvent"), Event);
		OSLoaderSoundsImpl::SetValue(Post, Parms, TEXT("Location"), Location);
		OSLoaderSoundsImpl::SetValue(Post, Parms, TEXT("Orientation"), FRotator::ZeroRotator);
	}, [Post, &Source](uint8* Parms)
	{
		Source = CastField<FObjectPropertyBase>(Post->GetReturnProperty())->GetObjectPropertyValue_InContainer(Parms);
	});
	if (!Source)
	{
		return false;   // not posted (no sound engine, or the event wasn't loaded)
	}
	// Stopped once its step is over (StopAfter), or after MaxSoundSeconds at the latest; the component destroys itself
	// when the event ends, so a sound that's over by then is already gone.
	const float Seconds = StopAfter > 0.0f ? FMath::Min(StopAfter, OSLoaderSoundsImpl::MaxSoundSeconds) : OSLoaderSoundsImpl::MaxSoundSeconds;
	FTimerHandle Handle;
	World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [WeakSource = TWeakObjectPtr<UObject>(Source)]()
	{
		UObject* Playing = WeakSource.Get();
		if (Playing && OSLoaderSoundsImpl::Wwise.Stop)
		{
			Playing->ProcessEvent(OSLoaderSoundsImpl::Wwise.Stop, nullptr);
		}
	}), Seconds, false);
	return true;
}

const TCHAR* OpenStations::LoaderSounds::CueName(ECue Cue)
{
	return Cue < ECue::Count ? OSLoaderSoundsImpl::EventNames[static_cast<int32>(Cue)] : TEXT("?");
}

#if OPENSTATIONS_DEV_COMMANDS
int32 OpenStations::LoaderSounds::DevUnloadedEvents()
{
	int32 Unloaded = 0;
	for (const OSLoaderSoundsImpl::FEventSlot& Slot : OSLoaderSoundsImpl::EventSlots)
	{
		Unloaded += Slot.Event.IsStale() ? 1 : 0;
	}
	return Unloaded;
}
#endif
