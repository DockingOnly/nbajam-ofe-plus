# Running the public server on a VPS

Steps for a fresh Ubuntu LTS or Debian VPS (the plan is in docs/PUBLIC_HOSTING.md). Replace
`play.example.com` with the server's host name, whose DNS A record points at the VPS.

## 1. The machine

```
sudo apt update && sudo apt full-upgrade -y
sudo apt install -y python3 unattended-upgrades fail2ban ufw
sudo dpkg-reconfigure -plow unattended-upgrades     # automatic security updates
```

SSH: log in with a key, then set `PasswordAuthentication no` and `PermitRootLogin no` in
`/etc/ssh/sshd_config` and `sudo systemctl restart ssh` (keep the current session open until a
new login works).

Firewall, only SSH and the game's three ports:

```
sudo ufw allow OpenSSH
sudo ufw allow 42124/tcp     # redirector
sudo ufw allow 10041/tcp     # Blaze lobby
sudo ufw allow 3670/udp      # tunnel (all match traffic)
sudo ufw enable
```

If the provider also has a cloud firewall, open the same ports there.

## 2. The server

A user with no login and no admin rights, and folders for the code, the database and backups:

```
sudo useradd --system --home /var/lib/nbajam --shell /usr/sbin/nologin nbajam
sudo mkdir -p /opt/nbajam /var/lib/nbajam /var/backups/nbajam
sudo chown nbajam:nbajam /var/lib/nbajam /var/backups/nbajam
```

Copy the repo's `server` folder to `/opt/nbajam/server` (from the PC: `rsync -av --delete
--exclude data --exclude __pycache__ server/ user@play.example.com:/tmp/server/`, then on the
VPS `sudo rsync -a --delete /tmp/server/ /opt/nbajam/server/`). The code stays owned by root, so
the service can't change it.

Run the tests (about 2 seconds; they use free ports on 127.0.0.1 and touch no database), then
check it starts and stop it with Ctrl+C:

```
python3 /opt/nbajam/server/test_server.py
```

```
sudo -u nbajam python3 /opt/nbajam/server/nbajam_server.py --host play.example.com --db /var/lib/nbajam/nbajam.db
```

## 3. The service and the nightly backup

```
sudo sed -i 's/play.example.com/<your host name>/' /opt/nbajam/server/deploy/nbajam.service
sudo cp /opt/nbajam/server/deploy/nbajam.service /opt/nbajam/server/deploy/nbajam-backup.* /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now nbajam nbajam-backup.timer
```

- Status: `systemctl status nbajam`
- Log: `journalctl -u nbajam -f`. At `--log-level warning` it holds warnings, errors and a status
  line every 5 minutes (players online, games, matches, desyncs).
- Restart after an update: `sudo systemctl restart nbajam`. Players in a match lose it, so
  update at a quiet hour.
- Journal size: set `SystemMaxUse=500M` in `/etc/systemd/journald.conf`.

## 4. Backups

`nbajam-backup.timer` copies the database to `/var/backups/nbajam` every night and keeps 14
copies. A copy on the same machine dies with it, so also send that folder elsewhere: the
provider's object storage (with `rclone`), or pull it to a home PC with `rsync`. Test a restore
before launch: stop the service, copy a backup over `/var/lib/nbajam/nbajam.db` (owned by
`nbajam`), start it, and check a player's record in the lobby.

Take a provider snapshot before every update.

## 5. Watching it

- A free uptime monitor (UptimeRobot, Better Stack) checking TCP ports 10041 and 42124 on the
  host name, alerting by email or phone.
- The provider's traffic graph against the expected traffic per match.

## Moderation

`admin.py` works on the live database while the server runs (as the service's user, so the
file keeps its owner):

```
alias jam-admin='sudo -u nbajam python3 /opt/nbajam/server/admin.py --db /var/lib/nbajam/nbajam.db'
jam-admin players Rude                    # find players (gamertag, Blaze id, identity)
jam-admin rename "Rude Name" --block      # Player and a number, locked; block the old name
jam-admin ban "Cheater" --days 30 --reason "made-up game reports" --address
jam-admin ban-address 203.0.113.0/24      # an address or a network
jam-admin bans                            # bans in force, with their numbers
jam-admin unban 3
jam-admin block word                      # no gamertag may contain it
```

Bans take effect within 10 seconds (the player's connections are closed). A rename takes
effect at the player's next lobby visit. The log names players whose game reports disagree
(`the reports of A, B disagree`) and anyone refused or closed, with the reason.

## Updating

Copy the new `server` folder as in step 2, keeping the old one as `/opt/nbajam/server.prev`, run
`test_server.py`, and restart the service. To roll back, swap the folders back and restart.
