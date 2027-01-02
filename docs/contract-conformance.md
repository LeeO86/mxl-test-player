# Conformance with the media function contract

State: version 1.6.0, contract version 1.0 (27 December 2026). "Lab" means checked by hand with this code. `flows.py`, `contract.py`, `senders.py`, `restart.py`, `lifecycle.py` and `slow_ui.py` are in `tests/integration/` and run in CI. Requirements for the platform (PLT) are not listed.

Gaps: CON-1, MXL-4, MXL-9, NMOS-1, NMOS-4, NET-7, HLT-5, STA-12, EXP-3, RES-5, RES-6, REL-8, REL-9.

## Conformance

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| CON-1 | gap | All MUST rules that apply are met except the ones marked "gap" |
| CON-2 | met | This table |
| CON-3 | met | This table: the reason is in the row |
| CON-4 | met | This file |

## Configuration

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| CFG-1 | met | `src/config.cpp`; one JSON file (`PLAYER_CONFIG`) |
| CFG-2 | met | `src/config.cpp`; unit tests of the configuration |
| CFG-3 | met | Only the documented names are read |
| CFG-4 | met | Lab: `NMOS_DNS_SD=true` exits 78 with a message |
| CFG-5 | met | README "Settings"; every change of a setting needs a restart |
| CFG-6 | met | The names of Annex A that apply. `CONFIG_DIR` is the older name of the state directory, `STATE_DIR` works too |
| CFG-7 | not applicable | No secrets |
| CFG-8 | met | Only the registry is contacted; proxy variables are not read |
| CFG-9 | met | Ports, addresses, label and seed come only from the settings; `App::Impl::apply_state()` restores none of them |

## MXL

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| MXL-1 | not applicable | No inputs. The setting is only the parent of the default output domain |
| MXL-2 | met | `ensure_output_domain()`; unit test |
| MXL-3 | met | Error `domain_id_mismatch`, file unchanged; unit test |
| MXL-4 | gap | With `MXL_OUTPUT_DOMAIN_ID` set, another id in the directory ends the start with 78 and nothing is written: `senders.py`, unit test. Without it the id is logged and the flows are still written there (and announced with that id). The directory is then not cleaned up and not removed: `tests/integration/contract.py` |
| MXL-5 | met | The files are written only when missing; lab: same files after a restart |
| MXL-6 | met | No `hostIPC` in the example; lab: containers with only the MXL root |
| MXL-18 | met | `MxlSession::open()`: only with the own domain id |
| MXL-7 | met | `video/v210`, `video/v210a`, `audio/float32`, `video/smpte291` |
| MXL-8 | met | `derive_output_ids()`; `contract.py`. Format, audio channels and key mode change the flow id (SPECIFICATION, NMOS section) |
| MXL-9 | gap | `MXL_HISTORY_DURATION_NS`, but the default is 1 s, not 200 ms (SHOULD); a new default would change the memory of running installations |
| MXL-10 | met | README and SPECIFICATION: flows per output and history |
| MXL-11 | met | `Output::restore_flows()`: the largest block of the format. Lab: 960 at 50p and 1080i25, 801 at 59.94, compared with the blocks written |
| MXL-12 | not applicable | No connected readers. Only `/probe` reads the player's own flow, and opens it for each request. The writer side is in `tests/integration/flows.py` |
| MXL-13 | not applicable | No readers |
| MXL-14 | not applicable | No readers |
| MXL-15 | met | `MXL_TAG` in `CMakeLists.txt` |
| MXL-16 | met | Commit 218ddaa, as the other functions of mxl-stack |
| MXL-17 | met | No change of the commit in 1.6.0 |

## Time

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| TIM-1 | met | `mxlGetCurrentIndex()` in the writer of `src/output.cpp`; audio from the same index |
| TIM-2 | met | No own clock |
| TIM-3 | met | `timing_trusted()` in `src/util.hpp`: `ERROR` log line, `/readyz`, metric. Not tested on a host with a wrong offset |
| TIM-4 | met | One thread writes video, audio, data and key of an output with one index; `flows.py` measures flash and beep: 1 sample |
| TIM-5 | not applicable | No inputs, so no processing delay |

