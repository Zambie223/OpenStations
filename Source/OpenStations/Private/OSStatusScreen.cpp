#include "OSStatusScreen.h"

#include "OpenStationsLog.h"

#include "Brushes/SlateColorBrush.h"
#include "Buildables/FGBuildableTrainPlatformCargo.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Font.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "FGInventoryComponent.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Net/UnrealNetwork.h"
#include "Rendering/DrawElements.h"
#include "Resources/FGItemDescriptor.h"
#include "Slate/WidgetRenderer.h"
#include "Styling/CoreStyle.h"
#include "TimerManager.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "OpenStations"

/** Named, and opened inside the functions only: these short names would clash with other files' in a unity build. */
namespace OSStatusScreenDetail
{
	/** Server: seconds between two looks at the platform. */
	constexpr float SamplePeriod = 2.0f;
	/** Belt rates are the average over this many samples (one minute): a belt delivers in single items. */
	constexpr int32 WindowSamples = 30;
	/** No rate before this many samples: the first ones would jump about. */
	constexpr int32 MinSamples = 5;
	/** Machines that draw: seconds between two looks at the player's distance (and the longest delay of a change). */
	constexpr float ViewPeriod = 0.5f;
	/** Painted when the player comes this near (cm); the texture goes past the second distance. */
	constexpr double PaintRange = 8000.0;
	constexpr double ReleaseRange = 10000.0;

	/** The face's shape is 288 x 180 cm (create_assets.py SCREEN_FACE). */
	const FIntPoint TargetSize(768, 480);
	/** The face (create_assets.py SCREEN_FACE_TAG). */
	const FName FaceTag(TEXT("OSScreenFace"));
	/** The engine's own material for widgets in the world: unlit, always in the game (UWidgetComponent refers to it). */
	const TCHAR* const FaceMaterialPath = TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Opaque_OneSided.Widget3DPassThrough_Opaque_OneSided");
	const FName FaceTextureParameter(TEXT("SlateUI"));
	const FName FaceTintParameter(TEXT("TintColorAndOpacity"));
	/** Over 1: an unlit surface is dim beside sunlit ones. */
	constexpr float FaceBrightness = 2.0f;
	/** The game's own text font; the engine's if it isn't there. */
	const TCHAR* const FontPath = TEXT("/Game/FactoryGame/Interface/Font/DescriptionText.DescriptionText");

	FLinearColor Srgb(const uint8 R, const uint8 G, const uint8 B) { return FLinearColor::FromSRGBColor(FColor(R, G, B)); }
	const FLinearColor Back = Srgb(12, 13, 15);
	const FLinearColor Orange = Srgb(250, 149, 73);
	const FLinearColor White = Srgb(238, 238, 238);
	const FLinearColor Grey = Srgb(150, 154, 160);
	const FLinearColor Dark = Srgb(44, 47, 52);
	const FLinearColor Blue = Srgb(92, 182, 242);
	const FLinearColor Green = Srgb(120, 200, 120);

	const FSlateBrush* Fill()
	{
		static const FSlateColorBrush Brush(FLinearColor::White);
		return &Brush;
	}

	FSlateFontInfo ScreenFont(const int32 Size)
	{
		static TWeakObjectPtr<UFont> Font;
		if (!Font.IsValid())
		{
			Font = LoadObject<UFont>(nullptr, FontPath);
		}
		return Font.IsValid() ? FSlateFontInfo(Font.Get(), Size) : FCoreStyle::GetDefaultFontStyle("Bold", Size);
	}

	/** One renderer for every screen; it lives as long as the game (its buffers wait for each other by themselves). */
	FWidgetRenderer& ScreenRenderer()
	{
		static FWidgetRenderer* Renderer = new FWidgetRenderer(false);
		return *Renderer;
	}

