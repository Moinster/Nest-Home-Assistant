# Steps 2–3 — Flashing NoLongerEvil

Source: [NoLongerEvil-Thermostat](https://github.com/codykociemba/NoLongerEvil-Thermostat)
v1.0.1 (2026-03-31), checked 2026-11-27. Their docs:
<https://docs.nolongerevil.com/hosted/installation>.

## How it works

1. Hold the Nest so it reboots into the OMAP ROM's USB boot mode (`0451:d00e`).
2. Within a few seconds, `omap_loader` sends `x-load-gen2.bin` → `u-boot.bin` → `uImage`.
3. The custom kernel/initramfs patches the system (server URL, optional root SSH) and boots.

If nothing is sent in time, the Nest just times out and boots normally. A failed attempt
is harmless.

We want a firmware **built with root access** (`--enable-root-access`), because all later
development is over SSH. The release AppImage's installer has a setup step for this; if
it doesn't offer root SSH, build the firmware ourselves (below).

## Before flashing: NoLongerEvil server in Home Assistant

We use NoLongerEvil's self-hosted server as a Home Assistant app, so the Nest never talks
to a third-party cloud. (Docs: <https://docs.nolongerevil.com/self-hosted/installation>.)
Requires Home Assistant OS and the Mosquitto broker (already installed).

1. Settings → Apps → App store → ⋮ → Repositories → add
   `https://github.com/codykociemba/NoLongerEvil-HomeAssistant`
2. Install **NoLongerEvil HomeAssistant**.
3. **Before starting**, Configuration tab: set `api_origin` to `http://192.168.68.94:9543`
   (HA's LAN IP; the Nest can't resolve `homeassistant.local`). Save.
4. Start it; enable Start on boot + Watchdog.

The installer later finds this server on port 9543; choose **Self-Hosted** and confirm
`http://192.168.68.94:9543`.

Also needed for this step: the Ubuntu live USB stick (8 GB+), a **data** micro-USB cable
(not charge-only), and a 2.4 GHz WPA2 Wi-Fi network for the Nest.

## Option A (preferred) — Ubuntu live USB

1. Make an Ubuntu 24.04 live USB (Rufus or balenaEtcher on Windows).
2. Boot the PC from it → **Try Ubuntu**. Connect to the network.
3. Download the release:
   ```bash
   cd ~/Downloads
   wget https://github.com/codykociemba/NoLongerEvil-Thermostat/releases/download/v1.0.1/nolongerevil-linux-appimage.zip
   unzip nolongerevil-linux-appimage.zip
   chmod +x *.AppImage
   sudo apt install -y libfuse2t64   # AppImages need FUSE 2 on 24.04
   ```
4. Allow USB access without root (or just run the AppImage with `sudo --preserve-env`):
   ```bash
   echo 'SUBSYSTEM=="usb", ATTR{idVendor}=="0451", ATTR{idProduct}=="d00e", MODE="0666"' \
     | sudo tee /etc/udev/rules.d/99-nest-dfu.rules
   sudo udevadm control --reload-rules
   ```
5. Run the AppImage and follow its steps. Choose **Gen 2**. Hosting mode:
   **Self-hosted (Home Assistant)**, server `http://192.168.68.94:9543`.
   **SSH Access step: choose to keep SSH with a password** (not "Disable SSH"). We need
   root SSH for all later development. Use a strong password and store it in a password
   manager; the installer replaces the default `nolongerevil` password with it.
6. When it says to, connect the Nest by micro-USB **directly to a motherboard port** (not a
   hub) and reboot it by **pressing and holding the display ~10–15 s** until it reboots
   (the installer's own wording).
   The installer catches the boot window.
7. After it boots, join Wi-Fi on the Nest (2.4 GHz, WPA2).

Save the firmware + installer files somewhere outside the live session (it forgets
everything on reboot), e.g. a second USB stick.

## Option B (experiment) — Windows / WSL

Notes from reading the repo:

- The installer source includes a WinUSB driver (`resources/binaries/omap_winusb/`) and
  Windows libusb, and `npm run electron:dev` is described as the Windows path. So native
  Windows flashing may work in dev mode even though it's "not officially supported".
- WSL + `usbipd-win`: install usbipd (`winget install usbipd`), then
  `usbipd bind --hardware-id 0451:d00e` and `usbipd attach --wsl --auto-attach --hardware-id 0451:d00e`.
  The DFU window is a few seconds, and attach may be too slow. Worth one try; failure is
  harmless.

## Building firmware with root access (if the installer doesn't enable SSH)

Needs Docker (Docker Desktop is installed on Brian's PC) or the live USB:

```bash
git clone https://github.com/codykociemba/NoLongerEvil-Thermostat.git
cd NoLongerEvil-Thermostat/firmware/builder
./docker-build.sh --generation gen2 --enable-root-access --yes
cp firmware/* ../installer/resources/firmware/
```

(`--generation` accepts `gen1`, `gen2` or `both`.)

## Step 3 — confirm access

1. Find the Nest's IP in the router's client list (or HA's network view).
2. `ssh root@<nest-ip>` — password `nolongerevil`. **Change it immediately**: `passwd`.
3. Set up key login: `ssh-copy-id root@<nest-ip>` (or append your key to
   `/root/.ssh/authorized_keys` if dropbear uses that path — confirm on device).
4. Run the exploration checklist in [hardware.md](hardware.md) and save the output to
   `docs/device-inventory.md`.
5. Check `/etc/init.d/rootme` and what persists across reboots: NoLongerEvil sets parts of
   the system up from the initramfs at boot, so files we add may need to live on a
   persistent partition (e.g. under `/media/user-config` or wherever is writable).
