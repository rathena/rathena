# Running rAthena with systemd

The folder `tools/systemd` has units that let systemd start, stop and restart the servers on Linux.

## Install
Compile and configure rAthena first, then run in the rAthena folder:

    sudo tools/systemd/install.sh install

The servers run as the owner of the rAthena folder. For another user: `sudo tools/systemd/install.sh install <user>`.
This user must be able to write to the folder `log`. Run the command again after you have moved the folder.

## Use
Command | What it does
------|------
`systemctl start rathena.target` | starts all servers
`systemctl stop rathena.target` | stops all servers, the map-server first, so that it can still save the characters
`systemctl restart rathena.target` | restarts all servers
`systemctl enable rathena.target` | starts the servers when the machine boots
`systemctl restart rathena-map` | restarts one server: `rathena-login`, `rathena-char`, `rathena-map`, `rathena-web`
`systemctl status 'rathena*'` | shows whether the servers are running
`journalctl -u rathena-map -f` | shows the console of a server

A server that crashes is started again after 5 seconds, the others keep running and reconnect to it.
A server that was stopped with systemctl or has ended normally stays stopped.

Do not use `athena-start` for servers that systemd runs.

## Change the units
Use `systemctl edit rathena-map` instead of editing the files in `/etc/systemd/system`: `install.sh` overwrites them.

If you do not use the web-server: `systemctl disable --now rathena-web`. `rathena.target` starts the other servers without it.

## Remove
    sudo tools/systemd/install.sh remove

This stops the servers and removes the units. rAthena itself stays.