	/** A filled triangle, point down (into the platform) or up (out of it): the game's font has no such sign. */
	class SOSArrow : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SOSArrow) : _Up(false) {}
			SLATE_ARGUMENT(bool, Up)
			SLATE_ARGUMENT(FLinearColor, Color)
		SLATE_END_ARGS()

		void Construct(const FArguments& Args)
		{
			bUp = Args._Up;
			Tint = Args._Color;
		}
		virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(30.0, 26.0); }
		virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&, FSlateWindowElementList& Out, const int32 LayerId,
			const FWidgetStyle&, bool) const override
		{
			const FVector2D Size = Geometry.GetLocalSize();
			const int32 Rows = FMath::Max(1, FMath::RoundToInt32(Size.Y));
			for (int32 Row = 0; Row < Rows; ++Row)
			{
				const double Part = (Row + 0.5) / Rows;
				const double Width = Size.X * (bUp ? Part : 1.0 - Part);
				FSlateDrawElement::MakeBox(Out, LayerId, Geometry.ToPaintGeometry(FVector2f(static_cast<float>(Width), 1.0f), FSlateLayoutTransform(FVector2f(static_cast<float>((Size.X - Width) * 0.5), static_cast<float>(Row)))),
					Fill(), ESlateDrawEffect::None, Tint);
			}
			return LayerId + 1;
		}

	private:
		bool bUp = false;
		FLinearColor Tint = FLinearColor::White;
	};

	TSharedRef<SWidget> Text(const FText& Shown, const int32 Size, const FLinearColor& Color)
	{
		return SNew(STextBlock).Text(Shown).Font(ScreenFont(Size)).ColorAndOpacity(Color).OverflowPolicy(ETextOverflowPolicy::Ellipsis);
	}

	TSharedRef<SWidget> Bar(const float Part, const float Height, const FLinearColor& Color)
	{
		const float Filled = FMath::Clamp(Part, 0.0f, 1.0f);
		return SNew(SBox).HeightOverride(Height)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(FMath::Max(Filled, 0.0001f))[SNew(SImage).Image(Fill()).ColorAndOpacity(Color)]
			+ SHorizontalBox::Slot().FillWidth(FMath::Max(1.0f - Filled, 0.0001f))[SNew(SImage).Image(Fill()).ColorAndOpacity(Dark)]
		];
	}
}

AOSStatusScreen::AOSStatusScreen(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
}

void AOSStatusScreen::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AOSStatusScreen, mData);
}

void AOSStatusScreen::BeginPlay()
{
	using namespace OSStatusScreenDetail;
	Super::BeginPlay();
	// Spread out, so a yard's screens don't all work in the same frame.
	if (HasAuthority())
	{
		GetWorldTimerManager().SetTimer(mSampleTimer, this, &AOSStatusScreen::Sample, SamplePeriod, true, FMath::FRandRange(0.2f, SamplePeriod));
	}
	if (!IsNetMode(NM_DedicatedServer) && FApp::CanEverRender())
	{
		UpdateView();
		GetWorldTimerManager().SetTimer(mViewTimer, this, &AOSStatusScreen::UpdateView, ViewPeriod, true, FMath::FRandRange(0.05f, ViewPeriod));
	}
}

void AOSStatusScreen::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	GetWorldTimerManager().ClearTimer(mSampleTimer);
	GetWorldTimerManager().ClearTimer(mViewTimer);
	ListenTo(nullptr);
	ReleaseTarget();
	Super::EndPlay(EndPlayReason);
}

// ---- Server ----

void AOSStatusScreen::ListenTo(UFGInventoryComponent* Inventory)
{
	UFGInventoryComponent* Before = mListening.Get();
	if (Before == Inventory)
	{
		return;
	}
	if (Before)
	{
		Before->OnItemAddedDelegate.RemoveDynamic(this, &AOSStatusScreen::OnItemsAdded);
		Before->OnItemRemovedDelegate.RemoveDynamic(this, &AOSStatusScreen::OnItemsRemoved);
	}
	mListening = Inventory;
	mAddedSinceSample = 0;
	mRemovedSinceSample = 0;
	mWindow.Reset();
	mWindowNext = 0;
	if (Inventory)
	{
		Inventory->OnItemAddedDelegate.AddUniqueDynamic(this, &AOSStatusScreen::OnItemsAdded);
		Inventory->OnItemRemovedDelegate.AddUniqueDynamic(this, &AOSStatusScreen::OnItemsRemoved);
	}
}

bool AOSStatusScreen::IsTrainTransfer() const
{
	const AFGBuildableTrainPlatformCargo* Platform = Cast<AFGBuildableTrainPlatformCargo>(mBase.Get());
	return Platform && Platform->IsLoadUnloading();
}

void AOSStatusScreen::OnItemsAdded(TSubclassOf<UFGItemDescriptor>, const int32 NumAdded, UFGInventoryComponent* SourceInventory)
{
	// Only the belts, which bring one item at a time. A player's hand names the other inventory, but not always: sorting and
	// splitting move whole stacks without one. A train is neither.
	if (NumAdded == 1 && !SourceInventory && !IsTrainTransfer())
	{
		mAddedSinceSample += NumAdded;
	}
}

