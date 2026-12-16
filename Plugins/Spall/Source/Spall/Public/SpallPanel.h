#pragma once

// A destructible flat slab (SPEC-spall-panel): sheet layers over at most one support layer, cut at run time.
// Properties are the truth; meshes and collision are derived from (preset, size, outline, openings, layer states).
// Every change goes through ApplyConfirmed: the cut runs on a worker, the game thread only publishes the result.

#include "CoreMinimal.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "GameFramework/Actor.h"
#include "SpallGeometry.h"
#include "SpallTypes.h"
#include "SpallPanel.generated.h"

class ASpallPanel;
class USpallMaterial;
class USpallPanelPreset;
class UStaticMesh;
struct FSpallDecorationSource;

/** Cosmetic mesh clipped to the remaining surface of one sheet, projected along panel Y. */
USTRUCT(BlueprintType)
struct SPALL_API FSpallDecoration
{
	GENERATED_BODY()

	/** Static mesh LOD 0. Enable Allow CPU Access on the mesh before cooking. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall")
	TObjectPtr<UStaticMesh> Mesh = nullptr;

	/** Zero-based sheet index, skipping support layers. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall", meta = (ClampMin = "0"))
	int32 SheetIndex = 0;

	/** Panel space in cm. X runs right, Z runs up and +Y points out of the front face. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall", meta = (MakeEditWidget = true))
	FTransform LocalTransform = FTransform::Identity;

	/** Optional replacements by source mesh material slot. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall")
	TArray<TObjectPtr<UMaterialInterface>> MaterialOverrides;
};

USTRUCT(BlueprintType)
struct SPALL_API FSpallAnchors
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall")
	bool bMinU = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall")
	bool bMaxU = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall")
	bool bMinV = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall")
	bool bMaxV = true;
};

/** A tile mesh section as the worker builds it: vertices, triangles (three indices each, wound for UE's front face),
 *  normals and UVs. */
struct FSpallMeshData
{
	TArray<FVector> V;
	TArray<int32> T;
	TArray<FVector> N;
	TArray<FVector2D> UV;
};

/** One tile of one sheet layer: its faces and the rims of every hole edge inside the tile. A sheet is split into a grid
 *  of tiles (ASpallPanel::TileSizeCm) so that a hit re-uploads and re-cooks only the tiles it touched. A dynamic mesh on
 *  the static draw path (tasks/optimization_plan.md O3: a procedural mesh has only the dynamic path, its draws rebuilt
 *  every frame); complex-as-simple collision from the same triangles. */
UCLASS(ClassGroup = Spall)
class SPALL_API USpallLayerComponent : public UDynamicMeshComponent
{
	GENERATED_BODY()

public:
	USpallLayerComponent(const FObjectInitializer& ObjectInitializer);

	/** A tile's mesh from its two sections: Face as material 0, Rim as material 1, with normals, tangents and UVs. Pure:
	 *  the panel's worker builds it off the game thread (O3: building it at publish made publish p95 0.97 ms). */
	static UE::Geometry::FDynamicMesh3 BuildTileMesh(const FSpallMeshData& Face, const FSpallMeshData& Rim, int32 OutTriangles[2]);
	/** Takes a mesh BuildTileMesh made. Re-renders, and rebuilds collision (asynchronously when bUseAsyncCooking). */
	void SetTileMesh(UE::Geometry::FDynamicMesh3&& Mesh, const int32 Triangles[2]);
	/** Builds and takes a mesh in one go (tests). */
	void SetTileMesh(const FSpallMeshData& Face, const FSpallMeshData& Rim);
	/** Empties the tile (its instance or the sheet's box draws it now). */
	void ClearTileMesh();
	/** Has a mesh been set since the tile was last cleared (it may be empty: a tile cut away entirely)? */
	bool HasTileMesh() const { return bHasMesh; }
	/** Triangles in one section (0 faces, 1 rims). */
	int32 NumTileTriangles(int32 Section) const { return Section >= 0 && Section < 2 ? TriangleCounts[Section] : 0; }
	/** One section read back, three corners per triangle (tests, coverage). */
	FSpallMeshData GetTileSection(int32 Section) const;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Spall")
	int32 LayerIndex = 0;

