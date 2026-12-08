#pragma once

#include "CoreMinimal.h"

class UWorld;

/**
 * Development-only test hooks (compiled when OPENSTATIONS_DEV_COMMANDS=1, otherwise empty functions).
 *
 * Console (server, host or single player):
 *   OpenStations.Dev.Status          unlock state + every Open Stations buildable with its connection components;
 *                                    cargo bases also log "CARGO": ports as the game sorted them, and a mode lock test
 *   OpenStations.Dev.UnlockTrains    purchases the vanilla schematic(s) that unlock the vanilla train pieces, so the
 *                                    real unlock path (our subsystem) is exercised
 *   OpenStations.Dev.Place <Piece>   builds one base 40 m in front of the player through its hologram (same construct
 *                                    path as the build gun, including the platform's own track)
 *   OpenStations.Dev.PlaceAll        every base side by side, then a docked chain Station+Freight+FluidBelow+Empty
 *   OpenStations.Dev.Lights [night 0|1] [nopower 0|1]
 *                                    optionally sets midnight/noon and the no-power cheat, then (4.5 s later) logs
 *                                    "LIGHTS server: <counts>" (dedicated server tests run it through the HTTPS API)
 * Command line:
 *   -OpenStationsDevStatusAfterLoad  40 s after the world is up: Status, one screenshot, "OPENSTATIONS STATUS DONE"
 *   -OpenStationsDevShowcase         runs UnlockTrains, PlaceAll, Status and screenshots once the world is up, then a
 *                                    train on chain D ("TRAIN ..." lines: loading/unloading through the bases) and the
 *                                    lights test, then logs "OPENSTATIONS SHOWCASE DONE" (screenshots: -OpenStationsShotDir)
 *   -OpenStationsShowcasePlayers=N   the showcase waits (up to 5 min) for N players, and moves the joined players onto
 *                                    the pad before the lights test, so they see every piece
 *   -OpenStationsShowcaseSave=<name> the showcase saves the world under that name before "SHOWCASE DONE"
 *   -OpenStationsClientWatch         on a client: every 5 s, one "[OSClient]" line whenever its view changes (pieces,
 *                                    links, kit sets, lights, bases, cargo layouts and their load mode)
 */
namespace OpenStations::Dev
{
	void Install();
	void OnWorldReady(UWorld* World);
	/** Every machine (the piece registry calls it): starts the client watch on clients when asked for. */
	void OnClientWorldReady(UWorld* World);
}