void AOSStatusScreen::OnItemsRemoved(TSubclassOf<UFGItemDescriptor>, const int32 NumRemoved, UFGInventoryComponent* TargetInventory)
{
	if (NumRemoved == 1 && !TargetInventory && !IsTrainTransfer())
	{
		mRemovedSinceSample += NumRemoved;
	}
}

void AOSStatusScreen::Sample()
{
	using namespace OSStatusScreenDetail;
	FOSScreenData Now;
	const AFGBuildableTrainPlatformCargo* Platform = Cast<AFGBuildableTrainPlatformCargo>(GetBase());
	UFGInventoryComponent* Inventory = Platform ? Platform->GetInventory() : nullptr;
	ListenTo(Inventory);
	if (Inventory)
	{
		Now.bValid = true;
		Now.bFluid = GetBaseKind(Platform) == EOSBaseKind::Fluid;
		Now.bLoadsTrains = Platform->GetIsInLoadMode();

		double Filled = 0.0;
		const int32 Slots = Inventory->GetSizeLinear();
		TArray<FOSScreenItem> Kinds;
		for (int32 Index = 0; Index < Slots; ++Index)
		{
			FInventoryStack Stack;
			if (!Inventory->GetStackFromIndex(Index, Stack) || !Stack.HasItems())
			{
				continue;
			}
			const TSubclassOf<UFGItemDescriptor> Item = Stack.Item.GetItemClass();
			Filled += static_cast<double>(Stack.NumItems) / FMath::Max(1, Inventory->GetSlotSize(Index, Item));
			FOSScreenItem* Kind = Kinds.FindByPredicate([Item](const FOSScreenItem& Entry) { return Entry.Item == Item; });
			if (!Kind)
			{
				Kind = &Kinds.AddDefaulted_GetRef();
				Kind->Item = Item;
			}
			Kind->Amount += Stack.NumItems;
		}
		// Equal amounts keep one order, or two of them could swap places at every sample.
		Kinds.Sort([](const FOSScreenItem& A, const FOSScreenItem& B)
		{
			return A.Amount != B.Amount ? A.Amount > B.Amount : A.Item->GetFName().LexicalLess(B.Item->GetFName());
		});
		Now.MoreKinds = static_cast<uint8>(FMath::Clamp(Kinds.Num() - MaxItems, 0, 255));
		Kinds.SetNum(FMath::Min(Kinds.Num(), MaxItems));
		Now.Items = MoveTemp(Kinds);
		// Not 100 before it is full, nor 0 while something is in it.
		const double Part = Slots > 0 ? 100.0 * Filled / Slots : 0.0;
		Now.FillPercent = static_cast<uint8>(FMath::Clamp(Part >= 99.0 ? FMath::FloorToInt32(Part + 0.0001) : FMath::CeilToInt32(Part - 0.5), Part > 0.0 ? 1 : 0, 100));

		if (Now.bFluid)
		{
			Now.InPerMinute = FMath::RoundToInt32(Platform->GetInflowRate() * 60.0f);
			Now.OutPerMinute = FMath::RoundToInt32(Platform->GetOutflowRate() * 60.0f);
		}
		else
		{
			const TPair<int32, int32> Counted(mAddedSinceSample.exchange(0), mRemovedSinceSample.exchange(0));
			if (mWindow.Num() < WindowSamples)
			{
				mWindow.Add(Counted);
			}
			else
			{
				mWindow[mWindowNext] = Counted;
				mWindowNext = (mWindowNext + 1) % WindowSamples;
			}
			if (mWindow.Num() >= MinSamples)
			{
				int64 In = 0;
				int64 Out = 0;
				for (const TPair<int32, int32>& Entry : mWindow)
				{
					In += Entry.Key;
					Out += Entry.Value;
				}
				const double ToMinute = 60.0 / (mWindow.Num() * SamplePeriod);
				Now.InPerMinute = FMath::RoundToInt32(In * ToMinute);
				Now.OutPerMinute = FMath::RoundToInt32(Out * ToMinute);
			}
		}
	}
	if (Now == mData)
	{
		return;
	}
	mData = MoveTemp(Now);
	ForceNetUpdate();  // buildables are net-dormant; this flushes it
	OnRep_Data();
}

// ---- Machines that draw ----

void AOSStatusScreen::OnRep_Data()
{
	bRepaint = true;
}