	/** Row-major index in the panel's tile grid (0 = the tile at the panel's lower left). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Spall")
	int32 TileIndex = 0;

	/** Set when the tile's mesh changes; the navmesh is told once the new collision exists (OnCreatePhysicsState). */
	bool bNavigationDirty = false;

	/** Navmesh refreshes this tile asked for (tests). */
	int32 NumNavigationUpdates = 0;

	ASpallPanel* GetPanel() const;

protected:
	virtual void OnCreatePhysicsState() override;

private:
	bool bHasMesh = false;
	int32 TriangleCounts[2] = {0, 0};
};

/** An untouched sheet drawn and collided as one box (tasks/optimization_plan.md O2): a static mesh shared by every sheet
 *  of the same size, thickness and texture scale in the world, so identical walls draw as one batch. Shown while the
 *  sheet is whole; hidden, without collision, once the sheet changes (its tiles take over). */
UCLASS(ClassGroup = Spall)
class SPALL_API USpallSheetBox : public UStaticMeshComponent
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Spall")
	int32 LayerIndex = 0;
};

/** A changed sheet's untouched tiles, one instance of a tile box each (O2). A sheet has one of these per UV variant (the
 *  texture's phase at the tile's corner). A tile that is cut gets a mesh and its instance goes to zero scale (instance
 *  indices never move); back to untouched, its instance returns. */
UCLASS(ClassGroup = Spall)
class SPALL_API USpallTileInstances : public UInstancedStaticMeshComponent
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Spall")
	int32 LayerIndex = 0;
};

DECLARE_MULTICAST_DELEGATE_TwoParams(FSpallPanelChanged, ASpallPanel*, const FSpallChange&);

/** What the last job cost and drew (Spall.Perf.*, the showcase HUD). Times in ms; Publish is game-thread time. */
struct FSpallPanelStats
{
	int32 Events = 0;
	double CutMs = 0.0;       // worker: the layer walk and every cut
	double MeshMs = 0.0;      // worker: finding the changed tiles, then their triangulation and rims
	double ConvertMs = 0.0;   // worker, part of MeshMs: the slowest tile's dynamic mesh build (O3; tiles build in parallel)
	double PublishMs = 0.0;   // game thread: mesh upload, collision hand-off, member updates, broadcasts
	int32 Triangles = 0;      // every sheet, faces and rims
	int32 UploadedTriangles = 0;
	int32 UploadedTiles = 0;
};

/** One queued change to a panel's confirmed state; the worker applies them in order (SPEC-spall-panel "Worker lane"). */
struct FSpallPanelOp
{
	bool bSnapshot = false;
	FSpallEvent Event;
	bool bWasPredicted = false;                  // this machine already shows it (its prediction was confirmed): no second burst
	TArray<Spall::Geo::FLayerState> Sheets;      // snapshot
	TBitArray<> Broken;                          // snapshot
};

UCLASS(BlueprintType, ClassGroup = Spall)
class SPALL_API ASpallPanel : public AActor
{
	GENERATED_BODY()

public:
	ASpallPanel();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall", meta = (ClampMin = "1.0", Units = "cm"))
	float WidthCm = 300.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall", meta = (ClampMin = "1.0", Units = "cm"))
	float HeightCm = 300.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall")
	TObjectPtr<USpallPanelPreset> Preset;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall")
	FSpallAnchors Anchors;

	/** Optional outline in panel cm, counter-clockwise (empty: the WidthCm x HeightCm rectangle). A wall sloping between
	 *  two pillars of different heights has a sloped top edge here. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall")
	TArray<FVector2D> OutlineCm;

	/** Doors and windows cut before play, as rectangles in panel cm (SPEC S-R6). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall")
	TArray<FBox2D> OpeningsCm;

	/** Signs, surface trim and other cosmetic meshes. Call RefreshDecorations after changing this array at runtime. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spall", meta = (TitleProperty = "Mesh"))
	TArray<FSpallDecoration> Decorations;

	/** Refresh decoration sources without resetting existing damage. */
	UFUNCTION(BlueprintCallable, Category = "Spall")
	void RefreshDecorations();

