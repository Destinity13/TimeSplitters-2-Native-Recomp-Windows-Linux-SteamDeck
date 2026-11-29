<sub>[← back to README](../README.md)</sub>

# Online play

TimeSplitters 2 on the PS2 had LAN play through the Network Adapter. Online play was cut before release. Since 1.4
the port has a real online mode: **Online+**, with lobbies, a server browser and online Story co-op, all inside the
game's own menus.

## For players

1. In the launcher pick **Online+** (or install both editions and switch between them).
2. Set your nickname in the launcher or in the game. No account, no e-mail.
3. Start the game and pick **Online+** in the main menu:
   - **Quick Match**: into the fullest open game
   - **Server Browser**: every open game on the gateway with host, map, mode, players and ping
   - **Create Game**: your own lobby
   - **Gateways**: pick which gateway you play on
4. In the lobby: pick your character, ready up, vote on the map. The host sets up the match and presses Start.

| Mode | Players |
|---|---|
| Arcade (Deathmatch, Team Deathmatch, Capture the Bag, Virus and more) | up to 8 |
| Story co-op, every player with a full screen of their own | up to 4 |

A match is already running? Join anyway and play from the next round. The lobby is full? Spectate and take the next
free slot.

## Gateways

```mermaid
flowchart LR
    A["Player A<br/>Windows"] <-- "TCP + UDP" --> G(("gateway<br/>ts2-server"))
    B["Player B<br/>Linux"] <-- "TCP + UDP" --> G
    C["Player C<br/>Steam Deck"] <-- "TCP + UDP" --> G
    D["Player D<br/>PAL disc"] <-- "TCP + UDP" --> G
```

A gateway is a small relay server. It passes the game traffic between the players and keeps the list of open games.

- **Official EU gateway:** built into the launcher and the game, so you can play right away. We sponsor it for now as a
  proof of concept. It runs in Europe because the tests had to run from here, so players far away see a higher ping.
- **Your own gateway:** one button in the launcher starts one on your PC, or run `ts2-server` on any Windows or Linux
  machine or a small VPS. Open port 27713 for TCP and UDP. [How to host](../server/README.md)
- **Public list:** [server/servers.txt](../server/servers.txt). Running a gateway that is on most of the time? Add it
  with a pull request.

Players never open a port and never see each other's IP address. They only talk to the gateway.

## How it works

The port keeps the game's own network code and replaces the PS2 network chain underneath it:

| On the PS2 | In the port |
|---|---|
| network adapter (`DEV9.IRX`), INET stack on the I/O processor | adapter reported present, modules counted as loaded |
| network configuration from the memory card, link up | one configuration, link reported up |
| the game's socket layer on top of `libnet` | a tunnel to the gateway |

Every player gets a virtual address on the gateway. The game's own packets go through the tunnel as on a LAN. The
lobby, the server browser and the votes are drawn with the game's own menus and fonts and talk to the gateway over the
same connection.

Online Story co-op runs the game on every PC in step: each PC simulates the same game, inputs are exchanged every
frame, and every PC draws only its own player's view at full screen. Tested with 2 and 4 PCs on all 10 missions.

## Two bugs found on the way

- **The PS2 cycle counter stood still.** TS2 times its network send queue with the CPU's `Count` register. The
  recompiler translated `mfc0 Count` as a constant, so queued packets were never sent. It now reads a running counter
  at the real rate.
- **Hidden co-op views were drawn into yours.** In co-op the game still draws the other players' views, squeezed into
  one pixel. Some of that geometry got a full screen clip rectangle and showed up as a grey block. The port now keeps
  those draws inside their own tiny rectangle.