void AOSStatusScreen::UpdateView()
{
	using namespace OSStatusScreenDetail;
	if (!mFaceMaterial)
	{
		TInlineComponentArray<UStaticMeshComponent*> Parts(this);
		for (UStaticMeshComponent* Part : Parts)
		{
			if (Part && Part->ComponentHasTag(FaceTag))
			{
				if (UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, FaceMaterialPath))
				{
					mFaceMaterial = UMaterialInstanceDynamic::Create(Material, this);
					mFaceMaterial->SetVectorParameterValue(FaceTintParameter, FLinearColor::Black);
				}
				break;
			}
		}
		if (!mFaceMaterial)
		{
			UE_LOG(LogOpenStations, Warning, TEXT("%s: no screen face or no %s; it stays blank"), *GetName(), FaceMaterialPath);
			GetWorldTimerManager().ClearTimer(mViewTimer);
			return;
		}
	}
	// Again if the game put its own material back (the build effect does).
	TInlineComponentArray<UStaticMeshComponent*> Parts(this);
	for (UStaticMeshComponent* Part : Parts)
	{
		if (Part && Part->ComponentHasTag(FaceTag) && Part->GetMaterial(0) != mFaceMaterial)
		{
			Part->SetMaterial(0, mFaceMaterial);
		}
	}
	const APlayerController* Player = GetWorld()->GetFirstPlayerController();
	if (!Player || !Player->PlayerCameraManager)
	{
		return;
	}
	const double Distance = FVector::Dist(Player->PlayerCameraManager->GetCameraLocation(), GetActorLocation());
	if (Distance > ReleaseRange)
	{
		ReleaseTarget();
	}
	else if (Distance <= PaintRange && (bRepaint || !mTarget))
	{
		Paint();
	}
}

void AOSStatusScreen::ReleaseTarget()
{
	using namespace OSStatusScreenDetail;
	if (!mTarget)
	{
		return;
	}
	if (mFaceMaterial)
	{
		mFaceMaterial->ClearParameterValues();
		mFaceMaterial->SetVectorParameterValue(FaceTintParameter, FLinearColor::Black);
	}
	mTarget->ReleaseResource();
	mTarget = nullptr;
}

void AOSStatusScreen::Paint()
{
	using namespace OSStatusScreenDetail;
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}
	if (!mTarget)
	{
		mTarget = NewObject<UTextureRenderTarget2D>(this);
		mTarget->ClearColor = Back;
		mTarget->bAutoGenerateMips = true;   // or the text flickers from a distance
		mTarget->Filter = TF_Trilinear;
		mTarget->InitCustomFormat(TargetSize.X, TargetSize.Y, FSlateApplication::Get().GetRenderer()->GetSlateRecommendedColorFormat(), false);
		mTarget->UpdateResourceImmediate(true);
	}
	bRepaint = false;
	TArray<TSharedRef<FSlateBrush>> Icons;   // the images only point at their brushes
	ScreenRenderer().DrawWidget(mTarget, MakeContent(Icons), FVector2D(TargetSize), 0.0f);
	mTarget->UpdateResourceImmediate(false);   // the smaller mips
	mFaceMaterial->SetTextureParameterValue(FaceTextureParameter, mTarget);
	mFaceMaterial->SetVectorParameterValue(FaceTintParameter, FLinearColor(FaceBrightness, FaceBrightness, FaceBrightness, 1.0f));
}

