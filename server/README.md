<sub>[← back to README](../README.md) · [how online play works](../docs/ONLINE.md)</sub>

# Host your own gateway

A gateway (`ts2-server`) is the small relay that online play runs through. The official EU gateway is built into the
game, but anyone can run one: for friends, for a LAN party, or for a region far from Europe. Players in the US get a
much better ping on a US gateway.

- one C++ file, no dependencies, a tiny binary
- one port for TCP and UDP: **27713**
- runs on Windows and Linux: your gaming PC, a home server, a Raspberry Pi or a small VPS

## The easy way

In the launcher open **Online** and press **Start server** under *Host your own server*. PCs in the same network find it by
themselves. For friends outside, open port 27713 (TCP and UDP) on your router and give them your public address. They add it
under **Direct address** in the launcher or under **Gateways** in the game.

## On a server

`ts2-server` is in every package (`server/ts2-server` on Linux, `ts2-server.exe` on Windows).

```sh
./ts2-server --name "My TS2 Gateway" --motd "Have fun!"
```

| Option | Default | Meaning |
|---|---|---|
| `--port` | `27713` | TCP and UDP port |
| `--name` | `TS2 Server` | name shown in the game |
| `--max` | `16` | maximum number of players on the gateway |
| `--motd` | | message shown to players when they join |
| `--password` | | private gateway: players need this password |
| `--stats` | | file for Online+ profiles and ranks |
| `--no-update-check` | | once a day the gateway asks GitHub for the newest release and says so in its log, nothing is downloaded. This turns it off |

Open the port for **TCP and UDP** in your router or firewall.

### Build it yourself

```sh
g++ -O2 -std=c++17 -pthread -o ts2-server ts2_server.cpp                               # Linux
x86_64-w64-mingw32-g++ -O2 -std=c++17 -o ts2-server.exe ts2_server.cpp -lws2_32        # Windows
```

### As a service (systemd)

A hardened unit is in [ts2-server.service](ts2-server.service): no privileges, read-only filesystem, no home, syscall
filter, memory and task limits.

```sh
sudo mkdir -p /opt/ts2-server && sudo cp ts2-server /opt/ts2-server/
sudo cp ts2-server.service /etc/systemd/system/   # edit --name / --password in ExecStart
sudo systemctl enable --now ts2-server
journalctl -u ts2-server -f
```

## Get listed

Running a gateway that is online most of the time? Add it to [servers.txt](servers.txt) with a pull request, with
your region in the comment. It then shows up for everyone.

## What the gateway sees

Only the game traffic between the players and their nicknames. Every player gets a virtual address; real IP addresses
are never passed on to other players.

## Security model

The gateway is a relay: it never parses game data, it only forwards frames between sessions. The attack surface is the
small control protocol (length-prefixed frames, every field bounds-checked, size caps per frame and per client) and the
UDP path (session token checked on every datagram, the source address is stamped by the gateway, so nobody can pose as
another player).

| Limit | |
|---|---|
| session token | 32 bit from the OS random source |
| connections | 64 in total, 8 per source address (4 PCs behind one router plus a restart); unauthenticated ones time out after 10 s, idle players after 30 s |
| forwarding | 600 packets/s and 1 MiB/s per player; a sustained flood disconnects the player |
| status queries | capped at 40 replies per second, so the gateway is useless as a reflector |
| password | sent inside the TCP session; a lobby password, not a secret |

The game only ever talks to the gateway. Its network code runs inside the port's PS2 memory sandbox, so malformed game
packets from a bad peer can at worst crash that game, not run code on the PC.
