# Venom v0.1.19

Gym search and gym joining fixes.

- **SEARCH GYMS finds open gyms over the internet.** Open gyms are now listed in a public directory
  that every player can read, so search no longer depends on reaching the host first. Gyms show up
  by their real name.
- **Joining a gym you found works.** The join request now reaches the host, the host gets the
  Pending Join Request, and after ACCEPT both players' gym hubs load in the same session (no
  restart, no "Unable to load Club data").
- **Joins through home routers.** Both sides now keep retrying the connection for about 3 minutes,
  so a join no longer needs one side's router to let packets in by chance.
- **Search shows the newest listing.** After a host restarts, search could pick an old listing with
  a dead join code; the newest one now wins. Listings are renewed every 10 minutes and expire 20
  minutes after the host stops.
- **Players on the same network with a VPN installed** (Tailscale and similar) can find each other
  again: the local-network signal now goes out on every network adapter, not only the default one.

**Everyone needs to update:** v0.1.19 can't fight v0.1.18 or older (the online build fingerprint
changed). Fights themselves play exactly as in v0.1.18.

Install / update: the in-game UPDATE GAME row offers v0.1.19, or run the installer on your Venom Builds
folder. Saves and settings are kept.