## NMOS

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| NMOS-1 | gap | IS-04 v1.3 and IS-05 v1.1 for single senders; `/bulk` is missing (404) |
| NMOS-2 | met | `nmos_sender_json()`; unit test |
| NMOS-3 | met | UUIDv5 of the seed; unit tests; lab: same ids after a restart and after SIGKILL |
| NMOS-4 | gap | Accepted exception: the ids depend on the position of the output (Out 1, Out 2, …). The number of outputs is fixed by the settings and the UI cannot sort them |
| NMOS-5 | met | Unit test |
| NMOS-6 | met | `tests/integration/lifecycle.py` (`NMOS_LABEL`) |
| NMOS-7 | met | On node and device: `lifecycle.py`, lab |
| NMOS-8 | met | On flows and senders: `contract.py` |
| NMOS-9 | met | `<output label> Video`, `Audio`, `Data`, `Key`; SPECIFICATION |
| NMOS-10 | met | The default labels are Out 1, Out 2, …. Two outputs with the same label set by the user also share the group hint: warning in the log and the UI |
| NMOS-11 | met | `NmosNode::update()` wakes the registration; the UI has no warning (SHOULD) |
| NMOS-12 | met | `PLAYER_OUTPUTS` and the format settings |
| NMOS-13 | met | `src/config.cpp`; unit test |
| NMOS-14 | met | No DNS-SD code; `true` exits 78 |
| NMOS-15 | met | `contract.py`: registry refuses, forgets, comes back |
| NMOS-16 | met | Unit test and `lifecycle.py` |
| NMOS-17 | met | `src/config.cpp` refuses names, `0.0.0.0` and loopback; unit test |
| NMOS-18 | not applicable | No public URLs |
| NMOS-19 | met | `contract.py`: after a format change |
| NMOS-20 | met | Device control in `nmos_device_json()`. No receivers |
| NMOS-21 | not applicable | No receivers. For a sender, false removes the flow from the domain and true brings the same flow back (BCP-007-03): `senders.py` |
| NMOS-22 | met | `contract.py`: IS-04, IS-05 and the registry agree after an activation and after a format change |
| NMOS-23 | not applicable | No receivers |
| NMOS-24 | not applicable | No receivers. The sender enables are kept in the state |
| NMOS-25 | met | No code for it |
| NMOS-26 | met | `contract.py`: 400 or 501 and nothing taken |
| NMOS-27 | met | Answers come from memory |

## Network

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| NET-1 | met | `WEB_PORT`, `NMOS_PORT` |
| NET-2 | met | Two ports, both settings. Not run side by side in one namespace in this round |
| NET-3 | met | Lab: exit 75 |
| NET-4 | met | Lab: internal container network |
| NET-5 | not applicable | No such listeners |
| NET-6 | not applicable | No internal listeners |
| NET-7 | gap | Same origin and WebSocket with `wss`, but the UI needs the root path, and the proxy must pass `Host` or `X-Forwarded-Host` (README "API"). The links to the raw NMOS resources in the NMOS tab use `NMOS_PORT` over HTTP |
| NET-8 | met | 8 MiB chunks, at most 16 MiB |

## Health and exit codes

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| HLT-1 | met | 503 when the writer thread of an output has not moved for 10 s, never because of the registry, a client or the library volume: `senders.py` (a library file that hangs for 11 s, and a writer that really hangs) |
| HLT-2 | met | `contract.py`, `lifecycle.py` |
| HLT-3 | met | No inputs |
| HLT-4 | met | `tests/integration/slow_ui.py`; unit test and lab with 1200 idle connections and 1024 file descriptors. The web and the NMOS port each have their own limit of 128 |
| HLT-5 | gap | The web port opens only after the library was read. Not measured with a large library |
| HLT-6 | met | README "Exit codes"; lab: 75, 78, 143 |