TSharedRef<SWidget> AOSStatusScreen::MakeContent(TArray<TSharedRef<FSlateBrush>>& OutIcons) const
{
	using namespace OSStatusScreenDetail;
	const FOSScreenData& Data = mData;
	const FLinearColor Accent = Data.bFluid ? Blue : Orange;
	auto Amount = [&Data](const int32 Count)
	{
		return Data.bFluid ? FText::Format(LOCTEXT("ScreenVolume", "{0} m\u00B3"), FText::AsNumber(FMath::RoundToInt32(Count / 1000.0))) : FText::AsNumber(Count);
	};
	auto Rate = [&Data](const int32 PerMinute)
	{
		return Data.bFluid ? FText::Format(LOCTEXT("ScreenFlow", "{0} m\u00B3/min"), FText::AsNumber(PerMinute))
			: FText::Format(LOCTEXT("ScreenRate", "{0}/min"), FText::AsNumber(PerMinute));
	};

	TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
	int64 Largest = 1;
	for (const FOSScreenItem& Entry : Data.Items)
	{
		Largest = FMath::Max<int64>(Largest, Entry.Amount);
	}
	for (const FOSScreenItem& Entry : Data.Items)
	{
		TSharedRef<FSlateBrush> Icon = MakeShared<FSlateBrush>();
		UTexture2D* Picture = UFGItemDescriptor::GetSmallIcon(Entry.Item);
		Icon->SetResourceObject(Picture);
		Icon->ImageSize = FVector2f(56.0f, 56.0f);
		Icon->DrawAs = Picture ? ESlateBrushDrawType::Image : ESlateBrushDrawType::NoDrawType;
		OutIcons.Add(Icon);
		Rows->AddSlot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 12.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBorder).BorderImage(Fill()).BorderBackgroundColor(Dark).Padding(4.0f)
				[
					SNew(SBox).WidthOverride(56.0f).HeightOverride(56.0f)[SNew(SImage).Image(&Icon.Get())]
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(16.0f, 0.0f, 0.0f, 0.0f).VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f)[Text(UFGItemDescriptor::GetItemName(Entry.Item), 26, White)]
					+ SHorizontalBox::Slot().AutoWidth().Padding(16.0f, 0.0f, 0.0f, 0.0f)[Text(Amount(Entry.Amount), 26, White)]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 0.0f)[Bar(static_cast<float>(static_cast<double>(Entry.Amount) / Largest), 8.0f, Grey)]
			]
		];
	}
	if (Data.Items.Num() == 0)
	{
		Rows->AddSlot().FillHeight(1.0f).HAlign(HAlign_Center).VAlign(VAlign_Center)[Text(LOCTEXT("ScreenEmpty", "Empty"), 34, Grey)];
	}
	else if (Data.MoreKinds > 0)
	{
		Rows->AddSlot().AutoHeight()[Text(FText::Format(LOCTEXT("ScreenMore", "and {0} more"), FText::AsNumber(Data.MoreKinds)), 18, Grey)];
	}

	auto Flow = [&Rate](const bool bOut, const int32 PerMinute)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SOSArrow).Up(bOut).Color(bOut ? Orange : Green)]
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(14.0f, 0.0f, 0.0f, 0.0f)
			[
				Text(FText::Format(bOut ? LOCTEXT("ScreenOut", "Out {0}") : LOCTEXT("ScreenIn", "In {0}"), Rate(PerMinute)), 26, White)
			];
	};

	return SNew(SBorder).BorderImage(Fill()).BorderBackgroundColor(Orange).Padding(6.0f)
	[
		SNew(SBorder).BorderImage(Fill()).BorderBackgroundColor(Back).Padding(FMargin(24.0f, 12.0f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					Text(!Data.bValid ? FText::GetEmpty() : Data.bLoadsTrains ? LOCTEXT("ScreenLoads", "Loads trains") : LOCTEXT("ScreenUnloads", "Unloads trains"), 28, Orange)
				]
				+ SHorizontalBox::Slot().AutoWidth()[Text(FText::Format(LOCTEXT("ScreenFull", "{0} % full"), FText::AsNumber(Data.FillPercent)), 28, White)]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 8.0f, 0.0f, 16.0f)[Bar(Data.FillPercent / 100.0f, 24.0f, Accent)]
			+ SVerticalBox::Slot().FillHeight(1.0f)[Rows]
			+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(3.0f)[SNew(SImage).Image(Fill()).ColorAndOpacity(Dark)]]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 8.0f, 0.0f, 0.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f)[Flow(false, Data.InPerMinute)]
				+ SHorizontalBox::Slot().FillWidth(1.0f)[Flow(true, Data.OutPerMinute)]
			]
		]
	];
}

FString AOSStatusScreen::Describe() const
{
	FString Items;
	for (const FOSScreenItem& Entry : mData.Items)
	{
		Items += FString::Printf(TEXT("%s%s %d"), Items.IsEmpty() ? TEXT("") : TEXT(", "), *GetNameSafe(Entry.Item.Get()), Entry.Amount);
	}
	return FString::Printf(TEXT("%s, %s, %d%% full, [%s] +%d kinds, in %d out %d per min"), mData.bValid ? TEXT("valid") : TEXT("no platform"),
		mData.bLoadsTrains ? TEXT("loads") : TEXT("unloads"), mData.FillPercent, *Items, mData.MoreKinds, mData.InPerMinute, mData.OutPerMinute);
}

#undef LOCTEXT_NAMESPACE