	UFUNCTION(BlueprintPure, Category = "Spall")
	UDynamicMeshComponent* GetDecorationComponent(int32 Index) const;

	/** Saved id, unique per map (SPEC S-R2); assigned when the panel is placed, never derived from its path. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Spall")
	int32 PanelId = 0;

	/** Cut on a worker thread (the default). Off: cut and publish at once, on the calling thread (tests). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Spall")
	bool bAsyncWork = true;

	/** Cook collision asynchronously (the default); a hole then blocks for a frame more, never less. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Spall")
	bool bAsyncCollision = true;

	/** Meshes are split into square tiles of this size: a hit rebuilds, uploads and re-cooks only the tiles its change
	 *  touched, so the cost of a hit stays flat as holes pile up (owner's first playtest: hitches with many holes). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Spall", meta = (ClampMin = "25.0", Units = "cm"))
	float TileSizeCm = 100.f;

	/** Untouched surface as boxes (tasks/optimization_plan.md O2): a whole untouched sheet is one box, a changed sheet's
	 *  untouched tiles are instances, and only cut tiles are meshes. 100 untouched 3 x 3 m walls cost 196 draws instead
	 *  of 5,650. Off: every tile its own mesh (tests that read the meshes); the console variable
	 *  spall.UntouchedBoxes 0 turns it off for every panel rebuilt after. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Spall")
	bool bDrawUntouchedAsBoxes = true;

	// ---- Changing the panel -------------------------------------------------------------------------------------

	/** Applies one event the router has put in order, queued behind any work in flight. A Nonce matching one of this
	 *  machine's pending predictions (same panel and point) confirms it: its hole is already shown, so no second burst. */
	void ApplyConfirmed(const FSpallEvent& Event, uint32 Nonce = 0);
	/** The shooter's own hit, shown at once on top of the confirmed state until the server confirms or rejects it. */
	void ApplyPredicted(const FSpallEvent& Event, uint32 Nonce);
	/** Forgets a prediction without applying anything (its confirmed event came, or comes, on its own). */
	void ConfirmPredicted(uint32 Nonce);
	/** The server refused the hit: its hole goes. */
	void RejectPredicted(uint32 Nonce);
	/** A snapshot replaces the confirmed state; pending predictions replay on top. */
	void SetConfirmedState(const TArray<Spall::Geo::FLayerState>& SheetStates, const TBitArray<>& BrokenMembers);
	/** Predictions shown and not yet confirmed or rejected. */
	int32 PendingCount() const { return Pending.Num(); }
	bool IsPending(uint32 Nonce) const { return Pending.ContainsByPredicate([Nonce](const FPrediction& P) { return P.Nonce == Nonce; }); }
	/** Test hook (spall.net.DebugPerturbClient): moves one vertex of the confirmed state by 0.1 mm, so this machine's
	 *  hash drifts from everyone else's. */
	void DebugPerturbConfirmed();
	/** Finishes queued work and publishes it now (tests, editor previews). */
	void WaitForWork();
	bool HasPendingWork() const;
	/** Rebuilds everything from the properties: pristine layers, meshes, members. */
	void Rebuild();

	// ---- Queries -------------------------------------------------------------------------------------------------