## Shutdown

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| SHD-1 | met | `lifecycle.py`, `contract.py` |
| SHD-2 | met | `MxlSession::remove_own_domain()`, only MXL's files (`limits.py`); `contract.py` (another id, another domain inside), `flows.py` (a second player with the same settings) |
| SHD-3 | met | `stop_children()` ends ffmpeg; not tested by hand in this round |
| SHD-4 | met | `contract.py`: a registry that never answers, 3 s |
| SHD-5 | met | Lab: SIGKILL, then start: same ids, new flows. `tests/integration/stale_sender.py` for the registry. After a failed start (exit 75) the domain directory stays until the next clean stop |
| SHD-6 | met | `strategy: Recreate` in the example |

## State

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| STA-1 | met | `CONFIG_DIR`, second name `STATE_DIR` |
| STA-2 | met | `CONFIG_DIR` and `PLAYER_LIBRARY_DIR` |
| STA-3 | met | README "State" |
| STA-4 | met | `restart.py`. Label, format and audio channels belong to the settings, not to the state (README "State") |
| STA-5 | met | `write_file_atomic()`; unit test |
| STA-6 | met | No paths, names or addresses in `state.json` |
| STA-7 | met | Unknown fields are ignored; an unreadable file is kept as `state.json.invalid` |
| STA-8 | met | `PLAYER_LIBRARY_DIR`, items by id |
| STA-9 | met | Unit tests of the library index: a broken entry is logged and skipped |
| STA-10 | met | `_uploads` in the library, removed at start and stop: `lifecycle.py` |
| STA-11 | met | Lab: full state volume (old file kept, saved again when there is room), full library volume (upload refused with 507) |
| STA-12 | gap | Accepted exception: a test source that played goes on playing after a restart, without a setting for it. A sender that is off stays off: `restart.py`, `senders.py` |
| STA-13 | not applicable | No secrets |

## Export and import

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| EXP-1 | met | `contract.py`, `lifecycle.py` |
| EXP-2 | met | `lifecycle.py`. As after a restart, label, format and audio channels come from the settings |
| EXP-3 | gap | It replaces and is not refused on air (README "State"); a missing library item is not reported in the answer |
| EXP-4 | not applicable | No secrets |
| EXP-5 | met | Items by id |

## API

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| API-1 | met | README "API"; the UI uses only it |
| API-2 | met | `slow_ui.py` |
| API-3 | met | State from `/api/v1/events` |
| API-4 | not applicable | No token |
| API-5 | met | `/api/v1/info`, `build_info` |

## Metrics and logs

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| OBS-1 | met | `contract.py` |
| OBS-2 | met | `mxl_test_player_` |
| OBS-3 | met | No name was removed or renamed |
| OBS-4 | met | README "Metrics" |
| OBS-5 | met | `build_info` |
| OBS-6 | met | `timing_trusted` |
| OBS-7 | not applicable | No real-time scheduling |
| OBS-8 | met | `underruns_total`, `stream_missed_total`; not split by cause |
| OBS-11 | met | `contract.py` |
| OBS-9 | met | `slow_ui.py` |
| OBS-10 | met | stderr with a level; repeated errors are logged once |

## Preview

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| PRV-1 | not applicable | No video preview, only JPEG thumbnails |
| PRV-2 | not applicable | No video preview, only JPEG thumbnails |
| PRV-3 | not applicable | No video preview, only JPEG thumbnails |
| PRV-4 | not applicable | No video preview, only JPEG thumbnails |
| PRV-5 | not applicable | No video preview, only JPEG thumbnails |
| PRV-6 | not applicable | No video preview, only JPEG thumbnails |
| PRV-7 | not applicable | No video preview, only JPEG thumbnails |
| PRV-8 | not applicable | No video preview, only JPEG thumbnails |

