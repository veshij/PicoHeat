# Flash history and MQTT replay

With a direct MQTT profile configured, the Pico logs the 15 words of bank 0 after each successful poll. Logging continues during Wi-Fi or MQTT outages while the Pico has power. Failed frames and additional banks are excluded.

## When do I need the SQLite subscriber?

Live Home Assistant readings and Setback controls work without it. Run [history_store.py](../history_store.py) on a separate computer if you want a permanent archive that includes readings taken during outages. It subscribes to the MQTT history topic and writes to its own SQLite file. It has no access to the Home Assistant database and cannot fill gaps in standard Home Assistant charts.

For example, an hour without Wi-Fi at one successful poll every ten seconds produces 360 samples. When the connection returns, the Pico publishes the backlog and the subscriber saves the original measurement times when available.

## Capacity and data loss

The 3 MiB ring contains 768 sectors of 4 KiB each. Each sector holds 15 data pages and one acknowledgment page. At six samples per page the maximum is 69,120 samples, or eight days at 10-second intervals. Partially filled pages shorten retention.

When the ring wraps, it replaces the oldest sector even if up to 90 samples in it are still pending. The firmware flushes a partial page 60 seconds after its first sample or on `STOP` or `REBOOT LOCAL`. A sudden power loss can discard up to five samples in RAM and interrupt a flash write. At startup the firmware checks each page using CRC32.

## Delivery

The Pico publishes up to six samples per batch in recording order on `picoheat/<id>/history`. Each item in `samples` contains the poll number `cycle`, uptime in seconds `up_s`, Unix time in seconds `utc` and the 15-word array `r`. For example, `r[3] / 10` gives the estimated tank temperature in °F.

The Pico synchronizes with `pool.ntp.org`. If the clock becomes available during the same boot before delivery, the firmware can reconstruct the sample time. Otherwise `utc` can be null. The firmware never substitutes the arrival time for an unknown measurement time.

Delivery uses QoS 1 with `retain=false`. If the acknowledgment is lost, the Pico reconnects and retries. Replay is limited to ten batches per second. A restart can cause duplicates. The record key combines the device ID, `boot`, `page` and the item's index in `samples`.

**PUBACK confirms receipt by the broker.** It does not guarantee storage in a database. Start the subscriber before the first publication. Delivery while the subscriber is offline depends on broker queue limits and persistent sessions.

## Run the optional subscriber

Use an account with read access to the history topic. Replace the sample broker address, username and device ID with your own values.

```sh
python -m pip install "paho-mqtt>=2,<3"
python history_store.py --host 192.0.2.10 --user archive_reader --device ph_0123456789ABCDEF_com --db history.sqlite3
```

The script prompts for the password or reads `PICOHEAT_HISTORY_PASSWORD`. Run one subscriber per device. The script processes each valid batch in one transaction, suppresses duplicates by record key and acknowledges delivery after the commit. The `samples` table stores raw values. Query the `readings` view for decoded fields.

```sql
SELECT measured_utc, tank_f, dial_f, target_f, heat_request, faults
FROM readings
WHERE utc IS NOT NULL
ORDER BY utc DESC
LIMIT 20;
```

## Diagnostics

The USB command `HISTORY?` and the topic `picoheat/<id>/history/status` provide the same summary. The counters `acked`, `overwritten`, `errors`, `skipped` and `timeouts` cover the current boot.

| Field | Interpretation |
| --- | --- |
| `active` | Logging enabled. If false, check the profile, flash layout and errors |
| `utc_known` | The clock has synchronized during this boot |
| `stored`, `buffered` | Samples in flash and samples waiting in RAM |
| `pending`, `acked` | Samples awaiting delivery and samples acknowledged by the broker |
| `overwritten`, `bad_pages` | Losses from overwriting and damaged pages |
| `next_page` | Next page number |

To read a page over USB, send `HISTORY 1` with the desired page number in place of 1. The range is `max(1, next_page - 11520)` through `next_page - 1`. The response `NO PAGE` means the page is missing. Reading a page leaves the queue unchanged.