	int32 NumSheetLayers() const { return Sheets.Num(); }
	int32 NumMembers() const { return Members.Count; }
	bool IsMemberBroken(int32 Index) const { return Broken.IsValidIndex(Index) && Broken[Index]; }
	const Spall::Geo::FLayerState& GetSheetState(int32 SheetIndex) const { return Sheets[SheetIndex].State; }
	const Spall::Geo::FLayerState& GetSheetPristine(int32 SheetIndex) const { return Sheets[SheetIndex].Pristine; }
	/** The sheet's index in the preset's layer list. */
	int32 GetSheetLayerIndex(int32 SheetIndex) const { return Sheets[SheetIndex].LayerIndex; }
	/** Where the sheet sits in the panel's thickness: its front face is DepthCm behind the panel's front. */
	float GetSheetDepthCm(int32 SheetIndex) const { return Sheets[SheetIndex].DepthCm; }
	float GetSheetThicknessCm(int32 SheetIndex) const { return Sheets[SheetIndex].ThicknessCm; }
	int32 NumTiles() const { return TilesX * TilesY; }
	/** The mesh component of a tile, or null: with untouched boxes on, a tile gets one only once it is cut. */
	USpallLayerComponent* GetTileComponent(int32 SheetIndex, int32 Tile) const;
	/** Every tile mesh of one sheet that exists. */
	TArray<USpallLayerComponent*> GetSheetComponents(int32 SheetIndex) const;
	/** What draws a sheet under a panel point (0.5 cm units, clamped into the panel): the whole-sheet box, the tile's
	 *  instances component, or the tile's mesh. */
	UPrimitiveComponent* GetSheetComponentAt(int32 SheetIndex, FIntPoint PanelUV) const;
	/** Triangles of one mesh section (0 faces, 1 rims) summed over a sheet's tile meshes (boxes not counted). */
	int32 GetSheetTriangles(int32 SheetIndex, int32 Section) const;

	/** How a tile is drawn right now. */
	enum class ETileDraw : uint8
	{
		None,       // nothing (the panel has no such tile)
		SheetBox,   // the whole-sheet box covers it
		Instance,   // an instance of a tile box
		Mesh        // its own mesh component (cut, partial, or boxes off)
	};
	ETileDraw GetTileDraw(int32 SheetIndex, int32 Tile) const;
	/** Is some tile still waiting for its new mesh's collision before it replaces its instance or the sheet's box? */
	bool IsAwaitingCollision() const { return TileAwaiting.Contains(true); }
	/** Is the sheet drawn as one box right now? */
	bool IsSheetWhole(int32 SheetIndex) const { return SheetWhole.IsValidIndex(SheetIndex) && SheetWhole[SheetIndex]; }
	USpallSheetBox* GetSheetBox(int32 SheetIndex) const { return SheetBoxes.IsValidIndex(SheetIndex) ? SheetBoxes[SheetIndex].Get() : nullptr; }
	/** Tile instance components made so far (a sheet makes its own the first time it leaves its box). */
	int32 NumTileInstanceComponents() const;
	/** The sheet-drawing components this panel owns now: tile meshes made so far, whole-sheet boxes, tile instances (a
	 *  test compares it with what the actor carries, to catch strays from an editor copy). */
	int32 NumSheetComponents() const;
	/** The area drawn for a sheet's two faces, in cm2: the whole-sheet box, visible instances and mesh faces (coverage
	 *  tests: it must equal twice the sheet's area). */
	double GetDrawnFaceAreaCm2(int32 SheetIndex) const;
	/** The panel a sheet-drawing component belongs to (a tile mesh, a whole-sheet box, tile instances) and its layer in
	 *  the preset; null for anything else (the supports included). */
	static ASpallPanel* FromSheetComponent(const UPrimitiveComponent* Component, int32* OutLayerIndex = nullptr);
	/** Edge pieces along cut edges (USpallMaterial::EdgeMesh), every sheet and tile. */
	int32 NumEdgeDecor() const;
	void GetEdgeDecorLocations(TArray<FVector>& Out) const;
	UInstancedStaticMeshComponent* GetSupportComponent() const { return SupportComponent; }
	const Spall::Geo::FSupportLayout& GetSupportLayout() const { return Members; }
	/** The support layer's index in the preset (INDEX_NONE: no supports). */
	int32 GetSupportLayerIndex() const { return SupportLayerIndex; }
	/** The support instances drawing one member (a door splits a stud into the piece below it and the one above). */
	TArray<int32> GetMemberInstances(int32 Member) const { return MemberInstances.IsValidIndex(Member) ? MemberInstances[Member] : TArray<int32>(); }
	USpallMaterial* GetLayerMaterial(int32 LayerIndex) const;
	/** CityHash over every sheet's canonical bytes and the broken members, as displayed: confirmed plus pending
	 *  predictions (cached when the state is published). */
	uint64 GetStateHash() const;
	/** The same over the confirmed state only: what every machine agrees on. */
	uint64 GetConfirmedHash() const;
	const Spall::Geo::FLayerState& GetConfirmedSheetState(int32 SheetIndex) const { return Sheets[SheetIndex].Confirmed; }
	const TBitArray<>& GetConfirmedBroken() const { return ConfirmedBroken; }
	const FSpallPanelStats& GetLastStats() const { return LastStats; }
	float GetTotalThicknessCm() const;
	/** The intact member (stud, joist) at a panel point in geometry units, or INDEX_NONE (none there, broken, or an opening). */
	int32 GetMemberAt(Spall::Geo::FPoint PanelPoint) const;
	/** Where the support layer sits in the panel's thickness: its front face DepthCm behind the panel's front (0: none). */
	float GetSupportDepthCm() const;
	float GetSupportThicknessCm() const;
	/** Is the panel open here through every sheet (a person or a shot can pass)? */
	bool IsOpenAt(FIntPoint PanelUV) const;

