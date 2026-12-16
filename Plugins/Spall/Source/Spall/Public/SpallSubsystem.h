#pragma once

// The world's panel registry and the one seam the network will plug into (SPEC-spall-panel, tasks/poc.md).
//
// Every event a game makes goes through ISpallEventRouter. The proof of concept ships only FSpallLocalRouter, which
// applies each event to its panel at once: there is no prediction, no replicated log and no snapshot yet. The net
// module will replace the router (client: predict + report; server: append to the log) without changing callers.

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "SpallPanel.h"
#include "SpallTypes.h"
#include "SpallSubsystem.generated.h"

class UStaticMesh;

class AController;

DECLARE_MULTICAST_DELEGATE_TwoParams(FSpallPieceDropped, ASpallPanel*, const FSpallPiece&);

/** Where events go. One per world; the subsystem owns it. */
class SPALL_API ISpallEventRouter
{
public:
	virtual ~ISpallEventRouter() = default;

	/** A hit a player made (a client predicts and reports it; the server appends it). */
	virtual void SubmitHit(ASpallPanel& Panel, const FSpallEvent& Event, AController* Instigator) = 0;

	/** An event only the server may make: explosions, melee, hard breaches. */
	virtual void SubmitAuthoritative(ASpallPanel& Panel, const FSpallEvent& Event) = 0;

	/** True where SubmitAuthoritative may be called (the server, a standalone game, an editor world). */
	virtual bool HasAuthority(const UWorld& World) const;

	virtual FName GetName() const = 0;
};

/** The proof of concept's router: every event is applied to its panel immediately, on this machine only. */
class SPALL_API FSpallLocalRouter : public ISpallEventRouter
{
public:
	virtual void SubmitHit(ASpallPanel& Panel, const FSpallEvent& Event, AController* Instigator) override;
	virtual void SubmitAuthoritative(ASpallPanel& Panel, const FSpallEvent& Event) override;
	virtual FName GetName() const override { return TEXT("Local"); }
};

UCLASS()
class SPALL_API USpallSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	static USpallSubsystem* Get(const UObject* WorldContext);

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// ---- Registry (PanelId -> panel; ids are saved per map, SPEC S-R2) -------------------------------------------

	/** Idempotent; a panel whose id changed is moved. On a clash the first panel keeps the id and an error is logged. */
	void RegisterPanel(ASpallPanel* Panel);
	void UnregisterPanel(ASpallPanel* Panel);
	ASpallPanel* FindPanel(int32 PanelId) const;
	TArray<ASpallPanel*> GetPanels() const;
	int32 NumPanels() const { return Panels.Num(); }

	// ---- Events ---------------------------------------------------------------------------------------------------

	/** Routes an event to its panel. False when no panel has the event's id, or an authoritative event is refused. */
	bool SubmitEvent(const FSpallEvent& Event, AController* Instigator, bool bAuthoritative);

	/** In a networked world (not standalone): installs the net router, and the server spawns the world's log. */
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

	/** The world's replicated log (null in standalone worlds, and on a client until it has arrived). */
	class ASpallNetState* GetNetState() const;
	void SetNetState(class ASpallNetState* State);

	ISpallEventRouter& GetRouter() const { return *Router; }
	/** Replaces the router (the net module, tests). Null restores the local router. */
	void SetRouter(TSharedPtr<ISpallEventRouter> NewRouter);

	/** Every applied change of every panel in this world: sound, AI, rules. */
	FSpallPanelChanged OnPanelChanged;
	/** Each piece that fell out whole (bDropped), after OnPanelChanged. */
	FSpallPieceDropped OnPieceDropped;
	/** Every applied event, also one that changed nothing (a shot into metal still sounds). Fires before OnPanelChanged. */
	FSpallPanelChanged OnEventApplied;

	/** Called by panels when they publish a change. */
	void NotifyChanged(ASpallPanel* Panel, const FSpallChange& Change);
	void NotifyApplied(ASpallPanel* Panel, const FSpallChange& Change);

	// ---- Boxes for untouched sheets and tiles (tasks/optimization_plan.md O2) ------------------------------------

	/** The box (Spall::BuildTileBox) for a WidthCm x HeightCm piece of a sheet ThicknessCm thick whose texture repeats
	 *  every UVScaleCm, its corner at (U0Cm, V0Cm): built once per world for each size, thickness and UV phase, then shared
	 *  by every panel that needs the same (identical walls draw as one batch). */
	UStaticMesh* GetBoxMesh(double WidthCm, double HeightCm, double ThicknessCm, double UVScaleCm, double U0Cm, double V0Cm);
	int32 NumBoxMeshes() const { return BoxMeshes.Num(); }

private:
	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UStaticMesh>> BoxMeshes;

	TMap<int32, TWeakObjectPtr<ASpallPanel>> Panels;
	TSharedPtr<ISpallEventRouter> Router;
	TWeakObjectPtr<class ASpallNetState> NetState;
};
