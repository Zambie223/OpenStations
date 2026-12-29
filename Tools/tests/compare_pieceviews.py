"""Compares how a server and a client show our gantries, walkways, footbridges, stairs and status screens: the server's last complete block
of PIECEVIEW lines (one per piece, by class and place) and the client's last one from before it, and the same for the server's block from
after its dismantling tests, if it logged one. Used by mp_listen_test.ps1 and mp_ds_test.sh.
python compare_pieceviews.py <server log> <client log>   exit 0: the same, at least one piece; 1: not"""
import re
import sys

AFTER = "after dismantling"


def blocks(path):
    """The complete blocks of a log: (when the first line was written, UTC as the logs have it, the lines, from after the dismantling?)."""
    found, start, lines = [], None, []
    with open(path, encoding="utf-8", errors="replace") as log:
        for line in log:
            match = re.match(r"\[(\d{4}\.\d\d\.\d\d-\d\d\.\d\d\.\d\d:\d{3})\].*LogOpenStations: \[Dev\] PIECEVIEW (.*)", line)
            if not match:
                continue
            start = start or match.group(1)
            if match.group(2).startswith("DONE:"):
                found.append((start, lines, AFTER in match.group(2)))
                start, lines = None, []
            else:
                lines.append(match.group(2).strip())
    return found


def compare(server_block, clients, label):
    """Prints what differs; true if both show the same."""
    when, server, _ = server_block
    # The host dismantles things after its block from the save, and the client logs that too: compare what the client showed then.
    earlier = [block for block in clients if block[0] <= when]
    if not earlier or not earlier[-1][1]:
        print(f"PIECEVIEWS FAIL{label}: the client logged no pieces before the server's block at {when} ({len(clients)} block(s) in all)")
        return False
    client_when, client, _ = earlier[-1]
    print(f"PIECEVIEWS server at {when}, client since {client_when}{label}")
    keyed = [dict(line.split(": ", 1) for line in block) for block in (server, client)]
    different = 0
    for place in sorted(set(keyed[0]) | set(keyed[1])):
        ours, theirs = keyed[0].get(place, "missing"), keyed[1].get(place, "missing")
        if ours != theirs:
            different += 1
            print(f"PIECEVIEW DIFFERS {place}\n    server: {ours}\n    client: {theirs}")
    kinds = sorted({place.split(" ")[0] for place in keyed[0]})
    print(f"PIECEVIEWS {'FAIL' if different else 'PASS'}{label}: {len(keyed[0]) - different} of {len(keyed[0])} piece(s) look the same on the client ({', '.join(kinds)})")
    return not different


def main():
    servers, clients = (blocks(path) for path in sys.argv[1:3])
    saved = [block for block in servers if not block[2]]
    after = [block for block in servers if block[2]]
    if not saved or not saved[-1][1]:
        print("PIECEVIEWS FAIL: the server logged no pieces")
        return 1
    same = compare(saved[-1], clients, "")
    if after:
        same = compare(after[-1], clients, f", {AFTER}") and same
    return 0 if same else 1


if __name__ == "__main__":
    sys.exit(main())
