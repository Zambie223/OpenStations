#include "OpenStationsConfiguration.h"

#include "Configuration/ConfigManager.h"
#include "Configuration/Properties/ConfigPropertyBool.h"
#include "Configuration/Properties/ConfigPropertySection.h"
#include "Engine/GameInstance.h"

#define LOCTEXT_NAMESPACE "OpenStations"

const TCHAR* const UOpenStationsModConfiguration::ConvertModularStationsKey = TEXT("ConvertModularStations");
const TCHAR* const UOpenStationsModConfiguration::StationLightsKey = TEXT("StationLights");

UOpenStationsModConfiguration::UOpenStationsModConfiguration(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	ConfigId.ModReference = TEXT("OpenStations");
	DisplayName = LOCTEXT("ConfigName", "Open Stations");
	// The properties are subobjects of the section (not of this class), so SML's copy of the section copies them too.
	RootSection = ObjectInitializer.CreateDefaultSubobject<UConfigPropertySection>(this, TEXT("RootSection"));
	UConfigPropertyBool* Convert = ObjectInitializer.CreateDefaultSubobject<UConfigPropertyBool>(RootSection, TEXT("ConvertModularStations"));
	Convert->DisplayName = LOCTEXT("ConvertName", "Convert Modular Stations saves");
	Convert->Tooltip = LOCTEXT("ConvertTooltip",
		"When a save with Modular Stations pieces loads while Modular Stations is NOT installed, turn its bases, gantries and "
		"walkways into Open Stations pieces. A copy of the save from before the conversion is kept.\n"
		"Leave this off if you use both mods: with it off, Open Stations never touches Modular Stations pieces.\n"
		"Never active while Modular Stations is installed. Takes effect the next time a save loads.");
	Convert->DefaultValue = false;
	Convert->Value = false;
	Convert->bRequiresWorldReload = true;
	RootSection->SectionProperties.Add(ConvertModularStationsKey, Convert);

	UConfigPropertyBool* Lights = ObjectInitializer.CreateDefaultSubobject<UConfigPropertyBool>(RootSection, TEXT("StationLights"));
	Lights->DisplayName = LOCTEXT("LightsName", "Station lights");
	Lights->Tooltip = LOCTEXT("LightsTooltip",
		"Lights under gantries and middle spans, on at night while the station has power. They draw no power of their own.\n"
		"Turn off to save performance in very large rail yards. Only affects your own game.");
	Lights->DefaultValue = true;
	Lights->Value = true;
	Lights->bRequiresWorldReload = false;
	RootSection->SectionProperties.Add(StationLightsKey, Lights);
}

bool UOpenStationsModConfiguration::ShouldConvertModularStations(const UGameInstance* GameInstance)
{
	const UConfigManager* Configs = GameInstance ? GameInstance->GetSubsystem<UConfigManager>() : nullptr;
	const UConfigPropertySection* Root = Configs ? Configs->GetConfigurationRootSection(GetDefault<UOpenStationsModConfiguration>()->ConfigId) : nullptr;
	const UConfigPropertyBool* Convert = Root ? Cast<UConfigPropertyBool>(Root->SectionProperties.FindRef(ConvertModularStationsKey)) : nullptr;
	return Convert && Convert->Value;
}

UConfigPropertyBool* UOpenStationsModConfiguration::GetStationLightsProperty(const UGameInstance* GameInstance)
{
	const UConfigManager* Configs = GameInstance ? GameInstance->GetSubsystem<UConfigManager>() : nullptr;
	const UConfigPropertySection* Root = Configs ? Configs->GetConfigurationRootSection(GetDefault<UOpenStationsModConfiguration>()->ConfigId) : nullptr;
	return Root ? Cast<UConfigPropertyBool>(Root->SectionProperties.FindRef(StationLightsKey)) : nullptr;
}

bool UOpenStationsModConfiguration::AreStationLightsEnabled(const UGameInstance* GameInstance)
{
	const UConfigPropertyBool* Lights = GetStationLightsProperty(GameInstance);
	return !Lights || Lights->Value;
}

#undef LOCTEXT_NAMESPACE
