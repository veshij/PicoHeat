# Build and first boot

## Hardware

Use a Raspberry Pi Pico 2 W with 4 MiB of flash and a detached bench board or emulator. Pin assignments are from the Pico's perspective.

| Function | Pico pin |
| --- | --- |
| Transmit to adapter RX | GP0 |
| Receive from adapter TX | GP1 |
| LCD RS, E | GP10, GP11 |
| LCD D4, D5, D6, D7 | GP12, GP13, GP14, GP15 |

The interface uses PIO for pulse encoding at 2,400 bit/s. See [pulses.pio](../HeaterMonitor/pulses.pio) and [Reader.h](../HeaterMonitor/Reader.h). Use a bench adapter with compatible signal levels. Do not power the controller through GPIO. This repository does not include a power adapter schematic.

## Build the firmware

The tested toolchain uses Arduino CLI, Arduino-Pico 6.5.0, bundled coreMQTT 2.3.1 and LiquidCrystal 1.0.7. Run these commands from the repository root. If the dependencies are already installed, run only the compile command.

```sh
arduino-cli core update-index --additional-urls https://github.com/earlephilhower/arduino-pico/releases/download/global/package_rp2040_index.json
arduino-cli core install rp2040:rp2040@6.5.0 --additional-urls https://github.com/earlephilhower/arduino-pico/releases/download/global/package_rp2040_index.json
arduino-cli lib install "LiquidCrystal@1.0.7"
arduino-cli compile --library ./vendor --fqbn rp2040:rp2040:rpipico2w:flash=4194304_3145728 --output-dir build/firmware HeaterMonitor
```

The output is `build/firmware/HeaterMonitor.ino.uf2`. The generated PIO and Discovery headers are already included.

> [!IMPORTANT]
> Select **4 MiB Flash / 3 MiB FS**. The journal occupies `0x0FE000` through `0x3FDFFF` inclusive. EEPROM starts at `0x3FE000`. Keep LittleFS images and OTA updates out of the journal area. The firmware disables journal writes if the layout does not match.

If a legacy Windows bridge publishes PicoHeat Discovery, stop it before connecting the Pico directly to the same broker. Both publishers use the same device ID and can overwrite each other's configuration.

## Temporary read-only polling

USB command `START COM READ ONLY` starts polling without changing the stored boot preference. After `STARTED`, both HA and signed MQTT Setback changes and clears are blocked until reboot. The restriction survives Pause, Resume and MQTT reconnects. It does not persist across a reboot. It applies to controller writes only. Polling, local logging and network reporting continue.

## Upgrade from 1.12 or 1.13