## Widgets

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| WID-1 | met | `lifecycle.py`, unit test |
| WID-2 | met | Unit test (page and themes by reading) |
| WID-3 | met | Unit test |
| WID-4 | met | Unit test |
| WID-5 | met | Unit test, `lifecycle.py` |
| WID-6 | met | Messages to the parent page: from SPECIFICATION 9.1 and the 1.2.0 release; not tested again in a browser |
| WID-7 | met | Size: from SPECIFICATION 9.1 and the 1.2.0 release; not tested again in a browser |
| WID-8 | met | Touch: from SPECIFICATION 9.1 and the 1.2.0 release; not tested again in a browser |
| WID-9 | met | Lost connection: from SPECIFICATION 9.1 and the 1.2.0 release; not tested again in a browser |
| WID-10 | met | Play, pause and stop only; no confirmation, as for every transport control |
| WID-11 | met | No login: from SPECIFICATION 9.1 and the 1.2.0 release; not tested again in a browser |
| WID-12 | met | Not changed |

## Tally

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| TAL-1 | not applicable | No mixer, no tally |
| TAL-2 | not applicable | No mixer, no tally |
| TAL-3 | not applicable | No mixer, no tally |
| TAL-4 | not applicable | No mixer, no tally |
| TAL-5 | not applicable | No mixer, no tally |
| TAL-6 | not applicable | No mixer, no tally |
| TAL-7 | not applicable | No mixer, no tally |

## Security

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| SEC-1 | met | Image user 1000; lab: uid 2345 |
| SEC-2 | met | Lab: all capabilities dropped, `no-new-privileges`, with upload and conversion |
| SEC-3 | met | Lab: read-only root with a 64 MB `/tmp` |
| SEC-4 | not applicable | It writes MXL |
| SEC-5 | met | `flows.py`: names, sizes; `limits.py`: a request of at most 1 MiB or a chunk of at most 16 MiB is held in memory, 8 chunks at once |

## Resources

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| RES-1 | met | `IMPLEMENTATION_PLAN.md` and CHANGELOG, with the CPU type |
| RES-2 | met | No fixed CPU numbers |
| RES-3 | not applicable | The RAM budget is a setting (`PLAYER_RAM_BUDGET_MB`) |
| RES-4 | met | No CPU-specific code in the player |
| RES-5 | gap | Not tested with exclusive CPUs |
| RES-6 | gap | The memory of the flow history is not in the documented need |

## Real time

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| RT-1 | not applicable | No real-time scheduling |
| RT-2 | not applicable | No real-time scheduling |
| RT-3 | not applicable | No real-time scheduling |
| RT-4 | not applicable | No real-time scheduling |
| RT-5 | not applicable | No real-time scheduling |

## GPU

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| GPU-1 | met | No GPU is used |
| GPU-2 | not applicable | No GPU is used |
| GPU-3 | not applicable | No GPU is used |

## Function classes

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| CLS-1 | not applicable | Not a gateway, permanent function or replication agent |
| CLS-2 | not applicable | Not a gateway, permanent function or replication agent |
| CLS-3 | not applicable | Not a gateway, permanent function or replication agent |
| CLS-4 | not applicable | Not a gateway, permanent function or replication agent |
| CLS-5 | not applicable | Not a gateway, permanent function or replication agent |
| CLS-6 | not applicable | Not a gateway, permanent function or replication agent |

## Releases

| Requirement | Status | Evidence or reason |
| --- | --- | --- |
| REL-1 | met | `container.yaml` refuses to replace a published version, on every run for a tag, and stops when the registry gives no clear answer; only the full version is published |
| REL-2 | met | The body of `/readyz` changed from text to JSON; the codes are the same |
| REL-3 | met | `container.yaml`; `.version` comes from the metadata action |
| REL-4 | met | `container.yaml` runs `ci.yml` (unit and integration tests) for a tag before the image. Not yet run on a real tag |
| REL-5 | met | `lifecycle.py`; the ids after a restart by unit test (same seed) and lab |
| REL-6 | met | README, CHANGELOG, LICENSE, `assets/fonts/LICENSE`, `THIRD_PARTY_LICENSES.md`, `deploy/`. The label `org.opencontainers.image.licenses` names the GPL parts of the image |
| REL-7 | met | Searched in this round; old CHANGELOG entries name the CPU of the test host |
| REL-8 | gap | The notes come from the CHANGELOG; the list for the platform is not a fixed part of it |
| REL-9 | gap | A matter of the release process, not of this repository |