	/** Could a body this big pass: is some opening, clear through every sheet and every intact member, at least
	 *  MinWidthCm along the panel's width and MinHeightCm along its height? Doors and windows count. A bounding-box test,
	 *  so an upper bound (a long diagonal slit passes it). Floors: ask with the body's footprint, e.g. 70 x 70. */
	UFUNCTION(BlueprintCallable, Category = "Spall")
	bool IsPassable(float MinWidthCm = 80.f, float MinHeightCm = 180.f) const;

	/** Panel UV in 0.5 cm units (the event's grid). */
	FIntPoint WorldToPanelUV(const FVector& World) const;
	FVector PanelUVToWorld(FIntPoint UV, float DepthCm) const;
	/** The front face's outward direction (the actor's +Y). */
	FVector PanelNormal() const { return GetActorRightVector(); }
	bool IsFrontFacing(const FVector& Direction) const { return FVector::DotProduct(Direction, PanelNormal()) > 0.0; }

	FSpallPanelChanged OnChanged;

	virtual void OnConstruction(const FTransform& Transform) override;
	/** Meshes are transient: a loaded or play-in-editor copy rebuilds them here (OnConstruction does not run for those). */
	virtual void PostRegisterAllComponents() override;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void Destroyed() override;
#if WITH_EDITOR
	virtual void PostEditImport() override;
	virtual void PostDuplicate(EDuplicateMode::Type DuplicateMode) override;
	/** A panel placed in the editor without a preset gets USpallSettings::DefaultPreset (the stud wall). */
	virtual void PostActorCreated() override;
	/** The gizmo's scale handles size the panel: scale X and Z become WidthCm and HeightCm, and the scale goes back to 1. */
	virtual void PostEditMove(bool bFinished) override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
	/** Map check (SPEC-spall-editor): FindProblems into the MapCheck log. */
	virtual void CheckForErrors() override;
#endif

	// ---- Editor previews and checks (SPEC-spall-editor) --------------------------------------------------------------

#if WITH_EDITORONLY_DATA
	/** What the preview buttons applied, in order. Undo restores the list and the panel replays it; never saved, never in
	 *  play. */
	UPROPERTY(Transient)
	TArray<FSpallEvent> EditorPreviewEvents;

	/** For the details panel: id, state hash, vertices per sheet, members, problems. */
	UPROPERTY(VisibleInstanceOnly, Transient, Category = "Spall|Info")
	FString Info;
#endif

#if WITH_EDITOR
	/** A Medium hit at the centre, in the editor world (undoable). */
	UFUNCTION(CallInEditor, Category = "Spall|Preview")
	void PreviewHit();

	/** A large explosion 150 cm in front of the centre (undoable). */
	UFUNCTION(CallInEditor, Category = "Spall|Preview")
	void PreviewBlast();

