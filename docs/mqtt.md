# Home Assistant and MQTT

The Pico connects directly to the broker used by Home Assistant's MQTT integration. Port 1883 carries unencrypted traffic. Use a trusted, isolated network and a dedicated broker account. Restrict command publishing to authorized clients. The archive subscriber only needs read access to the history topic.

## Check availability without changing the temperature

1. Stop the old bridge if it is still running. Open **PicoHeat** under the MQTT integration and check the firmware version.
2. Wait for at least two successful polls. The Pico reads the model and limits first, then the settings. Check **Automatic polling**, **Effective setpoint**, **Dial setting** and **Heat request**.
3. For example, with an active Setback of 130 °F and the dial at 131 °F, a healthy idle bench should enable **Setback temperature (bench)** and **Clear Setback (bench)**. Inspect both controls without entering a value or pressing the button.
4. If the clear button is unavailable, inspect B1 R0. A value of 32767 means no Setback is active. Matching dial and effective temperatures alone cannot establish whether Setback is active.

| Bench state in 1.13 | Setback number | Clear button |
| --- | --- | --- |
| Active Setback with consistent readings, controller idle | Available | Available |
| No Setback, effective setpoint matches dial | Available if the range is valid | Unavailable |
| Stale data, polling paused, fault, heat request or missing connection confirmation | Unavailable | Unavailable |

Home Assistant displays a 55–155 °F range in 0.1 °F steps. The firmware applies the model minimum and caps the maximum at the lower of the dial setting and the model limit. On a command, the Pico refreshes the controller state, performs at most one write and reads back the result. It never retries a write automatically after a lost response.

Version 1.12 lost ownership of an existing Setback on restart. In 1.13 the bench controls can change or clear a Setback created in an earlier session or by another client. The `owned` and `sb_owned` fields describe the current session. Check `bank/1` for the active Setback and `state` for the effective setpoint.

## Topic map

An example device ID is `ph_0123456789ABCDEF_com`. The middle part comes from the chip ID. The Pico publishes Discovery configuration to `homeassistant/device/<id>/config`. The following suffixes are relative to `picoheat/<id>/`.

| Suffix | Content |
| --- | --- |
| `state` | Decoded fields, 15 base registers and poll number |
| `raw` | Request and response frames, result and timing |
| `bank/1` through `bank/7` | Additional data with `ok`, `words` and `age_ms`. Bank 4 uses separate subtopics |
| `ha/availability` | Availability of fresh readings |
| `ha/status` | Mode, automatic polling, receive status and Setback result |
| `ha/setback/state` | Temperature shown by the Setback control |
| `ha/setback/ready`, `ha/clear/ready` | Availability of the number and clear button |
| `test/status`, `setback/status` | Remote polling and control diagnostics |
| `history`, `history/status` | [History batches and queue status](history.md) |

Use the controls created by Discovery. Each time the Pico reconnects, Home Assistant receives fresh command topics. The firmware rejects stale, duplicate and retained commands. Home Assistant commands rely on broker permissions and session readiness. The separate custom client interface uses signed commands as described in [Remote.h](../HeaterMonitor/Remote.h). Never set the retain flag on commands.

## Base registers and units

| Bank 0 | Meaning |
| --- | --- |
| R0, R1 | Right and left thermistor samples |
| R2, R3, R4 | NTC temperature, estimated tank temperature and controller temperature |
| R5 | Dial setting |
| R6, R7 | Status word and fault mask |
| R8, R9 | Reserved word and drive sample |
| R10, R11 | Effective setpoint and hysteresis |
| R12, R13 | Previous setpoint and hysteresis |
| R14 | Reserved |

Raw numeric temperature registers use tenths of a degree Fahrenheit. Use the decoded mode fields for OFF and PILOT. The heat request comes from status bits and cannot confirm flame presence.

## Additional sections

| Topic suffix | Registers | Content |
| --- | --- | --- |
| `bank/3` | R0–7 | Model and limits |
| `bank/1` | R0–2 | Setback, hysteresis and faults |
| `bank/4/cycles` | R72–95 | Cycle counters |
| `bank/4/major`, `bank/4/minor` | R0–31, R64–71 | Event logs |
| `bank/4/calibration`, `bank/4/info` | R32–63, R96–127 | Calibration and information words |
| `bank/6`, `bank/7` | R0–20 each | Diagnostics |
| `bank/2`, `bank/5` | R0–5 each | Factory settings and unidentified fields |

Each successful base poll can read one additional block of up to eight words. The full set fills in gradually. Bank 1 refreshes about once a minute and on changes. Cycle counters refresh about every five minutes. Snapshots can be republished. Use `age_ms` and the poll number to judge freshness. Some interpretations are tentative, so raw words remain available for comparison.
