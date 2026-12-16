# Multiplayer replication

[Documentation](README.md) · [Integration](INTEGRATION.md) · [LAN demo](DEMO.md)

Each player needs the same panel geometry, presets, stimuli, cutters and saved panel IDs. The server sends an ordered history of changes. Each machine builds the resulting mesh locally. Debris, dust and audio are local effects.

## Set up a level

1. Place matching Spall panels in the level and give each a unique, stable `PanelId`. Save the map.
2. Add a `USpallReporterComponent` to each player controller. The [demo controller](../Source/SpallHost/SpallTestPlayerController.cpp) creates one in its constructor.
3. Call `USpallGameplayLibrary::ApplyHit` with the controller that owns the input. The world subsystem selects the local router in standalone play and the network router in multiplayer.

The server creates one always-relevant `ASpallNetState` for the world. Its replicated fast array holds the event log. The [network types](../Plugins/Spall/Source/Spall/Public/SpallNet.h) and [implementation](../Plugins/Spall/Source/Spall/Private/Net/SpallNet.cpp) define the wire format and replay rules.

## Follow one change

1. **Predict.** The client applies the change immediately and sends the event with a nonzero 16-bit nonce to the server.
2. **Validate.** The server checks the panel, event type, stimulus, panel coordinates and report rate. The game mode can implement `ISpallHitValidator` for additional game rules. The event carries panel coordinates, so the game handles any world-space checks it needs.
3. **Confirm.** The server appends an accepted event to the log. Each client applies it in panel order. The originating client matches its prediction and avoids playing the same cosmetic effects twice.
4. **Roll back.** On rejection or timeout, the client removes the prediction and replays the remaining changes. This restores geometry and collision.
5. **Compare.** Once the server finishes rebuilding a panel, it attaches a hash to the latest item. A client with no pending work compares its confirmed state with that hash and requests a snapshot if they differ.

The host of a listen server applies its own events directly. The server also handles authoritative events and resets.

## Out-of-order delivery and late joins

`Seq` identifies an event globally. `PanelSeq` orders each panel independently and wraps at 16 bits. A client inbox starts at sequence 1 or a snapshot, drops stale entries and buffers later ones until the missing entries arrive. More than 256 buffered entries for one panel triggers a snapshot request.

Once an idle panel exceeds the compaction threshold, the server replaces its history with a compressed snapshot of its sheet outlines, holes and broken supports. The snapshot carries a size and checksum. A late joiner starts from that snapshot and applies subsequent events. A snapshot supersedes older buffered entries.

A request for an unregistered panel leaves the cooldown untouched. The first valid request can succeed as soon as the panel registers. The regression test is `Spall.Net.SnapshotAfterPanelRegistration`.

## Default settings

| Setting | Default | Purpose |
| --- | ---: | --- |
| `HitToleranceCm` | 15 | Coordinate margin around the panel |
| `MaxReportsPerSecond` | 40 | Per-reporter token refill rate |
| `CompactAfterEvents` | 48 | Per-panel event threshold |
| `SnapshotRequestCooldownSec` | 2 | Minimum interval between snapshots per panel and player |
| `NetUpdateFrequency` | 30 | Network update frequency in Hz |
| `PredictionTimeoutSec` | 10 | Time before an unanswered prediction is undone |

See [SpallSettings.h](../Plugins/Spall/Source/Spall/Public/SpallSettings.h) for the current defaults. Run `.\Tools\test.ps1 -Filter 'Spall.Net.+Spall.Host.Net.'` to check ordering, snapshot round trips, late joins and client agreement. The [performance suite](DEVELOPMENT.md) also measures wire cost and snapshot size.