	/** Back to new (undoable). */
	UFUNCTION(CallInEditor, Category = "Spall|Preview")
	void ResetPreview();

	/** Applies one event in the editor world as an undoable preview (the buttons above and the MCP toolset's hits and
	 *  blasts, tasks/optimization_plan.md B6), and waits for its result. */
	void ApplyPreviewEvent(const FSpallEvent& Event, const FText& Label);

	struct FProblem
	{
		bool bError = false;
		FText Text;
		/** A render material the problem's Fix marks "Used with Instanced Static Meshes" (SpallMaterialRules). */
		TWeakObjectPtr<UMaterialInterface> FixUsage;
	};
	/** What map check reports: a shared id, too many members or support layers, a render material whose physical
	 *  material is not its layer's, a layer without a material, a scaled actor, a render material drawn as instances
	 *  without the instanced usage flag (an error with a Fix: a cooked game would draw it with the default material). */
	TArray<FProblem> FindProblems() const;
#endif

	/** A fresh non-zero id (editor placement, duplicates). */
	static int32 NewPanelId();

private:
	struct FSheet
	{
		int32 LayerIndex = 0;
		float DepthCm = 0.f;
		float ThicknessCm = 0.f;
		Spall::Geo::FLayerState Pristine;
		Spall::Geo::FLayerState State;       // as displayed: confirmed plus pending predictions
		Spall::Geo::FLayerState Confirmed;
	};

	TArray<FSheet> Sheets;
	Spall::Geo::FSupportLayout Members;
	int32 MembersWanted = 0;          // what the layout asks for; Members.Count stops at 16 (map check says so)
	int32 SupportLayerIndex = INDEX_NONE;
	TBitArray<> Broken;
	TArray<TArray<int32>> MemberInstances;
	TArray<uint64> SheetHashes;   // Hash(Sheets[i].State), set with the state
	FSpallPanelStats LastStats;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UDynamicMeshComponent>> DecorationComponents;
	TArray<TSharedPtr<const FSpallDecorationSource>> DecorationSources;
	void CacheDecorations();

	/** Sheet s, tile t is TileComponents[s * NumTiles() + t]. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<USpallLayerComponent>> TileComponents;
	Spall::Geo::FRect TileBounds;     // the panel's bounds the grid starts from
	Spall::Geo::FRing PanelOutline;   // the outline without its openings (IsPassable: a door is a way through)
	Spall::Geo::FCoord TileSize = 10000;
	int32 TilesX = 1;
	int32 TilesY = 1;

	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> SupportComponent;

	// Untouched surface as boxes (O2). Decided at Rebuild: bDrawUntouchedAsBoxes and spall.UntouchedBoxes.
	bool bBoxes = false;
	/** Per sheet: its whole-sheet box (null when the sheet can never be whole: an opening, a sloped outline, boxes off). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<USpallSheetBox>> SheetBoxes;
	/** One per UV variant of every sheet, made the first time its sheet leaves its box (or at Rebuild for a sheet that
	 *  cannot be whole): an untouched wall has none. Null until made. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<USpallTileInstances>> TileInstanceComponents;
	struct FTileVariant
	{
		int32 Sheet = 0;
		double U0 = 0.0, V0 = 0.0;    // the corner of the first tile with this phase (the box's UVs start there)
	};
	TArray<FTileVariant> TileVariants;     // parallel to TileInstanceComponents
	/** [s * NumTiles() + t]: the instance drawing that tile while untouched (Component INDEX_NONE: never instanced -
	 *  a partial tile, or one an opening or the outline cuts). */
	struct FTileSlot
	{
		int32 Component = INDEX_NONE;
		int32 Instance = INDEX_NONE;
		FTransform At;
		bool bShown = true;    // full scale (untouched); false: zero scale, its mesh draws the tile
	};
	TArray<FTileSlot> TileSlots;
	TArray<ETileDraw> TileDraw;            // [s * NumTiles() + t]
	TBitArray<> SheetWhole;                // per sheet, as drawn
	TBitArray<> SheetModeKnown;            // per sheet: SetSheetWhole has run since Rebuild
	// The handover (a hole opens a frame late, never early): a tile leaving its instance or the sheet's box keeps them,
	// drawn and colliding, until its new mesh's collision exists; then the mesh shows and they go, in one step.
	TBitArray<> TileAwaiting;              // [s * NumTiles() + t]: its mesh is uploaded, hidden, its collision cooking
	TBitArray<> SheetFlipPending;          // per sheet: leaving its box once every awaiting tile of it is ready
	TArray<uint64> PristineHashes;         // per sheet: Hash(Pristine), the "untouched" test