Home Assistant receives updated control topics and templates through MQTT Discovery. Allow both broker connections and wait for clock synchronization before checking the controls. If you use a separate signed Setback client, [update its signing context](mqtt.md#recovery-after-a-disconnect) before sending commands.

1. Record the dial setting and effective setpoint for comparison. Back up any data you need to keep.
2. Power off the Pico and disconnect the bench board and probes from GP0 and GP1. Hold BOOTSEL while connecting the USB cable. Copy the UF2 to the bootloader drive. Avoid a full flash erase.
3. After reboot, open the USB serial port at 115200 baud with LF line endings. Send `INFO` and check the version, broker address, `auto` and `boot_auto`. Skip first-time setup if the existing profile is intact.
4. Power off, reconnect only the bench interface and power the Pico back on. Check the [Home Assistant device page](mqtt.md). A saved pause remains in effect after the upgrade.

## Set up a new Pico

The setup utility expects firmware **1.14.7** with `build=coremqtt-dev`, `read_only=0`, `broker=unset`, `broker_saved=0`, `auto=0` and `boot_auto=0`. The MQTT step also requires `wifi_saved=1`. Skip this utility for routine upgrades. The first step replaces Wi-Fi credentials. The second replaces the pairing key and broker profile. Each step requires confirmation. Back up any existing pairing key before reconfiguring an older device.

1. Flash the UF2 with the bench interface disconnected. Send `PICOHEAT?` over the USB serial terminal. Copy the chip ID from the second field of the response. Close the terminal to release the port.
2. Use Python 3.11 and pyserial. Substitute your serial port and chip ID in both commands.

   ```sh
   python -m pip install pyserial==3.5
   python tools/setup_usb.py wifi --port COM4 --chip 0123456789ABCDEF
   ```

3. Stop any legacy PicoHeat bridge before this step. The Pico reboots after `SAVED`. Check the port name again and configure MQTT.

   ```sh
   python tools/setup_usb.py mqtt --port COM4 --chip 0123456789ABCDEF
   ```

4. Enter the broker IPv4 address, username and password. MQTT credentials must use printable ASCII without spaces. The username limit is 64 characters and the password limit is 96. For Home Assistant alone, leave the new pairing key blank to generate a random key. The utility keeps no copy on the host. For a custom client that signs commands, generate a separate 32-byte random secret, store it in a secret manager and enter it as 64 hexadecimal digits. The setup tool accepts mixed case and sends lowercase digits to the Pico.
5. After `HA SAVED`, wait for the reboot. Send `INFO` and `HISTORY?`. Look for `status=MQ` for MQTT and `active=true` for the journal. Polling remains paused until you start it.
6. Power down the Pico. Connect only the detached spare board using the verified bench wiring. Keep the heater, valve, thermopile and external supply disconnected. Reconnect USB.
7. Choose `START COM READ ONLY` for temporary monitoring or `LOCAL AUTO 10` for automatic polling at startup. Check `auto=1` in `INFO`. Both commands require a valid Wi-Fi and MQTT profile. `PROFILE REQUIRED` means configuration is incomplete. If you started read-only, `LOCAL AUTO 10` saves the polling preference but leaves the write restriction active until reboot.
8. Follow the [Home Assistant checks](mqtt.md#check-availability-without-changing-the-temperature). In read-only mode both controls should stay unavailable.

The USB utility has been tested with a simulator. If a Wi-Fi, broker or pairing write fails verification, the LCD requests a reboot and `PICOHEAT?` reports `RECOVERY`. The Pico blocks additional settings writes, including the polling preference, and suspends network service. USB history export, `STOP` and `REBOOT LOCAL` remain available. In recovery, `STOP` cannot persist a pause. Keep the bench interface disconnected, reboot and check `INFO` before retrying. A profile may already be valid in flash even if verification of the shared sector failed. Keep credentials out of serial logs.

## USB commands

Use [the setup utility](../tools/setup_usb.py) for the three provisioning commands. Their arguments contain credentials.

| Command | Effect |
| --- | --- |
| `PICOHEAT?`, `INFO` | Show device identity, firmware version, Wi-Fi, broker and polling mode |
| `SAVE <hex record>` | Save the Wi-Fi profile, pause polling and reboot |
| `PAIR TEST <hex key>` | Store the pairing key for signed commands |
| `HA DIRECT <IPv4> <user> <password>` | Store the direct MQTT profile and reboot |
| `NET?` | Show the MQTT connection stage and Discovery bytes sent |
| `READ` | Show current readings and polling status |
| `HISTORY?`, `HISTORY <page>` | Show journal statistics or read a specific page |
| [`START COM READ ONLY`](#temporary-read-only-polling) | Poll without changing the boot preference and block Setback writes until reboot |
| `LOCAL AUTO 10` | Start polling and save automatic startup immediately, even before the first successful poll |
| `STOP` | Pause polling, invalidate the current signing challenge, save the pause and flush the partial page to flash |
| `REBOOT LOCAL` | Flush the buffer and reboot |

For receive diagnostics, use the `raw` and `test/status` [MQTT topics](mqtt.md). The physical LCD continues to show readings during network outages.

Scheduled polls, manual reads, Setback preflight and Setback readback share one counter for the two halves of bank 0. A complete, validated base scan resets it. Three counted failures lock the reader until reboot. The Pico keeps retrying a completely silent scheduled poll without changing the count. A missing second half always counts as a failure. Additional bank reads do not affect the counter.

The Pico checks all 768 bytes of the shared EEPROM image against flash when saving Wi-Fi, the pairing key, the broker profile or the polling preference. A mismatch fails the save. After a save attempt, `boot_auto` reflects the marker read directly from flash. A repeated STOP rewrites an inconsistent image even if the cached preference is already off. On a flash error, STOP still pauses the current session. Leave the interface disconnected until the saved preference is verified.

Starting a poll drives GP0. Only start polling on the isolated bench. After retiring the old Windows bridge, keep Mosquitto and Home Assistant running. If they run in a virtual machine, the connection drops when the host sleeps.

If `INFO` shows `status=CFG` and `broker=stored`, a broker profile is present but startup failed. Check `wifi_saved` and `broker_saved` separately. The setup utility stops before changing an existing broker profile. If only Wi-Fi is missing, use a trusted USB client to send `SAVE ` followed by the hexadecimal record returned by `wifi_record(ssid, password)` in [setup_usb.py](../tools/setup_usb.py) and a line feed. Keep the record out of shell history and logs because it contains the Wi-Fi password. Wait for `SAVED` and verify the broker address in `INFO` after reboot. Repairing Wi-Fi can reactivate that profile on reboot. Keep the bench interface disconnected, send `STOP` before repair and confirm `STOPPED`. Check that `INFO` reports both `auto=0` and `boot_auto=0`.