	/** Edge decoration of sheet s, tile t at [s * NumTiles() + t]; created when a tile first gets some. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> DecorComponents;

	UPROPERTY(VisibleAnywhere, Category = "Spall")
	TObjectPtr<USceneComponent> Root;

	// Work in flight and queued (game thread only).
	TSharedPtr<struct FSpallPanelJob> Running;
	TArray<FSpallPanelOp> Queued;

	struct FPrediction
	{
		FSpallEvent Event;
		uint32 Nonce = 0;
		bool bNew = true;     // not drawn yet: its change is broadcast (once) by the job that first shows it
	};
	TArray<FPrediction> Pending;
	bool bDisplayDirty = false;              // a prediction came or went: the display needs a job even with no confirmed op
	TBitArray<> ConfirmedBroken;
	TArray<uint64> ConfirmedHashes;
	TArray<FTransform> MemberInstanceTransforms;   // each support instance as built (a rejected break restores it)
	void Kick();
	/** Destroys a tile or support component and frees its name (tiles are named by index, the same on every machine). */
	void RetireComponent(UActorComponent* Component);

	void StartJob();
	/** By value: callers pass Running itself, which Publish resets. */
	void Publish(TSharedPtr<struct FSpallPanelJob> Job);
	TSharedRef<const struct FSpallPanelConfig> MakeConfig() const;
	void BuildMembers();
	/** Moves the worker's mesh into the tile's component. */
	void UploadTile(int32 SheetIndex, int32 Tile, struct FSpallTileMesh& Built);
	void UploadDecor(int32 SheetIndex, int32 Tile, const TArray<FTransform>& Decor);
	/** The tile's mesh, made the first time it is needed (named by index: the same on every machine). */
	USpallLayerComponent* GetOrCreateTileComponent(int32 SheetIndex, int32 Tile);
	/** Makes the whole-sheet boxes and the tile instances for the current preset and size (Rebuild). */
	void BuildBoxes(const struct FSpallPanelConfig& Config);
	/** What a job needs to know about the boxes: which sheets have one, which are drawn as one, which tiles can be instances. */
	void FillBoxInputs(struct FSpallPanelJob& Job) const;
	/** Makes the sheet's tile instance components if they are not made yet, each instance full or zero as its slot says. */
	void EnsureInstances(int32 SheetIndex);
	/** Shows the sheet as one box, or hands it to its tiles (instances for untouched ones, meshes for the rest). */
	void SetSheetWhole(int32 SheetIndex, bool bWhole);
	void ShowTileInstance(int32 SheetIndex, int32 Tile, bool bShow);
	void ClearTileMesh(int32 SheetIndex, int32 Tile);
	/** Tells the navmesh a box or instances component changed (game worlds, USpallSettings::bUpdateNavigation). */
	void RefreshNavigation(UPrimitiveComponent* Component) const;
	/** A tile mesh's collision exists (USpallLayerComponent::OnCreatePhysicsState): finish its handover. */
	void OnTileCollisionReady(const USpallLayerComponent* Tile);
	/** The tile's mesh shows, its instance goes (zero scale). */
	void HandOverTile(int32 SheetIndex, int32 Tile);
	/** The sheet leaves its box: instances for its untouched tiles, its meshes shown. */
	void FinishFlip(int32 SheetIndex);
	friend class USpallLayerComponent;
	friend struct FSpallPanelJob;
};
